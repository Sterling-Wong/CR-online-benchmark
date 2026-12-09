"""Resolve S2 choices into the exact CRForge inputs sealed in a match receipt."""
import json

from .records import ROOT, digest

S0 = "s0-preview"
S2 = "s2-deckbuild"


def submitted_deck(data):
    rules = json.loads((ROOT / "seasons" / S2 / "rules.json").read_bytes())
    doc = json.loads(data)
    if not isinstance(doc, dict) or set(doc) != {"schema", "cards", "tower"} or doc["schema"] != "cr.deck.v1":
        raise ValueError("deck.json requires cr.deck.v1, cards and tower")
    keys = doc["cards"]
    if not isinstance(keys, list) or len(keys) != rules["card_count"]:
        raise ValueError("deck.json requires eight ordered cards")
    if not all(isinstance(k, str) and k in rules["cards"] for k in keys):
        raise ValueError("deck.json contains an unknown S2 card variant")
    rows = [rules["cards"][k] for k in keys]
    if len({row["d"] for row in rows}) != len(rows):
        raise ValueError("deck.json repeats a base card")
    if type(doc["tower"]) is not int or doc["tower"] != rules["tower"]["d"]:
        raise ValueError("deck.json requires the S2 tower troop")
    for level, field in ((1, "max_evolutions"), (2, "max_heroes")):
        if sum(row.get("el") == level for row in rows) > rules[field]:
            raise ValueError(f"deck.json exceeds {field}")
    return {"sp": rows, "sc": [rules["tower"]], "card_keys": keys}


def match_decks(inputs, preset_ids, season):
    if season not in (S0, S2):
        raise ValueError("unknown season")
    pool = json.loads((ROOT / "seasons" / S0 / "decks.json").read_bytes())
    ids, decks = [], []
    if len(inputs) != 2 or len(preset_ids) != 2:
        raise ValueError("expected two seats and two deck choices")
    for (files, _), preset in zip(inputs, preset_ids, strict=True):
        if season == S2 and "deck.json" in files:
            deck = submitted_deck(files["deck.json"])
            preset = "custom-" + digest(deck)
        else:
            if preset not in pool["decks"]:
                raise ValueError(f"unknown preset deck: {preset}")
            deck = pool["decks"][preset]
        ids.append(preset)
        decks.append(deck)
    result = {"season": season, "deck_ids": ids, "decks": decks, "settings": pool["settings"]}
    if season == S2:
        result["deck_versions"] = [digest(d) for d in decks]
    return result
