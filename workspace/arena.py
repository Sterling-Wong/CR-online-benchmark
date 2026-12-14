"""Run fast symmetric batch matches or A/B version comparisons against chosen opponents."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.season import load_decks
from referee.anchors import anchor_opponent, load_anchors
from referee.battle import decision_percentiles
from referee.deckbuild import LINEUP_FILES, S1, S2, SUBMISSION_SEASONS
from referee.evaluate import evaluate_many
from referee.packages import check_submission_path, directory, inspect
from referee.rating import seat_score
from referee.records import RUNTIME, atomic, write
from referee.replay import FILE as REPLAY_FILE

OFFICIAL_ALIASES = {
    "weak": ("bots/weak", "weak-duel"),
    "mid": ("bots/mid", "mid-duel"),
    "strong": ("bots/strong", "strong-duel"),
    "expert": ("bots/expert", None),
    "master": ("bots/master", None),
    "ppo": ("bots/moonlight_ppo_basic_128", "ppo-duel"),
    "moonlight_ppo_basic_128": ("bots/moonlight_ppo_basic_128", "ppo-duel"),
}


def _load_package(path, *, season=None):
    resolved = path.resolve()
    files = directory(resolved)
    inferred = None
    if resolved.parent.parent == ROOT / "submissions":
        inferred, _ = check_submission_path(resolved.relative_to(ROOT).as_posix())
        inspect(files, season=inferred)
    else:
        inspect(files, allow_legacy=True, season=season)
    origin = {"official": resolved.name} if resolved.parent == ROOT / "bots" else {}
    return (files, origin), inferred


def _resolve_opponent(token, season):
    if token in OFFICIAL_ALIASES:
        bot_dir, duel_id = OFFICIAL_ALIASES[token]
        if season == S2:
            entries = {entry["id"]: entry for entry in load_anchors(S2)["anchors"]}
            if duel_id in entries:
                return duel_id, anchor_opponent(entries[duel_id])
        entry, _ = _load_package(ROOT / bot_dir)
        label = "moonlight_ppo_basic_128" if token == "ppo" else token
        return label, entry
    path = Path(token)
    if not path.is_absolute():
        path = (Path.cwd() / path) if (Path.cwd() / path).exists() else (ROOT / path)
    entry, _ = _load_package(path)
    return path.name, entry


def _deck_pairs(season, pairs, *, decks=None, mirror=False, opponent_has_lineup=False):
    pool = sorted(load_decks())
    if season == S1:
        chosen = list(decks) if decks else pool
        unknown = [d for d in chosen if d not in pool]
        if unknown:
            raise ValueError(f"unknown S1 deck(s): {', '.join(unknown)}")
        n = len(chosen)
        stride = max(1, n // max(1, pairs))
        result = []
        for i in range(pairs):
            a = chosen[(i * stride) % n]
            if mirror or n == 1:
                b = a
            else:
                # Alternate mirror and cross-deck pairs unless --mirror is requested.
                b = a if i % 2 == 0 else chosen[(i * stride + max(1, n // 2)) % n]
            result.append((a, b))
        return result

    # S2: challenger uses lineup slots 0..4 (or user-specified subset).
    slots = [int(d) for d in decks] if decks else list(range(5))
    if any(not 0 <= s < 5 for s in slots):
        raise ValueError("S2 --decks expects lineup slot indices in 0..4")
    result = []
    for i in range(pairs):
        a = slots[i % len(slots)]
        if opponent_has_lineup:
            b = (a + 1 + (i // len(slots))) % 5
        else:
            b = pool[(i * 5) % len(pool)]
        result.append((a, b))
    return result


def build_jobs(player, opponents, *, season, pairs, decks=None, mirror=False,
               seed_start=20001, record_replay=True):
    jobs = []
    for opp_idx, (label, opp_entry) in enumerate(opponents):
        opp_has_lineup = bool(LINEUP_FILES.intersection(opp_entry[0]))
        deck_pairs = _deck_pairs(season, pairs, decks=decks, mirror=mirror,
                                 opponent_has_lineup=opp_has_lineup)
        for pair_idx, (deck_a, deck_b) in enumerate(deck_pairs):
            seed = seed_start + opp_idx * 1000 + pair_idx
            for seat in (0, 1):
                inputs = (player, opp_entry) if seat == 0 else (opp_entry, player)
                # S1 swaps decks alongside seats; S2 keeps each bot's own deck/slot and swaps seats.
                match_decks = [deck_a, deck_b] if (season == S1 or seat == 0) else [deck_b, deck_a]
                meta = {
                    "opponent": label,
                    "challenger_seat": seat,
                    "deck_ids": match_decks,
                    "seed": seed,
                    "practice_diagnostics": True,
                }
                jobs.append((inputs, match_decks, seed, {"competition": meta, "replay_public": record_replay}))
    return jobs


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
    p95 = (receipt.get("metrics") or [{}, {}])[seat].get("decision_percentiles_ns", {}).get("p95")
    if p95:
        yield p95


def summarize(receipts, runtime, *, challenger_label, season):
    results = defaultdict(Counter)
    crown_diff = Counter()
    timeouts = Counter()
    timings = defaultdict(list)
    faults = Counter()
    practice = Counter()
    losses = []

    for receipt in receipts:
        comp = receipt["spec"]["competition"]
        seat, opp = comp["challenger_seat"], comp["opponent"]
        score = seat_score(receipt, seat)
        results[opp][score] += 1
        metrics = receipt["metrics"][seat]
        timeouts[opp] += metrics.get("timeouts", 0)
        timings[opp].extend(_samples(receipt, runtime, seat))
        practice.update(metrics.get("practice", {}))
        if receipt["status"] == "completed":
            crowns = receipt["result"]["crowns"]
            diff = crowns[seat] - crowns[1 - seat]
            crown_diff[opp] += diff
        else:
            diff = -3 if receipt["fault"]["seat"] == seat else 3
            crown_diff[opp] += diff
            if receipt["fault"]["seat"] == seat:
                faults[receipt["fault"]["code"]] += 1
        if score < 1:
            replay_path = runtime / "matches" / receipt["match_id"] / REPLAY_FILE
            losses.append((score, diff, opp, comp["deck_ids"][seat], comp["deck_ids"][1 - seat],
                           seat, receipt["match_id"], replay_path if replay_path.is_file() else None))

    total_w = sum(c[1] for c in results.values())
    total_d = sum(c[0.5] for c in results.values())
    total_l = sum(c[0] for c in results.values())
    total = total_w + total_d + total_l
    net_crowns = sum(crown_diff.values())
    win_rate = (total_w + 0.5 * total_d) / total if total else 0.0

    lines = [
        f"## 轻量对称批测 / A-B 对比（{challenger_label} · {season}）",
        "",
        f"共 **{total}** 局：胜 **{total_w}** / 平 **{total_d}** / 负 **{total_l}**"
        f"（得分率 **{win_rate:.1%}**，净皇冠 **{net_crowns:+d}**）。",
        "",
        "| 对手 | 胜 | 平 | 负 | 得分率 | 净皇冠 | 超时 | P50 ms | P95 ms | Max ms |",
        "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for opp in sorted(results):
        c = results[opp]
        n = c[1] + c[0.5] + c[0]
        rate = (c[1] + 0.5 * c[0.5]) / n if n else 0.0
        lat = [f"{ns / 1e6:.2f}" for ns in decision_percentiles(timings[opp]).values()]
        lines.append(f"| {opp} | {c[1]} | {c[0.5]} | {c[0]} | {rate:.1%} | {crown_diff[opp]:+d} | "
                     f"{timeouts[opp]} | " + " | ".join(lat) + " |")
    if faults:
        lines += ["", "本方故障：" + "，".join(f"`{code}` {n} 局" for code, n in sorted(faults.items()))]
    decisions = practice["decisions"]
    if decisions:
        capped = practice["at_elixir_cap"]
        lines += [
            "",
            f"练习诊断：满 10 费占比 **{capped / decisions:.1%}**（{capped}/{decisions}），"
            f"技能可用未释放 **{practice['unused_ability_steps']}** 步。",
        ]
    if losses:
        losses.sort(key=lambda item: (item[0], item[1], item[2], item[6]))
        lines += ["", "### 代表性负/平局回放（最多 5 局）", "",
                  "| 对手 | 己方牌 / 对手牌 | 席位 | 结果 | 回放路径 |",
                  "| --- | --- | ---: | --- | --- |"]
        for score, diff, opp, d_own, d_opp, seat, mid, rpath in losses[:5]:
            tag = "平" if score == 0.5 else f"负（{diff:+d} 冠）"
            path_text = f"`{rpath}`" if rpath is not None else f"无回放（`{mid[:12]}`）"
            lines.append(f"| {opp} | `{d_own}` vs `{d_opp}` | {seat} | {tag} | {path_text} |")
    return "\n".join(lines) + "\n", sum(faults.values())


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="challenger bot package directory")
    parser.add_argument("--opponent", nargs="+", default=["mid", "strong", "ppo"],
                        help="one or more opponents: weak/mid/strong/expert/master/ppo or a bot package path")
    parser.add_argument("--pairs", type=int, default=4,
                        help="symmetric seat-swapped pairs per opponent (default: 4 pairs = 8 games/opponent)")
    parser.add_argument("--decks", nargs="+", help="S1 preset IDs (e.g. p01 p07) or S2 lineup slots (0..4)")
    parser.add_argument("--mirror", action="store_true", help="force mirror decks in S1 (ideal for A/B version tests)")
    parser.add_argument("--seed-start", type=int, default=20001, help="starting local practice seed (default: 20001)")
    parser.add_argument("--season", type=lambda v: SUBMISSION_SEASONS.get(v, v), choices=(S1, S2),
                        help="auto-inferred from package path or deck(s).json")
    parser.add_argument("--workers", type=int, default=2, help="parallel match workers (default: 2)")
    parser.add_argument("--local", action="store_true", help="use host g++/Python for trusted bots")
    parser.add_argument("--output", type=Path, help="output directory for summary.md and match replays")
    parser.add_argument("--no-replay", action="store_true", help="skip recording .json.gz replays")
    args = parser.parse_args(argv)

    if args.pairs < 1 or args.workers < 1:
        parser.error("--pairs and --workers must be positive")
    try:
        player, inferred = _load_package(args.package, season=args.season)
        season = args.season or inferred or (S2 if LINEUP_FILES.intersection(player[0]) else S1)
        opponents = []
        seen = Counter()
        for token in args.opponent:
            label, entry = _resolve_opponent(token, season)
            seen[label] += 1
            if seen[label] > 1:
                label = f"{label}#{seen[label]}"
            opponents.append((label, entry))
        jobs = build_jobs(player, opponents, season=season, pairs=args.pairs, decks=args.decks,
                          mirror=args.mirror, seed_start=args.seed_start, record_replay=not args.no_replay)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")

    output = args.output
    if output is None:
        versions = [(label, inspect(entry[0], allow_legacy=True)["sha256"])
                    for label, entry in [(args.package.name, player), *opponents]]
        tag_src = json.dumps([versions, args.pairs, args.decks, args.mirror, args.seed_start,
                              args.local, args.no_replay], ensure_ascii=False)
        tag = hashlib.sha256(tag_src.encode()).hexdigest()[:16]
        output = RUNTIME / "arena" / season / args.package.name / tag
    try:
        receipts = evaluate_many(jobs, runtime=output, season=season, local=args.local, workers=args.workers)
    except (ValueError, OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
    report, fault_count = summarize(receipts, output, challenger_label=args.package.name, season=season)
    atomic(output / "summary.md", report.encode("utf-8"))
    write(output / "match-ids.json", [r["match_id"] for r in receipts])
    print(report, end="")
    print(output / "summary.md")
    return int(fault_count > 0)


if __name__ == "__main__":
    sys.exit(main())
