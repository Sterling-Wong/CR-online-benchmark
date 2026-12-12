"""Compare audited candidate releases against the same PPO on matched openings."""

from collections import defaultdict
import random

from referee import anchors, records
from referee.rating import seat_score


def openings(ledger, name):
    games = defaultdict(dict)
    for path in sorted(ledger.glob("matches/*/receipt.json")):
        receipt = records.read_receipt(path)
        spec = receipt["spec"]
        bots = spec["bots"]
        seat = [bot["official"] for bot in bots].index(name)
        if bots[1 - seat]["official"] != anchors.S1_PPO:
            raise ValueError("expected the PPO reference")
        key = (spec["competition"]["category"], tuple(spec["deck_ids"]), spec["seed"],
               records.digest(bots[1 - seat]))
        if seat in games[key]:
            raise ValueError("duplicate PPO opening and seat")
        games[key][seat] = seat_score(receipt, seat)
    if not games or any(set(seats) != {0, 1} for seats in games.values()):
        raise ValueError("PPO comparison requires both seats at each opening")
    return games


def paired_change(current, previous):
    if current.keys() != previous.keys():
        raise ValueError("PPO checkpoint or scheduled openings differ between revisions")
    strata = defaultdict(list)
    better = worse = 0
    for key in sorted(current):
        delta = [current[key][seat] - previous[key][seat] for seat in (0, 1)]
        better += sum(d > 0 for d in delta)
        worse += sum(d < 0 for d in delta)
        strata[key[0]].append(sum(delta) / 2)
    count = len(current)
    change = sum(sum(group) for group in strata.values()) / count
    rng = random.Random(4087)
    draws = sorted(sum(sum(rng.choices(group, k=len(group))) for group in strata.values()) / count
                   for _ in range(2000))
    tail = int(.025 * (len(draws) - 1))
    return {"opening_pairs": count, "games": 2 * count, "improved_games": better, "worsened_games": worse,
            "score_change": change, "paired_95": [draws[tail], draws[-1 - tail]]}


def write_comparison(root, page):
    output = {}
    for name in ("expert", "master"):
        previous = name + "_previous"
        old = root / f"ledger-{previous}-{anchors.S1_PPO}"
        if old.is_dir():
            new = root / f"ledger-{name}-{anchors.S1_PPO}"
            output[name] = paired_change(openings(new, name), openings(old, previous))
    if not output:
        return
    records.write(root / "reports" / "ppo-revision-comparison.json", output)
    with page.open("a") as out:
        print("\n### 相同开局下对 PPO 的版本收益\n", file=out)
        print("按镜像和跨卡组分层抽样，每次将同一种子、同一卡组的两场换边局一起抽取。\n", file=out)
        print("| BOT | 开局对数 | 改善 / 退步局数 | 得分率变化 | 配对 95% 区间 |", file=out)
        print("|---|---:|---:|---:|---:|", file=out)
        for name, entry in output.items():
            low, high = entry["paired_95"]
            print(f"| {name} | {entry['opening_pairs']} | {entry['improved_games']} / {entry['worsened_games']} "
                  f"| {100 * entry['score_change']:+.2f} 个百分点 | {100 * low:+.2f} 至 {100 * high:+.2f} 个百分点 |",
                  file=out)
