"""Verify a complete official schedule and compute its release acceptance measures."""
from collections import Counter, defaultdict
import hashlib
import json
from math import ceil

from engine.runtime import LOCK
from . import packages
from .deckbuild import S1, match_decks
from .records import digest, read_receipt
from .runner import LIMITS, limits_for


def _identity(bots, row, seed):
    return (tuple(bots), digest(row), seed)


def _check_limits(spec):
    expected = [limits_for(b["track"]) for b in spec["bots"]]
    if spec.get("limits") != LIMITS or spec.get("seat_limits") != expected:
        raise ValueError("calibration used different timing or resource limits")


def recover_manifest(path, runtime, jobs, entries, season, *, engine_lock=LOCK):
    manifest = json.loads(path.read_bytes())
    expected = Counter(_identity([bot[1]["official"] for bot in inputs], options["competition"], seed)
                       for inputs, _, seed, options in jobs)
    versions = {name: {**packages.inspect(files, allow_legacy=True), **origin}
                for name, (files, origin) in entries.items()}
    if len(manifest["receipts"]) != len(jobs):
        raise ValueError("calibration manifest does not cover the complete schedule")
    receipts = []
    deck_cache = {}
    for record in manifest["receipts"]:
        mid = record["match_id"]
        if not isinstance(mid, str) or len(mid) != 64 or any(c not in "0123456789abcdef" for c in mid):
            raise ValueError("invalid calibration match ID")
        r = read_receipt(runtime / "matches" / mid / "receipt.json")
        spec = r["spec"]
        row = spec["competition"]
        ids = tuple(b["official"] for b in spec["bots"])
        identity = _identity(ids, row, spec["seed"])
        if (expected[identity] <= 0 or record["sha256"] != r["sha256"] or spec["season"] != season
                or spec["crforge_lock"] != engine_lock or spec.get("replay_public") is not False
                or any(versions.get(b["official"]) != b for b in spec["bots"])):
            raise ValueError(f"unexpected calibration input for {mid}")
        _check_limits(spec)
        expected[identity] -= 1
        key = (ids, tuple(row["deck_ids"]))
        if key not in deck_cache:
            deck_cache[key] = match_decks([entries[name] for name in ids], key[1], season, preset_only=True)
        if any(spec.get(k) != v for k, v in deck_cache[key].items()):
            raise ValueError(f"calibration opening differs for {mid}")
        receipts.append(r)
    if manifest["receipts_sha256"] != digest(sorted(r["sha256"] for r in receipts)):
        raise ValueError("calibration manifest checksum mismatch")
    return receipts


def release_metrics(receipts, runtime, sdk_files):
    # Ceiling to microseconds bounds the reported percentile by less than 1 µs.
    hist = defaultdict(Counter)
    environments = {}
    for r in receipts:
        _check_limits(r["spec"])
        ids = [b["official"] for b in r["spec"]["bots"]]
        counts = [0, 0]
        samples = [m.get("ranked_decision_ns") for m in r["metrics"]]
        if all(xs is not None for xs in samples):
            for i, xs in enumerate(samples):
                hist[ids[i]].update((n + 999) // 1000 for n in xs)
                counts[i] = len(xs)
        else:
            folder = runtime / "matches" / r["match_id"]
            attempt = next((p for p in sorted(folder.glob("attempt-*"), reverse=True)
                            if (p / "status.json").is_file()
                            and json.loads((p / "status.json").read_bytes()).get("receipt") == r["sha256"]), None)
            if attempt is None:
                raise ValueError(f'missing verified timing record for {r["match_id"]}')
            with (attempt / "decisions.jsonl").open() as stream:
                for line in stream:
                    row = json.loads(line)
                    i = row[0]
                    hist[ids[i]][(row[5] + 999) // 1000] += 1
                    counts[i] += 1
        if counts != [m["steps"] for m in r["metrics"]]:
            raise ValueError("calibration step count differs from its timing evidence")
        env = {k: r["spec"][k] for k in ("referee_sha256", "image", "engine_build", "crforge_lock", "runtime", "limits")}
        if "local_runtime" in r["spec"]:
            env["local_runtime"] = r["spec"]["local_runtime"]
        environments[digest(env)] = env
    if len(environments) != 1:
        raise ValueError("calibration receipts came from inconsistent referee, engine or runtime environments")
    env = next(iter(environments.values())).copy()
    env["track_limits"] = {track: limits_for(track) for track in ("code", "model")}
    env["compilers"] = sorted({r["spec"]["compiler"] for r in receipts if "compiler" in r["spec"]})
    if len(env["compilers"]) > 1:
        raise ValueError("calibration used multiple C++ compilers")
    env["sdk_files_sha256"] = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sdk_files}
    pooled = {}
    for name, bins in hist.items():
        count = sum(bins.values())
        rank = ceil(.95 * count)
        seen = 0
        for value in sorted(bins):
            seen += bins[value]
            if seen >= rank:
                pooled[name] = {"steps": count, "p95_us": value}
                break
    return {"environment": env, "decision_timings": pooled}


def release_checks(season, evidence, ratings, deck_results, *, expanded=False):
    tiers = ("weak", "mid", "strong") if season == S1 else ("weak-duel", "mid-duel", "strong-duel")
    if season == S1 and expanded:
        tiers += ("expert", "master")
    external = "moonlight_ppo_basic_128" if season == S1 else "ppo-duel"
    failures = []
    difficulty_notes = []
    # Only the six-anchor S1 release reports difficulty targets without gating publication.
    difficulty = difficulty_notes if season == S1 and expanded else failures

    def score(name, opponent):
        key = "/".join(sorted((name, opponent)))
        counts = evidence["matchups"][key]
        return (counts.get("win" if name < opponent else "loss", 0) +
                .5 * counts.get("draw", 0)) / sum(counts.values())

    adjacent = {}
    for low, high in zip(tiers, tiers[1:]):
        rate = score(high, low)
        if not .75 <= rate <= .90:
            difficulty.append(f"{high} vs {low} scored {rate:.1%}, outside 75–90%")
        if ratings[low]["high"] >= ratings[high]["low"]:
            difficulty.append(f"{low}/{high} rating intervals overlap")
        per_deck = deck_results[high + "/" + low]
        covered = sum(d["score"] >= d["games"] / 2 for d in per_deck.values())
        if season == S1 and len(per_deck) != 24:
            failures.append(f"{high} vs {low} has results for {len(per_deck)}/24 decks")
        elif season == S1 and covered < 20:
            difficulty.append(f"{high} vs {low} covered {covered}/24 decks at 50%")
        adjacent[high + "/" + low] = {"score_rate": rate, "decks_at_least_half": covered,
                                      "different_decks": len(per_deck)}
    comparison = {name: score(name, external) for name in tiers}
    ppo_exceptions = [f"{a}/{b}" for a, b in zip(tiers, tiers[1:]) if comparison[a] >= comparison[b]]
    if ppo_exceptions:
        difficulty.append("PPO reference score rates do not increase strictly")
    if any(evidence["timeouts"].values()):
        failures.append("one or more seats timed out")
    if any(evidence.get("bot_faults", {}).values()):
        failures.append("one or more seats had bot faults")
    for name in tiers:
        if evidence["decision_timings"][name]["p95_us"] >= 15000:
            failures.append(f"{name} P95 reached 15 ms")
    if season == S1:
        weak = ratings["weak"]["rating"]
        if not 200 <= ratings["mid"]["rating"] - weak <= 300:
            difficulty.append("S1 mid − weak is outside the release range of 200 to 300")
        if ratings["strong"]["rating"] - weak < 400:
            difficulty.append("S1 strong − weak is below the release minimum of 400")
        if len(tiers) == 5 and any(ratings["strong"][key] != 0 for key in ("rating", "low", "high")):
            failures.append("S1 strong must be fixed at zero including its interval")
    return {"adjacent_matchups": adjacent, "against_ppo": comparison,
            "against_ppo_exceptions": ppo_exceptions, "failed_checks": failures,
            **({"difficulty_notes": difficulty_notes} if season == S1 and expanded else {})}
