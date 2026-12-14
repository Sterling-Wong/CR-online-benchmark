import json
import unittest
from itertools import combinations, product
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
        self.example = (ROOT / "submissions/_example/s2/one-trick/deck.json").read_bytes()
        self.deck = json.loads(self.example)
        self.five = json.loads((ROOT / "submissions/_example/s2/five-deck/decks.json").read_bytes())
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

    def test_official_s2_lineups(self):
        princess, cannoneer, duchess, chef = 159000000, 159000001, 159000002, 159000004
        towers = {
            "weak": [cannoneer, duchess, princess, chef, princess],
            "mid": [chef, cannoneer, princess, duchess, princess],
            "strong": [chef, princess, duchess, princess, chef],
            "ppo": [duchess, cannoneer, princess, princess, chef],
        }
        champions = set(load_rules()["champions"])
        base_cards = {}
        for bot, expected_towers in towers.items():
            path = ROOT / "seasons" / S2 / "lineups" / bot / "decks.json"
            lineup = submitted_lineup({"decks.json": path.read_bytes()})
            decks = lineup["decks"]
            with self.subTest(bot=bot):
                self.assertEqual(lineup["label"], "[全能 40 卡]")
                self.assertEqual([d["sc"][0]["d"] for d in decks], expected_towers)
                base_cards[bot] = [{row["d"] for row in d["sp"]} for d in decks]
                self.assertEqual(len(set.union(*base_cards[bot])), 40)
            for slot, deck in enumerate(decks, 1):
                with self.subTest(bot=bot, slot=slot):
                    rows = deck["sp"]
                    self.assertEqual(sum(r.get("el") == 1 for r in rows), 2)
                    self.assertEqual(sum(r.get("el") == 2 or r["d"] in champions for r in rows), 1)

        for left, right in combinations(base_cards, 2):
            for (i, a), (j, b) in product(enumerate(base_cards[left], 1), enumerate(base_cards[right], 1)):
                with self.subTest(left=(left, i), right=(right, j)):
                    self.assertLessEqual(len(a & b), 4)

    def test_ppo_lineup_new_cards_and_vocabulary(self):
        path = ROOT / "seasons" / S2 / "lineups/ppo/decks.json"
        decks = submitted_lineup({"decks.json": path.read_bytes()})["decks"]
        self.assertIn("executioner-ev1", decks[3]["card_keys"])
        self.assertLessEqual({"skeleton-king", "goblin-machine", "witch-ev1"}, set(decks[4]["card_keys"]))
        assets = ROOT / "bots/moonlight_ppo_basic_128/assets"
        ids = {row["d"] for deck in decks for row in deck["sp"]}
        self.assertLessEqual(ids, set(json.loads((assets / "vocab.json").read_bytes())))
        self.assertLessEqual(ids, set(map(int, json.loads((assets / "card_costs.json").read_bytes()))))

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
