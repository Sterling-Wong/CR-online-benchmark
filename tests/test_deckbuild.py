import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from referee import packages
from referee.deckbuild import S1, S2, lineup_slots, load_rules, match_decks, submitted_deck, submitted_lineup
from referee.evaluate import evaluate
from referee.records import ROOT, digest


class DeckTests(unittest.TestCase):
    def setUp(self):
        self.files = packages.directory(ROOT / "workspace/templates/onnx")
        self.example = (ROOT / "seasons" / S2 / "example-deck.json").read_bytes()
        self.deck = json.loads(self.example)
        self.five = json.loads((ROOT / "seasons" / S2 / "example-decks.json").read_bytes())
        self.inputs = [({**self.files, "deck.json": self.example}, {}), (self.files, {})]

    def test_preflight_rejects_illegal_decks(self):
        choices = self.deck["cards"]
        for change in ({"cards": choices[:-1]}, {"cards": choices[:-1] + ["unknown"]},
                       {"cards": choices[:-1] + [choices[0]]},
                       {"cards": choices[:-1] + ["cannon"]},
                       {"cards": choices[:-1] + ["zap-ev1"]},
                       {"cards": choices[:-1] + ["mini-pekka-hero"]},
                       {"tower": True}, {"level": 1}, {"schema": "invalid"}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                packages.inspect({**self.files, "deck.json": json.dumps({**self.deck, **change}).encode()})

    def test_deck_identity_uses_canonical_order(self):
        deck = submitted_deck(self.example)
        self.assertEqual(deck, submitted_deck(json.dumps(self.deck)))
        fixed = match_decks(self.inputs, ["p01", "p02"], S1)
        self.assertEqual(fixed["deck_ids"], ["p01", "p02"])
        spec = match_decks(self.inputs, ["p01", "p02"], S2)
        self.assertEqual(spec["deck_versions"], [digest(d) for d in spec["decks"]])
        self.assertEqual(spec["deck_ids"], ["custom-" + digest(deck), "p02"])
        self.assertEqual(spec["decks"][1], fixed["decks"][1])
        reverse = submitted_deck(json.dumps({**self.deck, "cards": self.deck["cards"][::-1]}))
        self.assertEqual(deck, reverse)
        for tower in (159000000, 159000001, 159000002, 159000004):
            parsed = submitted_deck(json.dumps({**self.deck, "tower": tower}))
            self.assertEqual(parsed["sc"][0]["d"], tower)

    def test_lineup_validates_roles_and_cross_deck_repeats(self):
        def parse(doc):
            return submitted_lineup({"decks.json": json.dumps(doc)})
        lineup = parse(self.five)
        self.assertEqual(lineup["label"], "[全能 40 卡]")
        self.assertEqual(len(lineup_slots(lineup)), 5)
        self.assertEqual(len({row["d"] for d in lineup["decks"] for row in d["sp"]}), 40)

        decks = self.five["decks"]
        repeat = [{**d, "cards": ["hog-rider", *d["cards"][1:]]} for d in decks]
        signature = {**self.five, "decks": repeat, "signature_card": "hog-rider"}
        self.assertEqual(parse(signature)["label"], "[野猪骑士专精]")
        with self.assertRaisesRegex(ValueError, "other than signature_card"):
            parse({**self.five, "decks": repeat})
        with self.assertRaisesRegex(ValueError, "base card key"):
            parse({**signature, "signature_card": "cannon-ev1"})
        with self.assertRaisesRegex(ValueError, "exactly five"):
            parse({**self.five, "decks": decks[:-1]})

        lone = submitted_lineup({"deck.json": self.example})
        self.assertEqual(lone["label"], "[单套绝活]")
        self.assertEqual(lineup_slots(lone), [lone["decks"][0]] * 5)
        with self.assertRaisesRegex(ValueError, "exactly one"):
            submitted_lineup({"deck.json": self.example, "decks.json": json.dumps(self.five)})

    def test_ranked_slots_and_scheduled_selection(self):
        filler = ["hog-rider", "bandit", "ice-spirit", "the-log", "arrows", "tornado"]
        def cards(*special):
            return submitted_deck(json.dumps({**self.deck, "cards": [*special, *filler][:8]}))
        self.assertEqual(sum(row.get("el") == 2 for row in cards("knight-hero", "musketeer-hero")["sp"]), 2)
        self.assertTrue(cards("archer-queen", "golden-knight", "cannon-ev1"))
        for special in [("cannon-ev1", "skeletons-ev1", "bats-ev1"),
                        ("archer-queen", "golden-knight", "mighty-miner"),
                        ("archer-queen", "golden-knight", "cannon-ev1", "skeletons-ev1")]:
            with self.assertRaisesRegex(ValueError, "slots"):
                cards(*special)
        files = {"decks.json": json.dumps(self.five)}
        lineup = submitted_lineup(files)
        result = match_decks([(files, {}), (files, {})], [4, "p02"], S2, preset_only=True)
        self.assertEqual(result["decks"][0], lineup["decks"][4])
        self.assertEqual(result["deck_ids"][1], "p02")
        self.assertEqual(set(load_rules()["towers"]), {"159000000", "159000001", "159000002", "159000004"})

    def test_retry_uses_same_s2_receipt_and_exact_opening(self):
        with TemporaryDirectory() as tmp, patch("engine.runtime.runtime_identity", return_value={}), \
                patch("referee.evaluate.run_worker", return_value={
                    "status":"completed", "result":{"winner":0, "tick":100}}) as worker:
            args = (self.inputs, ["p01", "p02"], 1)
            options = dict(local=True, season=S2, runtime=Path(tmp))
            receipt = evaluate(*args, **options)
            self.assertEqual(receipt, evaluate(*args, **options))
            worker.assert_called_once()
            self.assertEqual(receipt["spec"]["decks"][0], submitted_deck(self.example))
            self.assertEqual(receipt["spec"]["season"], S2)
