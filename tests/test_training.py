import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from engine.runtime import distribution_path
from engine.season import load_season
from referee.battle import run
from referee.records import ROOT, canonical
from referee.runner import Seat
from workspace.training import PublicEnv, VectorPublicEnv


@unittest.skipUnless((distribution_path() / "build.json").exists(), "needs the pinned CRForge runtime")
class TrainingParity(unittest.TestCase):
    def test_fast_vector_matches_the_wire_and_resets_lanes_independently(self):
        openings = [("p01", "p02", 10001), ("p02", "p01", 10002)]
        wait = {"kind": "wait"}
        with VectorPublicEnv(2, fast=True) as batch, PublicEnv() as single:
            views = batch.reset(openings)
            self.assertEqual(views[0], single.reset(*openings[0]))
            results = batch.step([(wait, wait)] * 2)
            self.assertEqual(results[0], single.step(wait, wait))
            self.assertEqual(batch.reset_at(1, *openings[0]), views[0])
            self.assertEqual(batch.step([(wait, wait)] * 2)[0], single.step(wait, wait))

    def test_two_public_streams_and_terminal_match_the_referee(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "workspace/sdk"), *sys.path]):
            from tests.fixtures.legacy_rule.bot import decide

        referee_hash = hashlib.sha256()
        training_hash = hashlib.sha256()
        exchange = Seat.exchange
        capped = unused = steps = 0

        def record(seat, request, *args, **kwargs):
            nonlocal capped, unused, steps
            if request["type"] == "observe":
                obs = json.loads(kwargs["encoded"])["observation"]
                referee_hash.update(canonical(obs))
                if seat.seat == 1:
                    steps += 1
                    capped += obs["players"][1]["elixir_exact"] >= 10
                    # The legacy fixture only plays cards or waits.
                    unused += bool(obs["action_mask"]["ability_sources"])
            return exchange(seat, request, *args, **kwargs)

        config = load_season()
        spec = {"decks": [config["decks"][k] for k in ("p01", "p02")],
                "competition": {"challenger_seat": 1, "practice_diagnostics": True},
                "settings": config["settings"], "seed": 1, "bots": [{"entrypoint":"bot.py"}] * 2}
        template = ROOT / "tests/fixtures/legacy_rule"
        job = {"spec":spec, "image":None, "containers":["a", "b"], "packages":[str(template)] * 2}
        with TemporaryDirectory() as temp, patch.object(Seat, "exchange", record):
            receipt = run(job, Path(temp))
        self.assertEqual(receipt["status"], "completed")
        self.assertNotIn("practice", receipt["metrics"][0])
        self.assertEqual(receipt["metrics"][1]["practice"],
                         dict(decisions=steps, at_elixir_cap=capped, unused_ability_steps=unused))
        with PublicEnv() as env:
            first = env.reset()
            self.assertEqual(first, env.reset())
            views, result = first, None
            while views:
                for obs in views:
                    training_hash.update(canonical(obs))
                views, result = env.step(*(decide(view) for view in views))
            with self.assertRaises(RuntimeError):
                env.step({"kind":"wait"}, {"kind":"wait"})
        self.assertEqual(training_hash.digest(), referee_hash.digest())
        self.assertEqual(result, receipt["result"])
