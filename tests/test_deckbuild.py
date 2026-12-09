import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from referee import packages
from referee.deckbuild import S0, S2, match_decks, submitted_deck
from referee.evaluate import evaluate
from referee.records import ROOT, digest


class DeckTests(unittest.TestCase):
    def setUp(self):
        self.files = packages.directory(ROOT / "workspace/templates/onnx")
        self.example = (ROOT / "seasons" / S2 / "example-deck.json").read_bytes()
        self.deck = json.loads(self.example)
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

    def test_deck_identity_uses_played_variant_and_order(self):
        deck = submitted_deck(self.example)
        self.assertEqual(deck, submitted_deck(json.dumps(self.deck)))
        fixed = match_decks(self.inputs, ["p01", "p02"], S0)
        self.assertEqual(fixed["deck_ids"], ["p01", "p02"])
        spec = match_decks(self.inputs, ["p01", "p02"], S2)
        self.assertEqual(spec["deck_versions"], [digest(d) for d in spec["decks"]])
        self.assertEqual(spec["deck_ids"], ["custom-" + digest(deck), "p02"])
        self.assertEqual(spec["decks"][1], fixed["decks"][1])
        reverse = submitted_deck(json.dumps({**self.deck, "cards": self.deck["cards"][::-1]}))
        self.assertNotEqual(digest(deck), digest(reverse))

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
