"""Resolve submitted lineups into exact CRForge inputs sealed in each match."""
from collections import Counter
from functools import lru_cache
import json

from engine.season import load_season

from .records import ROOT, digest

S1 = "s1-preview"
S2 = "s2-deckbuild"
SUBMISSION_SEASONS = {"s1": S1, "s2": S2}
OPEN_SEASONS = frozenset({S1})
LINEUP_FILES = {"deck.json", "decks.json"}
LINEUP_SIZE = 5


def require_open_season(season):
    """Guard ranked entry points while keeping local practice and archived packages readable."""
    if season not in OPEN_SEASONS:
        raise ValueError("S2 暂未开放，当前仅接受 S1 投稿（submissions/s1/）。" if season == S2
                         else f"season is not open: {season}")


@lru_cache(maxsize=1)
def load_rules():
    return json.loads((ROOT / "seasons" / S2 / "rules.json").read_bytes())


def _deck(doc, rules):
    if not isinstance(doc, dict) or set(doc) != {"schema", "cards", "tower"} or doc["schema"] != "cr.deck.v1":
        raise ValueError("deck requires cr.deck.v1, cards and tower")
    keys = doc["cards"]
    if not isinstance(keys, list) or len(keys) != rules["card_count"]:
        raise ValueError("deck requires eight cards")
    cards = rules["cards"]
    if not all(isinstance(key, str) and key in cards for key in keys):
        raise ValueError("deck contains an unknown S2 card variant")
    keys = sorted(keys, key=lambda key: cards[key]["d"])
    rows = [cards[key].copy() for key in keys]
    if len({row["d"] for row in rows}) != len(rows):
        raise ValueError("deck repeats a base card")
    tower = doc["tower"]
    if type(tower) is not int or str(tower) not in rules["towers"]:
        raise ValueError("deck contains an unknown S2 tower troop")
    evolutions = sum(row.get("el") == 1 for row in rows)
    abilities = sum(row.get("el") == 2 or row["d"] in rules["champions"] for row in rows)
    if (evolutions > rules["max_evolutions"] or abilities > rules["max_heroes_or_champions"]
            or evolutions + abilities > rules["max_special_slots"]):
        raise ValueError("deck exceeds ranked evolution, hero/champion and wild slots")
    return {"sp": rows, "sc": [rules["towers"][str(tower)].copy()], "card_keys": keys}


def submitted_deck(data):
    return _deck(json.loads(data), load_rules())


def submitted_lineup(files):
    """Validate the posted file and return the actual one or five decks and its label."""
    found = LINEUP_FILES.intersection(files)
    if found == {"deck.json"}:
        return {"mode": "one-trick", "signature_card": None, "label": "[单套绝活]",
                "decks": [submitted_deck(files["deck.json"])]}
    if found != {"decks.json"}:
        raise ValueError("S2 requires exactly one of deck.json and decks.json")

    doc = json.loads(files["decks.json"])
    if (not isinstance(doc, dict) or set(doc) - {"schema", "decks", "signature_card"}
            or doc.get("schema") != "cr.lineup.v1"):
        raise ValueError("decks.json requires cr.lineup.v1, decks and optional signature_card")
    entries = doc.get("decks")
    if not isinstance(entries, list) or len(entries) != LINEUP_SIZE:
        raise ValueError("decks.json requires exactly five decks")
    rules = load_rules()
    decks = [_deck(entry, rules) for entry in entries]
    usage = Counter(row["d"] for deck in decks for row in deck["sp"])
    signature = doc.get("signature_card")
    if "signature_card" in doc:
        if not isinstance(signature, str) or signature not in rules["cards"] or "el" in rules["cards"][signature]:
            raise ValueError("signature_card must be a base card key")
        card_id = rules["cards"][signature]["d"]
        if usage.pop(card_id, 0) < 2:
            raise ValueError("signature_card must appear in at least two decks")
    if any(count > 1 for count in usage.values()):
        raise ValueError("lineup repeats a base card other than signature_card")
    label = f"[{rules['signature_names'].get(signature, signature)}专精]" if signature else "[全能 40 卡]"
    return {"mode": "5-deck", "signature_card": signature, "label": label, "decks": decks}


def lineup_slots(lineup):
    decks = lineup["decks"]
    return decks * LINEUP_SIZE if len(decks) == 1 else decks


def match_decks(inputs, preset_ids, season, *, preset_only=False):
    if season not in (S1, S2):
        raise ValueError("unknown season")
    pool = load_season()
    ids, decks = [], []
    if len(inputs) != 2 or len(preset_ids) != 2:
        raise ValueError("expected two seats and two deck choices")
    for (files, _), choice in zip(inputs, preset_ids, strict=True):
        custom = LINEUP_FILES.intersection(files)
        # Old single-match callers used a preset name as the placeholder for a custom deck.
        if season == S2 and (type(choice) is int or (custom and not preset_only)):
            slot = choice if type(choice) is int else 0
            if not 0 <= slot < LINEUP_SIZE:
                raise ValueError("S2 lineup slot must be in 0..4")
            deck = lineup_slots(submitted_lineup(files))[slot]
            deck_id = "custom-" + digest(deck)
        else:
            if not isinstance(choice, str) or choice not in pool["decks"]:
                raise ValueError(f"unknown preset deck: {choice}")
            deck = pool["decks"][choice]
            deck_id = choice
        ids.append(deck_id)
        decks.append(deck)
    result = {"season": season, "deck_ids": ids, "decks": decks, "settings": pool["settings"]}
    if season == S2:
        result["deck_versions"] = [digest(deck) for deck in decks]
    return result
