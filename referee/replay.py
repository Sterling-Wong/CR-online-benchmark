"""Export and publish the spectator projection of a completed match."""
from functools import lru_cache
import gzip
import hashlib
import json
import re
import zlib

from workspace.sdk.cr_benchmark import COLS, ROWS

from . import records


SCHEMA = "cr-benchmark.replay.v1"
FILE = "replay.json.gz"
FRAME_INTERVAL = 5
PLAY_EVENTS = {
    "action_executed": "play",
    "card_revealed": "reveal",
    "action_position_revealed": "position_revealed",
}
TOWER_FIELDS = ("entity_id", "owner", "name", "position", "hitpoints", "max_hitpoints",
                "tower_kind", "active")
ENTITY_FIELDS = ("entity_id", "owner", "name", "position", "hitpoints", "max_hitpoints",
                 "entity_kind")


def pick(row, fields):
    return {key: row[key] for key in fields}


@lru_cache(maxsize=1)
def spectator_catalog():
    """Public catalog used by new exports and the historical replay viewer."""
    stats = json.loads((records.ROOT / "seasons/s2-deckbuild/cards_stats.json").read_bytes())
    cards = {}
    abilities = {}
    for base in stats["cards"].values():
        for form in base["forms"].values():
            cards[form["id"]] = {"cost": form["cost"], "radius": form["spell_radius"]}
            if ability := form.get("ability"):
                abilities[ability["id"]] = ability["cost"]
    return {"cards": cards, "abilities": abilities, "flying": stats.get("airborne_units", [])}


def viewer_document():
    template = (records.ROOT / "site/viewer.html").read_text()
    catalog = json.dumps(spectator_catalog(), ensure_ascii=False, separators=(",", ":")).replace("<", r"\u003c")
    return template.replace('id="public-catalog">{}</script>', f'id="public-catalog">{catalog}</script>').encode()


class Replay:
    def __init__(self, match_id, bots=()):
        self.match_id = match_id
        self.participants = [{key: bot[key] for key in ("name", "model", "track") if bot.get(key)}
                             for bot in bots]
        self.frames = []
        self.events = []
        self.towers = {}
        self.cursors = [0, 0]

    def capture(self, views, *, terminal=False):
        """Record reveals from the opponent's view and sample both visible halves."""
        first, second = views
        tick = first["tick"]
        if first["owner"] != 0 or second["owner"] != 1 or second["tick"] != tick:
            raise ValueError("expected the two PUBLIC views at a single tick")
        for viewer, view in enumerate(views):
            events = view["events"]
            if len(events) < self.cursors[viewer]:
                raise ValueError("PUBLIC replay events moved backwards")
            for event in events[self.cursors[viewer]:]:
                kind = PLAY_EVENTS.get(event["event_type"])
                if event["owner"] == 1 - viewer and kind:
                    public = dict(kind=kind, **pick(event, ("owner", "tick", "card_id", "position")))
                    if (cost := event.get("data", {}).get("effective_cost")) is not None:
                        public["cost"] = cost
                    self.events.append(public)
            self.cursors[viewer] = len(events)

        if self.frames and tick - self.frames[-1]["tick"] < FRAME_INTERVAL and not terminal:
            return
        towers = {}
        entities = []
        for viewer, view in enumerate(views):
            owner = 1 - viewer
            for row in view["towers"]:
                if row["owner"] == owner:
                    towers[(owner, row["entity_id"])] = {**pick(row, TOWER_FIELDS),
                                                            "tower_troop_id": row.get("tower_troop_id")}
            entities.extend({**pick(row, ENTITY_FIELDS), "shield": row.get("shield")} for row in view["entities"] if row["owner"] == owner)
        for key in self.towers.keys() - towers.keys():
            # The engine can remove the tower's row on destruction. Retain its footprint.
            towers[key] = {**self.towers[key], "active": False, "hitpoints": 0}
        self.towers = towers
        self.frames.append(dict(tick=tick, elapsed_ms=first["time"]["elapsed_ms"],
                                phase=first.get("phase"), elixir_multiplier=first["time"].get("elixir_multiplier"),
                                crowns=[row["crowns"] for row in first["players"]],
                                towers=[towers[key] for key in sorted(towers)],
                                entities=sorted(entities, key=lambda row: (row["owner"], row["entity_id"]))))

    def export(self, folder, result, attempts):
        from engine.catalog import load_catalog
        from engine.runtime import tables_path
        from engine.season import RANKED_MODE

        # Skill events come from executed commands. The seat's source entity ID and
        # pending commands are private, so the timeline receives the public activation only.
        catalog = spectator_catalog()
        for action in attempts:
            if action["kind"] == "activate_ability" and action["status"] == "executed":
                activation = dict(tick=action["due"] + 1, owner=action["owner"], kind="ability",
                                  card_id=action["card"], ability_id=action["ability_id"], position=None)
                if (cost := catalog["abilities"].get(action["ability_id"])) is not None:
                    activation["cost"] = cost
                self.events.append(activation)
        events = sorted(self.events, key=lambda item: item["tick"])
        revealed = {item["card_id"] for item in events}
        cards, _, modes, timelines = load_catalog(tables_path())
        timeline = timelines.get(modes.get(RANKED_MODE[0]), {})
        # Store only static attributes of names the spectator actually saw.
        entities = {row["name"] for frame in self.frames for row in frame["entities"]}
        flying = sorted(entities.intersection(catalog["flying"]))
        spells = {card: catalog["cards"][card] for card in revealed if card in catalog["cards"]}
        for card, cost in cards.values():
            if card in revealed:
                spells.setdefault(card, {"cost": cost})
        names = {card_id: name for name, (card_id, _) in cards.items() if card_id in revealed}
        replay = dict(schema=SCHEMA, match_id=self.match_id,
                      board=dict(cols=COLS, rows=ROWS, units_per_cell=1000),
                      result=pick(result, ("winner", "tick", "crowns", "finish")),
                      frames=self.frames, events=events, card_names=names,
                      participants=self.participants, flying_names=flying, card_stats=spells,
                      initial_elixir=timeline.get("StartingElixir"),
                      base_bar_ms=(timeline.get("ElixirFullBarMS") or [None])[0])
        compressed = gzip.compress(records.canonical(replay), mtime=0)
        records.atomic(folder / FILE, compressed)
        return dict(schema=SCHEMA, sha256=hashlib.sha256(compressed).hexdigest())


def _decode_timeline(raw):
    try:
        data = json.loads(gzip.decompress(raw))
    except (OSError, EOFError, ValueError, zlib.error) as exc:
        raise ValueError("无法解压或解析回放 JSON") from exc
    if not isinstance(data, dict) or data.get("schema") != SCHEMA:
        raise ValueError(f"需要 {SCHEMA} 回放")
    result, frames = data.get("result"), data.get("frames")
    if (not isinstance(result, dict) or type(result.get("tick")) is not int or result["tick"] <= 0
            or not isinstance(frames, list) or not frames
            or any(not isinstance(frame, dict) or type(frame.get("tick")) is not int for frame in frames)
            or frames[0]["tick"] != 0 or frames[-1]["tick"] != result["tick"]
            or result.get("crowns") is None or frames[-1].get("crowns") != result["crowns"]
            or any(a["tick"] >= b["tick"] for a, b in zip(frames, frames[1:]))):
        raise ValueError("回放帧序或终局无效")
    return data


def read_public_replay(source):
    """Validate a standalone spectator replay copied without its match receipt."""
    data = _decode_timeline(source.read_bytes())
    result = data["result"]
    winner = result.get("winner")
    if (not isinstance(data.get("match_id"), str) or not re.fullmatch(r"[0-9a-f]{64}", data["match_id"])
            or data.get("board") != dict(cols=COLS, rows=ROWS, units_per_cell=1000)
            or not isinstance(data.get("events"), list) or "winner" not in result
            or (winner is not None and (type(winner) is not int or winner not in (0, 1)))
            or result.get("finish") != "terminal"):
        raise ValueError("回放对局标识、棋盘、事件或终局无效")
    for frame in data["frames"]:
        crowns = frame.get("crowns")
        if (not isinstance(crowns, list) or len(crowns) != 2
                or any(type(n) is not int or not 0 <= n <= 3 for n in crowns)
                or type(frame.get("elapsed_ms")) is not int or frame["elapsed_ms"] < 0
                or not isinstance(frame.get("towers"), list) or not isinstance(frame.get("entities"), list)):
            raise ValueError("回放帧缺少有效的时间、皇冠、塔或单位列表")
    for event in data["events"]:
        if (not isinstance(event, dict) or type(event.get("tick")) is not int
                or not 0 <= event["tick"] <= result["tick"] or event.get("owner") not in (0, 1)
                or event.get("kind") not in (*PLAY_EVENTS.values(), "ability") or "card_id" not in event):
            raise ValueError("回放事件缺少有效的时间、席位、类型或卡牌")
    return data


def replay_bytes(source, receipt):
    raw = source.read_bytes()
    info = receipt["replay"]
    if info["schema"] != SCHEMA or info["sha256"] != hashlib.sha256(raw).hexdigest():
        raise ValueError(f"replay checksum mismatch: {source}")
    data = _decode_timeline(raw)
    result = pick(receipt["result"], ("winner", "tick", "crowns", "finish"))
    if data.get("match_id") != receipt["match_id"] or data["result"] != result:
        raise ValueError(f"replay identity or terminal result mismatch: {source}")
    return raw


def finalize_replay(attempt, match, receipt):
    if "replay" in receipt:
        records.atomic(match / FILE, replay_bytes(attempt / FILE, receipt))


def publish_replay(runtime, output, receipt):
    """Copy a verified replay to the public tree and return its relative URL."""
    if (receipt["status"] != "completed" or "replay" not in receipt
            or receipt["spec"].get("replay_public") is not True):
        return None
    match_id = receipt["match_id"]
    source = runtime / "matches" / match_id / FILE
    relative = f"replays/{match_id}.json.gz"
    records.atomic(output / relative, replay_bytes(source, receipt), public=True)
    return relative
