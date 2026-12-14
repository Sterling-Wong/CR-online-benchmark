"""Plan a ranked submission from immutable Git blobs and execute its assigned shard."""
import argparse
from collections import Counter, defaultdict
from datetime import datetime
import html
import json
import os
from pathlib import Path
import subprocess

from . import history, packages, portal, schedule
from .battle import decision_percentiles
from .anchors import S1_BASIS, S2_BASIS, anchor_opponent, cross_season_anchors, load_anchors
from .deckbuild import S1, S2, require_open_season, submitted_lineup
from .diagnostics import owner_report, public_log_tail
from .evaluate import evaluate_many
from .rating import fixed_rating, seat_score
from .records import ROOT, RUNTIME, read_receipt, write
from .runner import official_image


def opponent_key(version):
    if "event_entrant" in version:
        return f"entrant:{version['event_entrant']}"
    return f"pr/{version['pr']}/{version['commit']}/{version['slug']}"


def anchors(season):
    return {row["id"]: row for row in load_anchors(season)["anchors"]}


def _rating_values(rows, season, *, config=None, fallback=None):
    for row in rows:
        value = row.get("opponent_rating")
        if "opponent_rating" not in row and fallback is not None:
            value = fallback.get(row["opponent"])
        elif value is not None and season == S1 and "rating_basis" not in row:
            if config is None:
                config = load_anchors(S1)
            value -= config["legacy_s1_offset"]
        yield value


def assigned_ratings(rows, season, *, config=None, fallback=None):
    return {row["opponent"]: value for row, value in zip(
        rows, _rating_values(rows, season, config=config, fallback=fallback), strict=True)}


def _frozen_estimate(rows, points, season):
    # A merged report can include multiple frozen ratings for the same opponent.
    groups = [(row["opponent"], value) for row, value in zip(rows, _rating_values(rows, season), strict=True)]
    return fixed_rating(zip(groups, points, strict=True), {group: group[1] for group in groups})


def plan(base, head, login, pr, stage, timestamp, runtime=RUNTIME, merged_commit=None):
    original = history.stage_manifest(runtime, pr, head, "preview")
    if stage == "merged":
        if original is None:
            raise ValueError("Complete the approved preview before ranking the merged head")
        approved = original["version"]
        require_open_season(approved["season"])
        identity = {**_origin(approved), "season": approved["season"]}
        if identity["author"] != login or identity["commit"] != head:
            raise ValueError("archived PR identity differs from merge event")
        files, version = packages.read_submission(identity)
        if merged_commit is not None:
            if not packages.HEX.fullmatch(merged_commit):
                raise ValueError("expected a full merge SHA")
            path = packages.submission_source(identity)
            if packages.git("diff", "--name-only", head, merged_commit, "--", path):
                raise ValueError("merged submission differs from the approved head")
            packages.check_quota(merged_commit, version)
    else:
        files, version = packages.pull_request(base, head, login)
    season = version["season"]
    version.update(pr=pr, updated_at=timestamp, status="completed")
    if "NOTES.md" in files:
        version["notes"] = files["NOTES.md"].decode()
    if season == S2:
        version["lineup"] = submitted_lineup(files)
    if original and original["version"]["sha256"] != version["sha256"]:
        raise ValueError("archived qualification package differs from the merged package")
    archived = original if stage == "preview" else history.stage_manifest(runtime, pr, head, "merged")
    if archived:
        return archived
    table = portal.leaderboard(runtime, bootstrap=0)["s1" if season == S1 else "s2"]
    peers = {opponent_key(r["version"]): r for r in table
             if (r["version"].get("pr") or (season == S1 and "event_entrant" in r["version"]))
             and portal.bot_id(r["version"]) != portal.bot_id(version)}
    ranked = {key: r["rating"] for key, r in peers.items() if r["rating"] is not None}
    pool = list(json.loads((ROOT / "seasons" / S1 / "decks.json").read_bytes())["decks"])
    config = load_anchors(season)
    gate_config = ({row["id"]: row for row in config["anchors"]} if season == S1
                   else cross_season_anchors(config))
    duel_config = ({row["id"]: row for row in config["anchors"] if row.get("lineup")} if season == S2 else {})
    official_ratings = {key: row["rating"] for key, row in {**gate_config, **duel_config}.items()}
    opponent_ratings = {**official_ratings, **ranked}
    gates = list(gate_config)
    options = dict(salt=config["salt"], stage="pr" if stage == "preview" else "full")
    qualification = []
    if original:
        qualification = [dict(row) for row in original["games"]]
    estimate = 0.
    if stage == "merged":
        scored = []
        for row in qualification:
            receipt = read_receipt(runtime / "matches" / row["match_id"] / "receipt.json")
            scored.append((row["opponent"], seat_score(receipt, row["challenger_seat"])))
        approved_ratings = assigned_ratings(qualification, season, config=config, fallback=opponent_ratings)
        if (measured := fixed_rating(scored, approved_ratings)) is not None:
            estimate = measured
    if season == S1:
        if len(ranked) >= 10:
            # Retain the zero point when selecting representatives from the thicker graph.
            gates = ["strong", *schedule.gatekeepers(ranked, 5)]
        rows = schedule.s1_schedule(pool, gates, head, neighbors=schedule.s1_neighbors(ranked, estimate),
                                    **options)
    else:
        neighbors = schedule.s2_neighbors(ranked, estimate, head, salt=config["salt"])
        duel_ratings = {key: row["rating"] for key, row in duel_config.items() if row["rating"] is not None}
        duel_gates = schedule.gatekeepers({**duel_ratings, **ranked})
        if not neighbors:
            neighbors = list(duel_ratings or duel_config)
        rows = schedule.s2_schedule(pool, gates, head, duel_gates=duel_gates, neighbors=neighbors, **options)
    for row in rows:
        key = row["opponent"]
        row["opponent_rating"] = opponent_ratings.get(key)
        row["rating_basis"] = S1_BASIS if season == S1 else S2_BASIS
        if key in peers:
            peer = peers[key]["version"]
            row["opponent_version"] = {**opponent_origin(peer), "sha256": peer["sha256"]}
        else:
            entry = duel_config[key] if row["category"] == "duel" else gate_config[key]
            row["opponent_version"] = {"official": key}
            if "sha256" in entry:
                row["opponent_version"]["sha256"] = entry["sha256"]
    if stage == "merged":
        rows = qualification + rows
    return {"games": rows, "version": version}


def _origin(version):
    origin = {k: version[k] for k in ("pr", "commit", "author", "slug")}
    if "submission_path" in version:
        origin["submission_path"] = version["submission_path"]
    return origin


def opponent_origin(version):
    if "event_entrant" in version:
        return {"event_entrant": version["event_entrant"]}
    return _origin(version)


def load_opponent(key, season, *, duel, frozen=None):
    if key.startswith("entrant:"):
        identifier = key.removeprefix("entrant:")
        sha256 = (frozen or {}).get("sha256")
        if (season != S1 or duel or not packages.BOT_SLUG.fullmatch(identifier)
                or (frozen or {}).get("event_entrant") != identifier
                or not isinstance(sha256, str) or not history.SHA256.fullmatch(sha256)):
            raise ValueError("S1 opening opponent differs from the frozen assignment")
        from .s1_opening import load_entrant

        return load_entrant(identifier, sha256)
    if "event_entrant" in (frozen or {}):
        raise ValueError("S1 opening opponent differs from the frozen assignment")
    if not key.startswith("pr/"):
        # S2 official duel anchors can have custom lineups. S1 breadth games always use presets.
        group = cross_season_anchors(load_anchors(S2)) if season == S2 and not duel else anchors(season)
        if key not in group:
            raise ValueError(f"unknown official opponent {key}")
        entry = group[key]
        if frozen is not None:
            if frozen.get("official") != key:
                raise ValueError("official opponent differs from the frozen assignment")
            if "sha256" in frozen:
                expected = frozen["sha256"]
                if entry.get("sha256", expected) != expected:
                    raise ValueError(f"official opponent {key} calibration changed after planning")
                entry = {**entry, "sha256": expected}
        return anchor_opponent(entry)
    _, number, commit, slug = key.split("/", 3)
    login = (frozen or {}).get("author", slug.split("__", 1)[0])
    packages.check_submission_slug(slug, login)
    if not number.isdecimal() or not packages.HEX.fullmatch(commit):
        raise ValueError("invalid frozen opponent identity")
    origin = {"pr": int(number), "commit": commit, "slug": slug, "author": login}
    if frozen is not None:
        if any(frozen.get(key) != origin[key] for key in ("pr", "commit", "slug")):
            raise ValueError("opponent differs from the frozen assignment")
        if "submission_path" in frozen:
            origin["submission_path"] = frozen["submission_path"]
    packages.submission_source({**origin, "season": season})
    if subprocess.run(["git", "cat-file", "-e", commit+"^{commit}"], capture_output=True).returncode:
        subprocess.run(["git", "fetch", "--no-tags", "origin", commit], check=True)
    files, version = packages.read_submission(origin, require_profile=False)
    if frozen is not None and "sha256" in frozen and version["sha256"] != frozen["sha256"]:
        raise ValueError("opponent package differs from the frozen assignment")
    return files, origin


def shard_indices(shard, count):
    i, n = map(int, shard.split("/"))
    if n < 1 or not 0 <= i < n:
        raise ValueError("invalid shard")
    return range(i, count, n)


def evaluate_shard(document, shard, workers, runtime=RUNTIME):
    version = document["version"]
    season = version["season"]
    require_open_season(season)
    files, actual = packages.read_submission({**_origin(version), "season": season})
    if actual["sha256"] != version["sha256"]:
        raise ValueError("candidate differs from plan")
    entrant = (files, _origin(version))
    opponents, jobs, rows, reused = {}, [], [], []
    for index in shard_indices(shard, len(document["games"])):
        entry = dict(document["games"][index])
        mid = entry.pop("match_id", None)
        if mid:
            receipt = read_receipt(runtime / "matches" / mid / "receipt.json")
            seat = entry["challenger_seat"]
            bot = receipt["spec"]["bots"][seat]
            if (bot["sha256"] != actual["sha256"] or bot.get("commit") != version["commit"]
                    or bot.get("submission_path") != version.get("submission_path")
                    or "event_entrant" in bot
                    or not history.opening_opponent_matches(receipt["spec"]["bots"][1 - seat], entry, season)
                    or receipt["spec"].get("competition") != entry):
                raise ValueError("restored receipt differs from frozen assignment")
            reused.append((entry, receipt))
            continue
        duel = entry["category"] == "duel"
        frozen = entry.get("opponent_version")
        # Bind cache reuse to the entire frozen opponent record.
        key = (entry["opponent"], duel, json.dumps(frozen, sort_keys=True))
        if key not in opponents:
            opponents[key] = load_opponent(key[0], season, duel=duel, frozen=frozen)
        inputs = [entrant, opponents[key]]
        if entry["challenger_seat"]:
            inputs.reverse()
        rows.append(entry)
        jobs.append((inputs, entry["deck_ids"], entry["seed"],
                     {"competition": entry, "replay_public": index % 24 == 0}))
    played = evaluate_many(jobs, workers=workers, runtime=runtime, image=official_image(), season=season) if jobs else []
    outcomes = reused + list(zip(rows, played, strict=True))
    scores, details = [], []
    lines = [f"### {season} · {shard}", f"New games {len(played)} · reused {len(reused)}", ""]
    for row, receipt in outcomes:
        seat = row["challenger_seat"]
        scores.append((row["opponent"], seat_score(receipt, seat)))
        if receipt["status"] == "bot_fault" and receipt["fault"]["seat"] == seat and len(details) < 2:
            private = owner_report(runtime, receipt["match_id"], version["author"]) if (runtime / "matches" / receipt["match_id"] / "attempt-00001").exists() else None
            logs = private["seats"][seat] if private else {}
            tail = html.escape(public_log_tail(logs.get("compiler_stderr", "") + "\n" + logs.get("stderr", "")))
            details.append(f"{receipt['fault']['code']} · tick {receipt['fault'].get('tick', '—')}\n<pre>{tail}</pre>")
    bound = _frozen_estimate([row for row, _ in outcomes], [score for _, score in scores], season)
    lines.append(f"Score {sum(s for _, s in scores):g}/{len(scores)} · shard BT estimate {bound:.1f}" if bound is not None
                 else f"Score {sum(s for _, s in scores):g}/{len(scores)}")
    lines += ["", "| Opponent | Points | Games |", "|---|---:|---:|"]
    for key in sorted({key for key, _ in scores}):
        pts = [s for k,s in scores if k == key]
        lines.append(f"| {key} | {sum(pts):g} | {len(pts)} |")
    # Private fresh-match timing samples are summarized before the ephemeral worker exits.
    from workspace.challenge import report
    if played:
        lines.append(report(played, assigned_ratings(rows, season), runtime))
    lines.extend(details)
    summary = "\n".join(lines) + "\n"
    if path := os.getenv("GITHUB_STEP_SUMMARY"):
        with open(path, "a", encoding="utf-8") as stream:
            stream.write(summary)
    else:
        print(summary)


def stage_summary(runtime, pr, head, stage, pages_url=None):
    manifest = history.stage_manifest(runtime, pr, head, stage)
    if not manifest:
        raise ValueError("stage summary requires all sealed shards")
    totals = defaultdict(Counter)
    archetypes = defaultdict(Counter)
    decks = defaultdict(Counter)
    scores = []
    samples = []
    first_fault = None
    timed_games = 0
    timeouts = 0
    replay_id = None
    for game in manifest["games"]:
        mid, seat = game["match_id"], game["challenger_seat"]
        receipt = read_receipt(runtime / "matches" / mid / "receipt.json")
        metric = receipt["metrics"][seat]
        if "ranked_decision_ns" in metric:
            samples.extend(metric["ranked_decision_ns"])
            timed_games += 1
        timeouts += metric.get("timeouts", 0)
        if first_fault is None and receipt.get("fault", {}).get("seat") == seat:
            first_fault = receipt["fault"], metric.get("public_fault_tail", "")
        if replay_id is None and receipt.get("replay") and receipt["spec"].get("replay_public"):
            replay_id = mid
        key = game["opponent"]
        score = seat_score(receipt, seat)
        totals[key][score] += 1
        scores.append((key, score))
        if manifest["version"]["season"] == S2:
            decks[game["deck_ids"][seat] + 1][score] += 1
            if game["category"] == "gauntlet":
                archetypes[game["deck_ids"][1 - seat]][score] += 1
    season = manifest["version"]["season"]
    estimate = _frozen_estimate(manifest["games"], [score for _, score in scores], season)
    basis = "strong = 0" if season == S1 else "weak = 0"
    lines = [f"## {season} · {stage} · {len(scores)} games",
             f"Fixed-opponent BT estimate {estimate:+.1f} ({basis})" if estimate is not None else "BT estimate pending calibration"]
    for label, values in (("Opponent", totals), ("Lineup slot", decks), ("S1 archetype", archetypes)):
        if values:
            lines += ["", f"| {label} | Wins | Draws | Losses |", "|---|---:|---:|---:|"]
            for key, counts in sorted(values.items()):
                lines.append(f"| {key} | {counts[1]} | {counts[0.5]} | {counts[0]} |")
    counts = sum(totals.values(), Counter())
    lines += ["", f"W / D / L: {counts[1]} / {counts[0.5]} / {counts[0]} · timeouts: {timeouts}"]
    if samples:
        times = decision_percentiles(samples)
        lines.append("Decision latency (ms): " + " · ".join(
            f"{name.upper()} {ns / 1e6:.3f}" for name, ns in times.items())
            + f" ({len(samples)} decisions from {timed_games} games)")
    if first_fault:
        fault, tail = first_fault
        lines += ["", f"First candidate fault: {fault['code']} · tick {fault.get('tick', '—')}"]
        if tail:
            lines.append(f"<pre>{html.escape(tail).replace('@', '&#64;')}</pre>")
    if pages_url:
        site = pages_url.rstrip("/") + "/"
        if manifest["version"]["season"] == S2:
            site += S2 + "/"
        links = f"[Season standings]({site})"
        if replay_id:
            links += f" · [Featured replay]({site}viewer.html?replay=replays/{replay_id}.json.gz)"
        lines += ["", links]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    make = sub.add_parser("plan")
    for name in ("base", "head", "author", "date"):
        make.add_argument("--" + name, required=True)
    make.add_argument("--pr", type=int, required=True)
    make.add_argument("--stage", choices=("preview", "merged"), required=True)
    make.add_argument("--merge-commit")
    make.add_argument("--output", type=Path, required=True)
    run = sub.add_parser("evaluate")
    run.add_argument("--plan", type=Path, required=True)
    run.add_argument("--shard", required=True)
    run.add_argument("--workers", type=int, default=2)
    summary = sub.add_parser("summary")
    summary.add_argument("--pr", type=int, required=True)
    summary.add_argument("--head", required=True)
    summary.add_argument("--stage", choices=("preview", "merged"), required=True)
    summary.add_argument("--pages-url")
    args = parser.parse_args()
    if args.cmd == "plan":
        timestamp = int(datetime.fromisoformat(args.date).timestamp())
        write(args.output, plan(args.base, args.head, args.author, args.pr, args.stage, timestamp, merged_commit=args.merge_commit))
    elif args.cmd == "summary":
        print(stage_summary(RUNTIME, args.pr, args.head, args.stage, args.pages_url))
    else:
        evaluate_shard(json.loads(args.plan.read_bytes()), args.shard, args.workers)


if __name__ == "__main__":
    main()
