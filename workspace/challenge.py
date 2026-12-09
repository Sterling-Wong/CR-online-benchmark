"""Evaluate a submission against the official anchors using the local practice seed range."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.season import load_decks
from referee.anchors import anchor_opponent, load_anchors
from referee.battle import decision_percentiles
from referee.deckbuild import S1, S2
from referee.evaluate import evaluate_many
from referee.rating import fixed_rating, seat_score
from referee.records import RUNTIME, atomic, write
from referee.schedule import gatekeepers, s1_schedule, s2_schedule


def match_jobs(rows, player, opponents, *, replay_public=False):
    for row in rows:
        inputs = (player, opponents[row["opponent"]])
        if row["challenger_seat"] == 1:
            inputs = inputs[::-1]
        yield inputs, row["deck_ids"], row["seed"], {"competition": row, "replay_public": replay_public}


def fault_diagnostics(receipt, runtime):
    fault = receipt["fault"]
    yield f"seat {fault['seat']}: {fault['code']} (tick {fault.get('tick', '?')})"
    folder = runtime / "matches" / receipt["match_id"]
    attempts = sorted(folder.glob("attempt-*"))
    if attempts:
        for log in (f"compile-{fault['seat']}.log", f"seat-{fault['seat']}.log"):
            path = attempts[-1] / log
            if path.is_file():
                yield path.read_bytes()[-4096:].decode(errors="replace").strip()


def _samples(receipt, runtime, seat):
    attempts = sorted((runtime / "matches" / receipt["match_id"]).glob("attempt-*"))
    for attempt in reversed(attempts):
        status = attempt / "status.json"
        if status.exists() and json.loads(status.read_bytes()).get("receipt") == receipt["sha256"]:
            with (attempt / "decisions.jsonl").open() as stream:
                for line in stream:
                    row = json.loads(line)
                    if row[0] == seat:
                        yield row[5]
            return


def report(receipts, anchors, runtime):
    results = defaultdict(Counter)
    timings = defaultdict(list)
    timeouts = Counter()
    losses = Counter()
    slots, archetypes = defaultdict(Counter), defaultdict(Counter)
    scores = []
    for receipt in receipts:
        row = receipt["spec"]["competition"]
        seat, opponent = row["challenger_seat"], row["opponent"]
        score = seat_score(receipt, seat)
        scores.append((opponent, score))
        results[opponent][score] += 1
        if receipt["spec"]["season"] == S2:
            slots[row["deck_ids"][seat]][score] += 1
            if row["category"] == "gauntlet":
                archetypes[row["deck_ids"][1 - seat]][score] += 1
        timeouts[opponent] += receipt["metrics"][seat]["timeouts"]
        timings[opponent].extend(_samples(receipt, runtime, seat))
        if receipt["status"] == "bot_fault" and receipt["fault"]["seat"] == seat:
            losses[receipt["fault"]["code"]] += 1
    rating = fixed_rating(scores, anchors)
    calibrated = sum(anchors.get(opponent) is not None for opponent, _ in scores)
    estimate = ("无已定标对局" if rating is None else
                f"{round(rating, 1) or 0.0:+.1f}（{calibrated}/{len(scores)} 局对已定标对手）")
    lines = ["## 本地测强", "", f"共 {len(scores)} 局，预估 BT 分 {estimate}。", "",
             "| 对手 | 胜 | 平 | 负 | 超时 | P50 ms | P95 ms | Max ms |",
             "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for opponent, counts in sorted(results.items()):
        latency = [f"{ns / 1e6:.3f}" for ns in decision_percentiles(timings[opponent]).values()]
        lines.append(f"| {opponent} | {counts[1]} | {counts[0.5]} | {counts[0]} | {timeouts[opponent]} | "
                     + " | ".join(latency) + " |")
    for title, table in (("S2 阵容席位", slots), ("S1 固定卡组", archetypes)):
        if table:
            lines += ["", f"### {title}", "", "| 卡组 | 胜 | 平 | 负 | 胜率 |",
                      "| --- | ---: | ---: | ---: | ---: |"]
            for key, counts in sorted(table.items()):
                wins, draws, losses_count = counts[1], counts[0.5], counts[0]
                label = str(key + 1) if type(key) is int else key
                lines.append(f"| {label} | {wins} | {draws} | {losses_count} | "
                             f"{wins / sum(counts.values()):.1%} |")
    if losses:
        lines += ["", "本方故障 " + "，".join(f"`{code}` {n} 局" for code, n in sorted(losses.items()))]
    return "\n".join(lines) + "\n"


def challenge(files, metadata, *, runtime, workers=2, mode="pr", local=False):
    season = metadata["season"]
    s1 = load_anchors(S1)
    config = s1 if season == S1 else load_anchors(S2)
    gate_entries = {entry["id"]: entry for entry in s1["anchors"]}
    duel_entries = {} if season == S1 else {entry["id"]: entry for entry in config["anchors"]}
    gates = list(gate_entries)
    if season == S1:
        rows = s1_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"], local=True)
        if mode == "full":
            rows += s1_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"],
                                local=True, stage="full")
        if mode == "fast":
            rows = rows[:24]
    else:
        # Only calibrated S2 participants act as gatekeepers. The initial S2
        # references supply full-stage duel lineups while the ladder builds up.
        duel_gates = gatekeepers({key: value["rating"] for key, value in duel_entries.items()
                                  if value["rating"] is not None})
        rows = s2_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"],
                           local=True, duel_gates=duel_gates)
        if mode == "full":
            rows += s2_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"],
                                local=True, duel_gates=duel_gates or list(duel_entries), stage="full")
        if mode == "fast":
            rows = rows[:20]
    entries = {**gate_entries, **duel_entries}
    opponents = {key: anchor_opponent(entries[key]) for key in sorted({row["opponent"] for row in rows})}
    ratings = {key: entry["rating"] for key, entry in entries.items()}
    if season == S2:
        ratings.update({key: value for key, value in config.get("cross_season_ratings", {}).items()
                        if key in gate_entries and key != "weak"})
    receipts = evaluate_many(match_jobs(rows, (files, {}), opponents), runtime=runtime, season=season,
                             local=local, workers=workers)
    return receipts, report(receipts, ratings, runtime)


def main(argv=None):
    from workspace.check import submission_files

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--author", help="verified submission owner")
    parser.add_argument("--output", type=Path, help="directory for summary.md and match ledger")
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--local", action="store_true", help="run trusted code using the host toolchain")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--fast", action="store_true", help="run 24 S1 or 20 S2 practice games")
    group.add_argument("--full", action="store_true", help="run 600 S1 or 300 S2 practice games")
    args = parser.parse_args(argv)
    mode = "fast" if args.fast else "full" if args.full else "pr"
    try:
        files, metadata = submission_files(args.package, args.author)
        output = args.output or RUNTIME / "challenge" / metadata["season"] / args.package.name / metadata["sha256"]
        receipts, summary = challenge(files, metadata, runtime=output, workers=args.workers,
                                      mode=mode, local=args.local)
    except (ValueError, OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
    atomic(output / "summary.md", summary.encode())
    write(output / "match-ids.json", [receipt["match_id"] for receipt in receipts])
    print(summary, end="")
    print(output / "summary.md")
    return int(any(r["status"] == "bot_fault" and r["fault"]["seat"] == r["spec"]["competition"]["challenger_seat"]
                   for r in receipts))


if __name__ == "__main__":
    sys.exit(main())
