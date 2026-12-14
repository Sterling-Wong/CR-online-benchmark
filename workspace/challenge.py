"""Evaluate a submission against the official anchors using the local practice seed range."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.season import load_decks
from referee.anchors import S1_BASIS, S2_BASIS, anchor_opponent, cross_season_anchors, load_anchors
from referee.battle import decision_percentiles
from referee.deckbuild import S1, S2
from referee.evaluate import evaluate_many
from referee.rating import fixed_rating, seat_score
from referee.records import RUNTIME, atomic, write
from referee.replay import FILE as REPLAY_FILE
from referee.schedule import gatekeepers, s1_fast_sample, s1_schedule, s2_schedule
from workspace.timer import record_hook, warn_if_participant_paused


# An odd interval samples both challenger seats in the paired schedule.
FULL_REPLAY_INTERVAL = 11


def match_jobs(rows, player, opponents, *, replay_public=False, replay_interval=1, practice_diagnostics=False):
    for index, row in enumerate(rows):
        inputs = (player, opponents[row["opponent"]])
        if row["challenger_seat"] == 1:
            inputs = inputs[::-1]
        if practice_diagnostics:
            row = {**row, "practice_diagnostics": True}
        record_replay = replay_public and index % replay_interval == 0
        yield inputs, row["deck_ids"], row["seed"], {"competition": row, "replay_public": record_replay}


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


def report(receipts, anchors, runtime, *, practice=False):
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
    basis = "strong = 0" if receipts and receipts[0]["spec"]["season"] == S1 else "weak = 0"
    lines = ["## 本地测强", "", f"共 {len(scores)} 局，预估 BT 分 {estimate}（{basis}）。", "",
             "| 对手 | 胜 | 平 | 负 | 超时 | P50 ms | P95 ms | Max ms |",
             "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for opponent, counts in sorted(results.items()):
        latency = [f"{ns / 1e6:.3f}" for ns in decision_percentiles(timings[opponent]).values()]
        lines.append(f"| {opponent} | {counts[1]} | {counts[0.5]} | {counts[0]} | {timeouts[opponent]} | "
                     + " | ".join(latency) + " |")
    for title, table in (("S2 阵容槽位（CLI 0–4）", slots), ("S1 固定卡组", archetypes)):
        if table:
            lines += ["", f"### {title}", "", "| 卡组 | 胜 | 平 | 负 | 胜率 |",
                      "| --- | ---: | ---: | ---: | ---: |"]
            for key, counts in sorted(table.items()):
                wins, draws, losses_count = counts[1], counts[0.5], counts[0]
                lines.append(f"| {key} | {wins} | {draws} | {losses_count} | "
                             f"{wins / sum(counts.values()):.1%} |")
    if losses:
        lines += ["", "本方故障 " + "，".join(f"`{code}` {n} 局" for code, n in sorted(losses.items()))]
    summary = "\n".join(lines) + "\n"
    return summary + practice_summary(receipts, runtime) if practice else summary


def practice_summary(receipts, runtime):
    totals = Counter()
    decks = defaultdict(Counter)
    slots = defaultdict(set)
    examples = {}
    for receipt in receipts:
        spec = receipt["spec"]
        seat = spec["competition"]["challenger_seat"]
        totals.update(receipt["metrics"][seat].get("practice", {}))
        deck = spec["deck_ids"][seat]
        if spec["season"] == S2:
            slots[deck].add(spec["competition"]["deck_ids"][seat])
        score = seat_score(receipt, seat)
        decks[deck][score] += 1
        replay = Path("matches") / receipt["match_id"] / REPLAY_FILE
        if (receipt.get("replay") and (deck not in examples or score < examples[deck][0])
                and (runtime / replay).is_file()):
            examples[deck] = score, replay

    lines = ["", "### 本方练习诊断", ""]
    decisions = totals["decisions"]
    if decisions:
        capped = totals["at_elixir_cap"]
        lines.append(f"圣水溢出占比（按决策时已满 10 费估算） {capped / decisions:.1%}（{capped}/{decisions}）。"
                     f"技能可用但未选择释放 {totals['unused_ability_steps']} 个决策步。")
    else:
        lines.append("没有可统计的决策步。")
    if decks:
        lines += ["", "本方胜率最低的卡组（最多三套，回放优先选负局）", "",
                  "| 卡组 | 胜 / 局 | 胜率 | 示例回放 |", "| --- | ---: | ---: | --- |"]

    def win_rate(deck):
        return decks[deck][1] / decks[deck].total()

    for deck in sorted(decks, key=lambda key: (win_rate(key), key))[:3]:
        name = "CLI 槽位 " + "/".join(map(str, sorted(slots[deck]))) if deck in slots else deck
        link = "无回放"
        if deck in examples:
            score, replay = examples[deck]
            label = {1: "胜", 0.5: "平", 0: "负"}[score]
            link = f"[{label}局]({replay.as_posix()})"
        lines.append(f"| {name} | {decks[deck][1]} / {decks[deck].total()} | {win_rate(deck):.1%} | {link} |")
    return "\n".join(lines) + "\n"


def _fast_sample(rows, target_games):
    """Select target_games as symmetric pairs spread across opponents, categories and challenger decks."""
    if len(rows) <= target_games:
        return list(rows)
    pair_count = target_games // 2
    by_opponent = defaultdict(list)
    for i in range(0, len(rows) - 1, 2):
        pair = (rows[i], rows[i + 1])
        by_opponent[pair[0]["opponent"]].append(pair)
    # Interleave opponent buckets by their primary category (e.g. S2 gauntlet vs duel).
    groups = defaultdict(list)
    for opp, bucket in by_opponent.items():
        groups[bucket[0][0]["category"]].append(opp)
    opponents = []
    buckets = list(groups.values())
    while any(buckets):
        for group in buckets:
            if group:
                opponents.append(group.pop(0))

    used_own = Counter()
    used_other = Counter()
    used_cat = defaultdict(Counter)
    selected = []
    for turn in range(pair_count):
        opp = opponents[turn % len(opponents)]
        bucket = by_opponent[opp]
        if not bucket:
            opp = next(o for o in opponents if by_opponent[o])
            bucket = by_opponent[opp]

        def score(idx):
            pair = bucket[idx]
            own_decks = {row["deck_ids"][row["challenger_seat"]] for row in pair}
            other_decks = {row["deck_ids"][1 - row["challenger_seat"]] for row in pair}
            return (
                used_cat[opp][pair[0]["category"]],
                sum(used_own[d] for d in own_decks) / len(own_decks),
                sum(used_other[d] for d in other_decks) / len(other_decks),
                idx,
            )

        pair = bucket.pop(min(range(len(bucket)), key=score))
        selected.extend(pair)
        used_cat[opp][pair[0]["category"]] += 1
        for d in {row["deck_ids"][row["challenger_seat"]] for row in pair}:
            used_own[d] += 1
        for d in {row["deck_ids"][1 - row["challenger_seat"]] for row in pair}:
            used_other[d] += 1
    return selected


def challenge(files, metadata, *, runtime, workers=2, mode="pr", local=False, candidate=False):
    season = metadata["season"]
    if candidate and season != S1:
        raise ValueError("candidate anchors are only available for S1")
    config = load_anchors(season, candidate=True) if candidate else load_anchors(season)
    gate_entries = ({entry["id"]: entry for entry in config["anchors"]} if season == S1
                    else cross_season_anchors(config))
    duel_entries = {} if season == S1 else {entry["id"]: entry for entry in config["anchors"]}
    gates = list(gate_entries)
    if season == S1:
        rows = s1_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"], local=True)
        if mode == "full":
            rows += s1_schedule(list(load_decks()), gates, metadata["sha256"], salt=config["salt"],
                                local=True, stage="full")
        if mode == "fast":
            rows = s1_fast_sample(rows) if len(gates) == 6 else _fast_sample(rows, 24)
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
            rows = _fast_sample(rows, 20)
    entries = {**gate_entries, **duel_entries}
    opponents = {key: anchor_opponent(entries[key]) for key in sorted({row["opponent"] for row in rows})}
    ratings = {key: entry["rating"] for key, entry in entries.items()}
    jobs = match_jobs(rows, (files, {}), opponents, replay_public=True, practice_diagnostics=True,
                      replay_interval=FULL_REPLAY_INTERVAL if mode == "full" else 1)
    receipts = evaluate_many(jobs, runtime=runtime, season=season, local=local, workers=workers)
    summary = report(receipts, ratings, runtime, practice=True)
    if candidate and any(value is None for value in ratings.values()):
        summary += "\n本次使用候选赛程。预估 BT 仅使用已有定标记录的锚点。\n"
    if season == S1 and mode == "fast":
        counts = Counter(row["opponent"] for row in rows)
        summary += (f"\n快速档每位对手 {min(counts.values())}–{max(counts.values())} 局，"
                    f"合计覆盖 {len({deck for row in rows for deck in row['deck_ids']})} 套牌。"
                    "单个对阵的样本量有限。\n")
    return receipts, summary


def main(argv=None):
    from workspace.check import submission_files

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--author", help="verified submission owner")
    parser.add_argument("--output", type=Path, help="directory for summary.md and match ledger")
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--local", action="store_true", help="run trusted code using the host toolchain")
    parser.add_argument("--candidate", action="store_true", help="use a pending S1 roster if available, otherwise the official roster")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--fast", action="store_true",
                       help="run stratified 24 S1 or 20 S2 practice games across all anchors")
    group.add_argument("--full", action="store_true", help=f"run 600 S1 or 300 S2 games, recording one replay every {FULL_REPLAY_INTERVAL} games")
    args = parser.parse_args(argv)
    mode = "fast" if args.fast else "full" if args.full else "pr"
    started_epoch = time.time()
    try:
        files, metadata = submission_files(args.package, args.author)
        warn_if_participant_paused(args.package, root=ROOT)
        output = args.output or RUNTIME / "challenge" / metadata["season"] / args.package.name / metadata["sha256"]
        if args.candidate and args.output is None:
            output /= "candidate"
        receipts, summary = challenge(files, metadata, runtime=output, workers=args.workers,
                                      mode=mode, local=args.local, candidate=args.candidate)
    except (ValueError, OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
    atomic(output / "summary.md", summary.encode())
    write(output / "match-ids.json", [receipt["match_id"] for receipt in receipts])
    print(summary, end="")
    print(output / "summary.md")
    faults = sum(
        r["status"] == "bot_fault" and r["fault"]["seat"] == r["spec"]["competition"]["challenger_seat"]
        for r in receipts
    )
    match = re.search(r"预估 BT 分 ([+-]?\d+(?:\.\d+)?)", summary)
    bt_estimate = float(match.group(1)) if match else None
    notice = record_hook(
        args.package,
        f"challenge_{mode}",
        note=f"本地 {mode} 测强（{len(receipts)} 局）",
        metrics={"mode": mode, "matches": len(receipts), "bt_estimate": bt_estimate, "faults": faults,
                 "rating_basis": S1_BASIS if metadata["season"] == S1 else S2_BASIS},
        referee_package_sha256=metadata["sha256"], started_epoch=started_epoch,
        root=ROOT,
    )
    if notice:
        print(notice, file=sys.stderr)
    return int(faults > 0)


if __name__ == "__main__":
    sys.exit(main())
