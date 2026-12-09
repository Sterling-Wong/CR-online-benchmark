"""Read official gatekeepers and calibrate their ratings in an offline round robin."""
import argparse
from collections import Counter, defaultdict
from itertools import combinations
import json
import math
from pathlib import Path

from engine.season import load_decks

from . import calibration_audit, packages
from .compiler import SDK_FILES
from .deckbuild import S1, S2
from .evaluate import evaluate_many, source_hash
from .rating import fit_rating, seat_score
from .records import ROOT, RUNTIME, digest, write
from .schedule import s1_schedule, s2_schedule


def load_anchors(season=S1):
    if season not in (S1, S2):
        raise ValueError("unknown anchor season")
    config = json.loads((ROOT / "seasons" / season / "anchors.json").read_bytes())
    anchors = config["anchors"]
    ids = [entry["id"] for entry in anchors]
    if (config["schema"] != "cr.anchors.v1" or not anchors or len(set(ids)) != len(ids)
            or not config["salt"]
            or any(entry["rating"] is not None
                   and (type(entry["rating"]) not in (float, int) or not math.isfinite(entry["rating"]))
                   for entry in anchors)):
        raise ValueError("invalid official anchor configuration")
    return config


def anchor_opponent(entry, *, recalibrate=False):
    packages.check_name(entry["package"])
    files = packages.directory(ROOT / entry["package"])
    if path := entry.get("lineup"):
        packages.check_name(path)
        lineup = (ROOT / path).read_bytes()
        schema = json.loads(lineup).get("schema")
        filenames = {"cr.deck.v1": "deck.json", "cr.lineup.v1": "decks.json"}
        if schema not in filenames:
            raise ValueError(f"unknown official lineup schema for {entry['id']}")
        files[filenames[schema]] = lineup
    version = packages.inspect(files)
    if not recalibrate and entry.get("sha256", version["sha256"]) != version["sha256"]:
        raise ValueError(f"official anchor {entry['id']} differs from its calibrated package")
    return files, {"official": entry["id"]}


def _freeze(config, ratings, entries, output, evidence):
    values = [{**entry, "sha256": packages.inspect(entries[entry["id"]][0])["sha256"],
               "rating": round(ratings[entry["id"]]["rating"], 4),
               "calibration_ci": [round(ratings[entry["id"]][v], 4) for v in ("low", "high")]}
              for entry in config["anchors"]]
    cross = {key: round(v["rating"], 4) for key, v in ratings.items()
             if key not in {row["id"] for row in values}}
    write(output, {**config, "anchors": values, **({"cross_season_ratings": cross} if cross else {}),
                   "calibration": evidence})


def calibration_schedule(season):
    config = load_anchors(season)
    base = config if season == S1 else load_anchors(S1)
    entries = {entry["id"]: anchor_opponent(entry, recalibrate=True)
               for entry in {entry["id"]: entry for document in (base, config)
                             for entry in document["anchors"]}.values()}
    decks = list(load_decks())
    jobs = []

    def append(rows, a, b):
        for row in rows:
            seats = (entries[a], entries[b]) if row["challenger_seat"] == 0 else (entries[b], entries[a])
            jobs.append((seats, row["deck_ids"], row["seed"], {
                "competition": row, "replay_public": False,
            }))

    salt = config["salt"] + "-calibration"
    targets = [entry["id"] for entry in config["anchors"]]
    for a, b in combinations(targets, 2):
        if season == S1:
            for stage in ("pr", "full"):
                append(s1_schedule(decks, [b], a + "/" + b, salt=salt, local=True, stage=stage), a, b)
        else:
            append(s2_schedule(decks, [b], a + "/" + b, salt=salt, local=True,
                               stage="full", neighbors=[b]), a, b)
    if season == S2:
        for a in targets:
            gates = [entry["id"] for entry in base["anchors"]]
            rows = s2_schedule(decks, gates, a, salt=salt, local=True)
            for row in rows:
                append([row], a, row["opponent"])

    return config, entries, jobs


def summarize(receipts):
    matchups = defaultdict(Counter)
    decks = defaultdict(lambda: defaultdict(Counter))
    percentiles = defaultdict(int)
    timeouts = Counter()
    for receipt in receipts:
        a, b = [bot["official"] for bot in receipt["spec"]["bots"]]
        score = seat_score(receipt, 0)
        left, right = sorted((a, b))
        outcome = "draw" if score == .5 else "win" if (a == left) == bool(score) else "loss"
        matchups[left + "/" + right][outcome] += 1
        for seat, (own, other) in enumerate(((a, b), (b, a))):
            metrics = receipt["metrics"][seat]
            timeouts[own] += metrics["timeouts"]
            percentiles[own] = max(percentiles[own], metrics["decision_percentiles_ns"]["p95"])
            key = receipt["spec"]["deck_ids"][seat]
            side = seat_score(receipt, seat)
            decks[own + "/" + other][key]["score"] += side
            decks[own + "/" + other][key]["games"] += 1
    return {"games": len(receipts), "receipts_sha256": digest(sorted(r["sha256"] for r in receipts)),
            "matchups": dict(sorted(matchups.items())), "timeouts": dict(sorted(timeouts.items())),
            "maximum_match_p95_ns": dict(sorted(percentiles.items()))}, decks


def calibrate(output, *, workers=2, local=False, season=S1, pair=None, report=None,
              from_manifest=None, runtime=RUNTIME, snapshot=ROOT, container_compiler=False):
    config, entries, jobs = calibration_schedule(season)
    if pair is not None:
        selected = set(pair)
        jobs = [job for job in jobs if {bot[1]["official"] for bot in job[0]} == selected]
        if not jobs:
            raise ValueError(f"no scheduled calibration games for {sorted(selected)}")
    if from_manifest is None:
        receipts = evaluate_many(jobs, season=season, workers=workers, local=local, runtime=runtime,
                                 container_compiler=container_compiler)
    else:
        receipts = calibration_audit.recover_manifest(from_manifest, runtime, jobs, entries, season)
    bad = [r for r in receipts if r["status"] != "completed"]
    if bad:
        raise ValueError(f"anchor calibration has {len(bad)} bot faults; inspect {bad[0]['match_id']}")
    evidence, decks = summarize(receipts)
    if report is not None:
        write(report, {**evidence, "deck_results": decks,
                       "receipts": [{"match_id": r["match_id"], "sha256": r["sha256"]} for r in receipts]})
    if any(evidence["timeouts"].values()):
        raise ValueError("anchor calibration had decision timeouts")
    if pair is not None:
        return evidence
    games = [(*(bot["official"] for bot in r["spec"]["bots"]), seat_score(r, 0)) for r in receipts]
    ratings = fit_rating(games, reference=config["reference"])
    if output is None:
        raise ValueError("full calibration requires an output path")
    sdk = snapshot / "workspace/cpp"
    evidence.update(calibration_audit.release_metrics(receipts, runtime, [sdk / name for name in SDK_FILES]))
    if source_hash(snapshot) != evidence["environment"]["referee_sha256"]:
        raise ValueError("referee snapshot differs from the calibration receipts")
    checks = calibration_audit.release_checks(season, evidence, ratings, decks)
    if report is not None:
        write(report, {**evidence, **checks, "ratings": ratings, "deck_results": decks,
                       "receipts": [{"match_id": r["match_id"], "sha256": r["sha256"]} for r in receipts]})
    if checks["failed_checks"]:
        raise ValueError("calibration release gates: " + " / ".join(checks["failed_checks"]))
    _freeze(config, ratings, entries, output, {**evidence, **checks})
    return ratings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--season", choices=(S1, S2), default=S1)
    parser.add_argument("--output", type=Path, help="frozen configuration from a complete round robin")
    parser.add_argument("--report", type=Path, help="per-deck outcomes and the receipt manifest")
    parser.add_argument("--pair", nargs=2, help="run or resume one pair without freezing ratings")
    parser.add_argument("--from-manifest", type=Path, help="audit the complete prior report against verified receipts")
    parser.add_argument("--runtime", type=Path, default=RUNTIME, help="directory containing the match ledger")
    parser.add_argument("--snapshot", type=Path, default=ROOT, help="exact source and SDK used by the measured referee")
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--local", action="store_true", help="run trusted official packages on the host")
    parser.add_argument("--container-compiler", action="store_true",
                        help="compile trusted local opponents in the pinned GCC image")
    args = parser.parse_args()
    if (args.pair is None) != (args.output is not None):
        parser.error("supply --output for a full calibration, or --pair to measure one matchup")
    print(json.dumps(calibrate(args.output, workers=args.workers, local=args.local, season=args.season,
                               pair=args.pair, report=args.report, from_manifest=args.from_manifest,
                               runtime=args.runtime, snapshot=args.snapshot, container_compiler=args.container_compiler),
                     ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
