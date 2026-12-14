"""Run or audit one slice of the hosted S1 anchor calibration and tuning schedules."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import random
import resource
import shutil
import subprocess
import time
from pathlib import Path

from engine.runtime import LOCK
from engine.season import load_decks, load_season
from . import anchors, calibration_audit, packages, replay
from .deckbuild import S1
from .evaluate import _version, evaluate_many
from .records import digest, read_receipt, write
from .runner import official_image
from .s1_event_plan import valid_event_id
from .schedule import s1_schedule


PILOT = "s1-cpp-tuning-v1"
STANDARD = "s1-cpp-tuning-standard-v1"
STANDARD_SEEDS = range(9001, 10001)
BASELINES = {"expert_previous": "expert", "master_previous": "master"}


def _trial_rng(study, event):
    return random.Random(hashlib.sha256((study + event).encode()).digest())


def _pilot_seeds(event):
    return _trial_rng(PILOT, event).sample(range(1, 10001), 2)


def _trial_rows(deck_ids, opponent, event, suite):
    if suite == "pilot":
        rows = s1_schedule(deck_ids, [opponent], event, salt=PILOT, local=True)
        rand = _trial_rng(PILOT, event)
        seeds = rand.sample(range(1, 10001), 2)
        for category, seed in zip(("mirror", "cross"), seeds, strict=True):
            pairs = [row for row in rows if row["category"] == category and row["challenger_seat"] == 0]
            first = rand.choice(pairs)
            for row in rows:
                if row["schedule_id"][:-1] == first["schedule_id"][:-1]:
                    yield {**row, "seed": seed, "study": PILOT, "event": event}, True
        return
    if suite != "standard":
        raise ValueError("unknown S1 tuning suite")

    rows = s1_schedule(deck_ids, [opponent], event, salt=STANDARD, local=True)
    rand = _trial_rng(STANDARD, event)
    # Keep the historic pilot inputs and exclude that event's pilot seeds.
    population = sorted(set(STANDARD_SEEDS) - set(_pilot_seeds(event)))
    seeds = rand.sample(population, len(rows) // 2)
    featured = {i + rand.randrange(12) for i in range(0, len(seeds), 12)}
    for i, row in enumerate(rows):
        pair = i // 2
        yield {**row, "seed": seeds[pair], "study": STANDARD, "event": event}, pair in featured


def trial_jobs(entries, pair, event, *, suite="pilot"):
    if not valid_event_id(event):
        raise ValueError("invalid S1 event ID")
    a, b = pair.split("/")
    if a == b or {a, b} - entries.keys():
        raise ValueError("expected two distinct official anchor IDs")
    decks = list(load_decks())
    jobs = []
    for row, selected in _trial_rows(decks, b, event, suite):
        seats = (entries[a], entries[b]) if row["challenger_seat"] == 0 else (entries[b], entries[a])
        jobs.append((seats, row["deck_ids"], row["seed"], {"competition": row, "replay_public": selected}))
    return jobs



def _baseline(pair, commit):
    aliases = BASELINES.keys() & set(pair.split("/")) if pair else set()
    if not aliases and commit is None:
        return {}
    if len(aliases) != 1 or commit is None or not packages.HEX.fullmatch(commit):
        raise ValueError("comparison requires one previous anchor alias and its full baseline commit SHA")
    alias, = aliases
    try:
        if packages.git("cat-file", "-t", commit).strip() != b"commit":
            raise ValueError("baseline SHA must identify a commit")
        packages.git("merge-base", "--is-ancestor", commit, "HEAD")
        files, version = packages.read_git_package(commit, f"bots/{BASELINES[alias]}", season=S1)
    except subprocess.CalledProcessError as exc:
        raise ValueError("baseline must be a tracked Expert or Master package in the trusted checkout history") from exc
    if version["track"] != "code":
        raise ValueError("baseline must be an official C++ package")
    return {alias: (files, {"official": alias, "baseline_commit": commit})}


def _spread_standard(jobs, count):
    """Balance paired shard sizes and maximize deck coverage through cross rounds and greedy fill."""
    cross, mirrors = [], []
    groups = defaultdict(list)
    for pair in zip(jobs[::2], jobs[1::2], strict=True):
        row = pair[0][3]["competition"]
        if row["category"] == "cross":
            cross.append(pair)
            groups[row["series"]].append(pair)
        else:
            mirrors.append(pair)
    shards = [[] for _ in range(count)]
    covered = [set() for _ in shards]
    full_targets = [len(jobs) // (2 * count) + (i < len(jobs) // 2 % count) for i in range(count)]
    cross_targets = [len(cross) // count + (i < len(cross) % count) for i in range(count)]

    def assign(index, pair):
        shards[index].append(pair)
        covered[index].update(pair[0][1])

    if count <= len(groups):
        for index, full_round in enumerate(list(groups.values())[:count]):
            for pair in full_round:
                assign(index, pair)
        cross = [pair for series in list(groups.values())[count:] for pair in series]

    def fill(pairs, targets):
        while pairs:
            for index, target in enumerate(targets):
                if len(shards[index]) >= target:
                    continue
                choice = max(range(len(pairs)), key=lambda j: len(set(pairs[j][0][1]) - covered[index]))
                assign(index, pairs.pop(choice))

    fill(cross, cross_targets)
    fill(mirrors, full_targets)
    return [[job for pair in pairs for job in pair] for pairs in shards]


def partition(jobs, shard):
    index, count = map(int, shard.split("/"))
    if not 0 <= index < count <= 256 or len(jobs) % 2:
        raise ValueError("invalid paired shard")
    if jobs and jobs[0][3]["competition"].get("study") == STANDARD:
        return _spread_standard(jobs, count)[index]
    return [job for i, job in enumerate(jobs) if i // 2 % count == index]


def _trial_summary(results, runtime):
    summary, decks = anchors.summarize(results)
    labels = defaultdict(Counter)
    for receipt in results:
        if receipt["status"] == "bot_fault":
            fault = receipt["fault"]
            labels[receipt["spec"]["bots"][fault["seat"]]["official"]][fault["code"]] += 1
    summary.update(
        faults=dict(Counter(r["fault"]["code"] for r in results if r["status"] == "bot_fault")),
        faults_by_bot=labels,
        deck_results=decks,
        receipts=[{"match_id": r["match_id"], "sha256": r["sha256"]} for r in results],
    )
    if results:
        summary.update(calibration_audit.release_metrics(results, runtime, []))
        del summary["environment"]["sdk_files_sha256"]
    else:
        summary.update(environment=None, decision_timings={})
    return summary


def play(args):
    _, entries, jobs = anchors.calibration_schedule(S1, candidate=True)
    entries.update(_baseline(args.pair, args.baseline_commit))
    if args.pair:
        jobs = trial_jobs(entries, args.pair, args.event, suite=args.suite)
    jobs = partition(jobs, args.shard)
    print(f"{args.shard}: {len(jobs)} scheduled games", flush=True)
    began = time.monotonic()
    results = evaluate_many(
        jobs, workers=args.workers, runtime=args.runtime, stable_compiler=True, season=S1, image=official_image(),
        on_start=lambda mid: print(f"Starting match {mid}", flush=True))
    if args.pair:
        summary = _trial_summary(results, args.runtime)
    else:
        summary, decks = anchors.summarize(results)
        summary.update(
            faults=dict(Counter(r["fault"]["code"] for r in results if r["status"] == "bot_fault")),
            deck_results=decks,
            receipts=[{"match_id": r["match_id"], "sha256": r["sha256"]} for r in results],
        )
    summary.update(wall_seconds=round(time.monotonic() - began, 3),
                   max_child_rss_kib=resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,
                   shard=args.shard)
    if args.pair:
        summary.update(event=args.event, pair=args.pair, suite=args.suite, baseline_commit=args.baseline_commit,
                       decks_covered=sorted({deck for _, deck_ids, _, _ in jobs for deck in deck_ids}))
    write(args.output, summary)
    fields = ("games", "wall_seconds", "max_child_rss_kib", "faults", "timeouts", "matchups", "decision_timings")
    print(json.dumps({key: summary[key] for key in fields if key in summary}), flush=True)


def analyze(args):
    """Combine the exact timing samples and outcomes from one tuning revision."""
    names = tuple(args.pair.split("/"))
    baseline_versions = {name: _version(entry) for name, entry in _baseline(args.pair, args.baseline_commit).items()}
    roster = {name: name for name in names}
    official = {*anchors.S1_CPP_TIERS, anchors.S1_PPO, *baseline_versions}
    if set(names) - official:
        raise ValueError("expected two distinct official anchor IDs")
    jobs = trial_jobs(roster, args.pair, args.event, suite=args.suite)
    expected = {options["competition"]["schedule_id"]: (bots, decks, seed, options)
                for bots, decks, seed, options in jobs}
    pool = load_season()
    results = {}
    versions = {}
    package_digests = {}
    for path in sorted(args.runtime.glob("matches/*/receipt.json")):
        receipt = read_receipt(path)
        spec = receipt["spec"]
        row = spec["competition"]
        key = row["schedule_id"]
        if key in results or key not in expected:
            raise ValueError(f"duplicate or unexpected tuning receipt: {receipt['match_id']}")
        bots, deck_ids, seed, options = expected[key]
        if (tuple(bot["official"] for bot in spec["bots"]) != bots or spec["deck_ids"] != deck_ids
                or spec["decks"] != [pool["decks"][deck] for deck in deck_ids] or spec["settings"] != pool["settings"]
                or spec["season"] != S1 or spec["seed"] != seed or spec["runtime"] != "docker"
                or spec["crforge_lock"] != LOCK
                or row != options["competition"] or spec["replay_public"] != options["replay_public"]):
            raise ValueError(f"tuning receipt differs from the frozen assignment: {receipt['match_id']}")
        selected = spec["replay_public"] and receipt["status"] == "completed"
        if selected != ("replay" in receipt):
            raise ValueError(f"unexpected replay metadata: {receipt['match_id']}")
        if selected:
            replay.replay_bytes(path.parent / replay.FILE, receipt)
        for bot in spec["bots"]:
            if bot["official"] in baseline_versions and baseline_versions[bot["official"]] != bot:
                raise ValueError(f"tuning receipt differs from the frozen baseline: {receipt['match_id']}")
            version = digest(bot)
            if versions.setdefault(bot["official"], version) != version:
                raise ValueError(f"multiple package versions for {bot['official']}")
            package_digests[bot["official"]] = bot["sha256"]
        results[key] = receipt
    missing = sorted(expected.keys() - results.keys())
    if missing and not args.allow_partial:
        raise ValueError(f"missing {len(missing)} tuning receipts")
    report = _trial_summary(list(results.values()), args.runtime)
    report.update(event=args.event, pair=args.pair, suite=args.suite, planned=len(jobs),
                  baseline_commit=args.baseline_commit,
                  missing_schedule_ids=missing, version_digests=versions, package_sha256=package_digests,
                  decks_covered=sorted({deck for result in results.values() for deck in result["spec"]["deck_ids"]}))
    write(args.output, report)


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
    analyze_cmd = actions.add_parser("analyze")
    for p in (run, analyze_cmd):
        p.add_argument("--pair", required=p is analyze_cmd, help="select two S1 anchors for tuning")
        p.add_argument("--suite", choices=("pilot", "standard"), default="pilot")
        p.add_argument("--event", default="s1-cpp-v1")
        p.add_argument("--baseline-commit", help="full trusted Git SHA for expert_previous or master_previous")
    analyze_cmd.add_argument("--allow-partial", action="store_true")
    run.add_argument("--shard", default="0/1")
    run.add_argument("--workers", type=int, choices=range(1, 5), default=2)
    for p in (run, analyze_cmd, actions.add_parser("audit"), actions.add_parser("copy")):
        p.add_argument("--runtime", type=Path, required=True)
        p.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.action == "play":
        if args.suite != "pilot" and not args.pair:
            parser.error("--suite standard requires --pair")
        play(args)
    elif args.action == "analyze":
        analyze(args)
    elif args.action == "audit":
        audit(args)
    else:
        copy_ledger(args.runtime, args.output)


if __name__ == "__main__":
    main()
