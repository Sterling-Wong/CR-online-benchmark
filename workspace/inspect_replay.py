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


def _build_timeline(doc):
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
        for tower in frame.get("towers", ()):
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
    return cards, timeline


def _spectator_lines(doc, all_events):
    cards, timeline = _build_timeline(doc)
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


def _parse_window(text):
    parts = text.split(":")
    if len(parts) != 2 or (not parts[0].strip() and not parts[1].strip()):
        raise ValueError("时间窗格式应为 START:END（如 1500:1850、1500: 或 :500）")
    start = int(parts[0]) if parts[0].strip() else 0
    end = int(parts[1]) if parts[1].strip() else None
    if start < 0 or (end is not None and end < start):
        raise ValueError("时间窗起止 tick 非法（需满足 0 <= START <= END）")
    return start, end


def _format_entity(entity, flying):
    name = entity.get("name") or "?"
    tags = []
    kind = entity.get("entity_kind")
    if kind == "building":
        tags.append("建筑")
    elif kind == "area":
        tags.append("区域")
    elif kind == "projectile":
        tags.append("投射物")
    if name in flying:
        tags.append("空")
    tag = f"[{'/'.join(tags)}]" if tags else ""
    parts = [f"{name}#{entity.get('entity_id', '?')}{tag}"]
    if (pos := entity.get("position")) is not None:
        parts.append(f"@({pos[0]},{pos[1]})")
    hp = entity.get("hitpoints")
    max_hp = entity.get("max_hitpoints")
    if hp is not None:
        hp_text = f"{hp}/{max_hp}" if max_hp is not None else str(hp)
        if (shield := entity.get("shield")) and shield > 0:
            hp_text += f"+S{shield}"
        parts.append(hp_text)
    return " ".join(parts)


def _format_frame(frame, flying):
    tick = frame["tick"]
    elapsed = frame.get("elapsed_ms")
    sec = f"{elapsed / 1000:.1f}s" if elapsed is not None else f"{tick * 0.05:.1f}s"
    meta = [sec]
    if phase := frame.get("phase"):
        meta.append(phase)
    if (mult := frame.get("elixir_multiplier")) is not None:
        meta.append(f"{mult:g}x")
    crowns = frame.get("crowns", [0, 0])
    yield f"帧 tick {tick}（{', '.join(meta)}）| 皇冠 A {crowns[0]}–{crowns[1]} B"
    short_kind = {"king": "K", "princess_left": "L", "princess_right": "R"}
    for seat in (0, 1):
        towers = [t for t in frame.get("towers", ()) if t.get("owner") == seat]
        if towers:
            items = []
            for t in towers:
                label = short_kind.get(t.get("tower_kind"), t.get("tower_kind") or "T")
                hp = t.get("hitpoints")
                max_hp = t.get("max_hitpoints")
                hp_text = "?" if hp is None else (f"{hp}/{max_hp}" if max_hp is not None else str(hp))
                items.append(f"{label} {hp_text}")
            yield f"  {'AB'[seat]} 塔：" + "，".join(items)
    for seat in (0, 1):
        entities = [e for e in frame.get("entities", ()) if e.get("owner") == seat]
        if entities:
            yield f"  {'AB'[seat]} 实体（{len(entities)}）：" + "；".join(_format_entity(e, flying) for e in entities)
        else:
            yield f"  {'AB'[seat]} 实体（0）：无"


def _frame_window_lines(doc, *, tick=None, window=None, step=50):
    frames = doc.get("frames") or []
    if not frames:
        yield "回放不包含棋盘帧。"
        return
    if step < 1:
        raise ValueError("--step 必须为正整数")
    flying = set(doc.get("flying_names", ()))
    _, timeline = _build_timeline(doc)
    if tick is not None:
        chosen = frames[0]
        for frame in frames:
            if frame["tick"] <= tick:
                chosen = frame
            else:
                break
        lo, hi = max(0, chosen["tick"] - 50), chosen["tick"] + 25
        yield from _format_frame(chosen, flying)
        nearby = [item for item in timeline if lo <= item[0] <= hi]
        yield f"附近事件（tick {lo}–{hi}，共 {len(nearby)} 条）"
        for t, _, detail in nearby:
            yield f"  {t:>5}  {detail}"
        return

    start, end = _parse_window(window)
    last_tick = frames[-1]["tick"]
    hi = last_tick if end is None else end
    in_range = [frame for frame in frames if start <= frame["tick"] <= hi]
    events = [item for item in timeline if start <= item[0] <= hi]
    yield f"时间窗事件（tick {start}–{hi}，共 {len(events)} 条）"
    for t, _, detail in events:
        yield f"  {t:>5}  {detail}"
    if not in_range:
        yield f"时间窗 tick {start}–{hi} 内无采样帧（回放范围 {frames[0]['tick']}–{last_tick}）。"
        return
    sampled = [in_range[0]]
    for frame in in_range[1:-1]:
        if frame["tick"] - sampled[-1]["tick"] >= step:
            sampled.append(frame)
    if len(in_range) > 1 and sampled[-1]["tick"] != in_range[-1]["tick"]:
        sampled.append(in_range[-1])
    yield f"时间窗帧态势（步长 ≥ {step} tick，共 {len(sampled)} 帧）"
    for frame in sampled:
        yield from _format_frame(frame, flying)


def summary(doc, receipt, all_events=False, *, tick=None, window=None, step=50):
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
        if tick is not None or window is not None:
            yield from _frame_window_lines(doc, tick=tick, window=window, step=step)
        else:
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
    focus = parser.add_mutually_exclusive_group()
    focus.add_argument("--tick", type=int, help="查看指定 tick（取不晚于该 tick 的最近帧）的塔血、场上实体与附近事件")
    focus.add_argument("--window", help="查看指定 tick 区间（START:END，如 1500:1850）的事件与帧态势")
    parser.add_argument("--step", type=int, default=50, help="--window 模式下的帧采样步长（tick，默认 50 即 2.5 s）")
    args = parser.parse_args(argv)
    try:
        doc, receipt = _load(args.path)
        print("\n".join(summary(doc, receipt, args.all_events, tick=args.tick, window=args.window, step=args.step)))
    except (OSError, EOFError, ValueError, KeyError, TypeError, IndexError, zlib.error) as exc:
        parser.exit(1, f"读取回放或回执失败：{exc}\n")


if __name__ == "__main__":
    main()
