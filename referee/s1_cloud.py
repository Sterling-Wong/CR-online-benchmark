"""Run or audit one slice of the hosted S1 anchor calibration and tuning schedules."""
import argparse
from collections import Counter
import hashlib
import json
import random
import resource
import shutil
import time
from pathlib import Path

from engine.season import load_decks
from . import anchors, replay
from .deckbuild import S1
from .evaluate import evaluate_many
from .records import digest, read_receipt, write
from .runner import official_image
from .schedule import s1_schedule


def trial_jobs(entries, pair, event):
    a, b = pair.split("/")
    if a == b or {a, b} - entries.keys():
        raise ValueError("expected two distinct official anchor IDs")
    salt = "s1-cpp-tuning-v1"
    rows = s1_schedule(list(load_decks()), [b], event, salt=salt, local=True)
    # Draw one mirror and one cross pair. The tuning seed range is disjoint
    # from both the calibration schedule and the online event schedule.
    rand = random.Random(hashlib.sha256((salt + event).encode()).digest())
    seeds = rand.sample(range(1, 10001), 2)
    jobs = []
    for category, seed in zip(("mirror", "cross"), seeds, strict=True):
        pairs = [row for row in rows if row["category"] == category and row["challenger_seat"] == 0]
        first = rand.choice(pairs)
        for row in rows:
            if row["schedule_id"][:-1] != first["schedule_id"][:-1]:
                continue
            seats = (entries[a], entries[b]) if row["challenger_seat"] == 0 else (entries[b], entries[a])
            jobs.append((seats, row["deck_ids"], seed, {
                "competition": {**row, "seed": seed, "study": salt, "event": event}, "replay_public": True}))
    return jobs


def partition(jobs, shard):
    index, count = map(int, shard.split("/"))
    if not 0 <= index < count <= 256 or len(jobs) % 2:
        raise ValueError("invalid paired shard")
    return [job for i, job in enumerate(jobs) if i // 2 % count == index]


def play(args):
    _, entries, jobs = anchors.calibration_schedule(S1, candidate=True)
    if args.pair:
        jobs = trial_jobs(entries, args.pair, args.event)
    jobs = partition(jobs, args.shard)
    print(f"{args.shard}: {len(jobs)} scheduled games", flush=True)
    began = time.monotonic()
    results = evaluate_many(
        jobs, workers=args.workers, runtime=args.runtime, stable_compiler=True, season=S1, image=official_image(),
        on_start=lambda mid: print(f"Starting match {mid}", flush=True))
    summary, decks = anchors.summarize(results)
    summary.update(wall_seconds=round(time.monotonic() - began, 3),
                   max_child_rss_kib=resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,
                   faults=dict(Counter(r.get("fault", {}).get("code") for r in results if r["status"] == "bot_fault")),
                   deck_results=decks, shard=args.shard,
                   receipts=[{"match_id": r["match_id"], "sha256": r["sha256"]} for r in results])
    write(args.output, summary)
    print(json.dumps({key: summary[key] for key in (
        "games", "wall_seconds", "max_child_rss_kib", "faults", "timeouts", "matchups")}), flush=True)


def audit(args):
    receipts = []
    for path in sorted(args.runtime.glob("matches/*/receipt.json")):
        receipt = read_receipt(path)
        receipts.append({key: receipt[key] for key in ("match_id", "sha256")})
    manifest = args.output / "manifest.json"
    write(manifest, {"receipts_sha256": digest(sorted(r["sha256"] for r in receipts)),
                     "receipts": receipts})
    anchors.calibrate(args.output / "anchors.json", candidate=True, from_manifest=manifest,
                      runtime=args.runtime, report=args.output / "report.json")


def copy_ledger(source, dest):
    """Copy sealed receipts and their selected replay only, rejecting conflicting retries."""
    for path in sorted(source.glob("matches/*/receipt.json")):
        receipt = read_receipt(path)
        files = [path]
        if receipt.get("replay"):
            replay.replay_bytes(path.parent / replay.FILE, receipt)
            files.append(path.parent / replay.FILE)
        for item in files:
            target = dest / item.relative_to(source)
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                if target.read_bytes() != item.read_bytes():
                    raise ValueError(f"conflicting evidence for {receipt['match_id']}")
            else:
                shutil.copyfile(item, target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    run = actions.add_parser("play")
    run.add_argument("--pair", help="select a four-game tuning trial instead of final calibration")
    run.add_argument("--event", default="s1-cpp-v1")
    run.add_argument("--shard", default="0/1")
    run.add_argument("--workers", type=int, choices=range(1, 5), default=2)
    for p in (run, actions.add_parser("audit"), actions.add_parser("copy")):
        p.add_argument("--runtime", type=Path, required=True)
        p.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.action == "play":
        play(args)
    elif args.action == "audit":
        audit(args)
    else:
        copy_ledger(args.runtime, args.output)


if __name__ == "__main__":
    main()
