"""Print a short tactical summary of a PUBLIC replay or match receipt."""
import argparse
import gzip
import json
from pathlib import Path
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee import records, replay


def _checked_receipt(data):
    if not isinstance(data, dict) or data.get("schema") != "cr.match.v1":
        raise ValueError("需要 cr.match.v1 回执或 cr-benchmark.replay.v1 回放")
    checksum = data.pop("sha256")
    if records.digest(data) != checksum:
        raise ValueError("回执校验失败")
    records.validate(data)
    return data


def _load(path):
    """Pair a local match or published artifact only with its corresponding file."""
    receipt = None
    if path.suffix == ".gz":
        peer = None
        if path.name == replay.FILE:
            peer = path.with_name("receipt.json")
        elif path.parent.name == "replays":
            peer = path.parent.parent / "receipts" / path.stem
        if peer and peer.is_file():
            receipt = _checked_receipt(json.loads(peer.read_bytes()))
    else:
        doc = json.loads(path.read_bytes())
        if isinstance(doc, dict) and doc.get("schema") == replay.SCHEMA:
            return doc, None
        receipt = _checked_receipt(doc)
        if "replay" not in receipt:
            return None, receipt
        if path.parent.name == "receipts":
            path = path.parent.parent / "replays" / (receipt["match_id"] + ".json.gz")
        else:
            path = path.with_name(replay.FILE)
        if not path.is_file():
            return None, receipt
    raw = replay.replay_bytes(path, receipt) if receipt is not None else path.read_bytes()
    doc = json.loads(gzip.decompress(raw))
    if not isinstance(doc, dict) or doc.get("schema") != replay.SCHEMA:
        raise ValueError("只支持 cr-benchmark.replay.v1 回放")
    return doc, receipt


def _spectator_lines(doc, all_events):
    cards = [{}, {}]
    timeline = []
    names = doc.get("card_names", {})
    labels = {"play": "出牌", "reveal": "揭牌", "position_revealed": "落点揭示", "ability": "技能"}
    for event in doc["events"]:
        kind, seat, card_id = event["kind"], event["owner"], event["card_id"]
        name = names.get(str(card_id), str(card_id))
        cards[seat][card_id] = name
        detail = f"{'AB'[seat]} {labels[kind]} {name}"
        if kind == "ability":
            detail += " " + event["ability_id"]
        if event.get("position") is not None:
            detail += f" @({event['position'][0]}, {event['position'][1]})"
        timeline.append((event["tick"], kind, detail))

    fallen = set()
    for frame in doc["frames"]:
        for tower in frame["towers"]:
            key = tower["owner"], tower["entity_id"]
            if tower.get("hitpoints") == 0 and key not in fallen:
                fallen.add(key)
                tick = frame["tick"]
                recent = [e["kind"] for e in doc["events"]
                          if e["owner"] == key[0] and tick - 100 <= e["tick"] < tick]
                plays = recent.count("play") + recent.count("reveal")
                detail = (f"{'AB'[key[0]]} 失塔 {tower['tower_kind']}，此前 100 tick 本方公开记录"
                          f"出牌/揭牌 {plays} 条、技能 {recent.count('ability')} 次")
                timeline.append((tick, "tower", detail))
    timeline.sort(key=lambda item: item[0])
    for i, revealed in enumerate(cards):
        yield f"{'AB'[i]} 已揭示 {len(revealed)} 张：" + ("、".join(revealed.values()) or "无")

    # Preserve all tower losses and the last public play before each loss.
    # Opening and closing events show each type, even in games without a tower loss.
    show = set()
    prev_play = None
    for i, (_, kind, _) in enumerate(timeline):
        if kind in ("play", "reveal"):
            prev_play = i
        elif kind == "tower":
            show.add(i)
            if prev_play is not None:
                show.add(prev_play)
    for kinds in (("play", "reveal"), ("ability",)):
        seq = [i for i, (_, kind, _) in enumerate(timeline) if kind in kinds]
        show.update(seq[:3] + seq[-3:])
    if all_events:
        show = range(len(timeline))
    yield f"公开时间线（{len(show)}/{len(timeline)} 条，tick；落点为绝对坐标，每格 1000）"
    for i in sorted(show):
        tick, _, detail = timeline[i]
        yield f"  {tick:>5}  {detail}"

    for seat in (0, 1):
        towers = [t for t in doc["frames"][-1]["towers"]
                  if t["owner"] == seat and t["hitpoints"] is not None and t["hitpoints"] > 0]
        if towers:
            lowest = min(towers, key=lambda tower: tower["hitpoints"])
            yield f"{'AB'[seat]} 终局最低存活塔：{lowest['tower_kind']}，剩余 {lowest['hitpoints']} HP"


def summary(doc, receipt, all_events=False):
    yield f"对局 {(doc or receipt)['match_id']}"
    if receipt and receipt["status"] == "bot_fault":
        fault = receipt["fault"]
        yield f"终局：{'AB'[fault['seat']]} 判负，{fault['code']}，tick {fault.get('tick', '?')}"
    else:
        result = (doc or receipt)["result"]
        winner = result["winner"]
        crowns = result["crowns"]
        outcome = "平局" if winner is None else "AB"[winner] + " 胜"
        yield f"终局：{outcome}，皇冠 A {crowns[0]}–{crowns[1]} B，tick {result['tick']}，{result['finish']}"
    if doc:
        yield from _spectator_lines(doc, all_events)
    else:
        yield "无配套回放，已揭示卡牌和失塔时间线不可用。"
    if receipt:
        for seat, metrics in enumerate(receipt.get("metrics", [])):
            if metrics.get("timeouts"):
                yield f"{'AB'[seat]} 决策超时 {metrics['timeouts']} 次"
            practice = metrics.get("practice")
            if practice and practice["decisions"]:
                yield (f"{'AB'[seat]} 练习诊断：满 10 费 {practice['at_elixir_cap']}/{practice['decisions']} 步，"
                       f"技能可用未释放 {practice['unused_ability_steps']} 步。")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="replay.json.gz or receipt.json")
    parser.add_argument("--all-events", action="store_true", help="显示完整时间线，含稍后揭示的落点")
    args = parser.parse_args(argv)
    try:
        doc, receipt = _load(args.path)
        print("\n".join(summary(doc, receipt, args.all_events)))
    except (OSError, EOFError, ValueError, KeyError, TypeError, IndexError, zlib.error) as exc:
        parser.exit(1, f"读取回放或回执失败：{exc}\n")


if __name__ == "__main__":
    main()
