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
from workspace.training import PublicEnv


@unittest.skipUnless((distribution_path() / "build.json").exists(), "needs the pinned CRForge runtime")
class TrainingParity(unittest.TestCase):
    def test_two_public_streams_and_terminal_match_the_referee(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "workspace/sdk"), *sys.path]):
            from bots.weak.bot import decide as weak
            from bots.mid.bot import decide as mid

        referee_hash = hashlib.sha256()
        training_hash = hashlib.sha256()
        exchange = Seat.exchange

        def record(seat, request, *args, **kwargs):
            if request["type"] == "observe":
                obs = json.loads(kwargs["encoded"])["observation"]
                referee_hash.update(canonical(obs))
            return exchange(seat, request, *args, **kwargs)

        config = load_season()
        spec = {"decks": [config["decks"][k] for k in ("p01", "p02")],
                "settings": config["settings"], "seed": 1, "bots": [{"entrypoint":"bot.py"}] * 2}
        job = {"spec":spec, "image":None, "containers":["a", "b"],
               "packages":[str(ROOT / "bots" / name) for name in ("weak", "mid")]}
        with TemporaryDirectory() as temp, patch.object(Seat, "exchange", record):
            receipt = run(job, Path(temp))
        self.assertEqual(receipt["status"], "completed")
        with PublicEnv() as env:
            first = env.reset()
            self.assertEqual(first, env.reset())
            views, result = first, None
            while views:
                for obs in views:
                    training_hash.update(canonical(obs))
                views, result = env.step(weak(views[0]), mid(views[1]))
            with self.assertRaises(RuntimeError):
                env.step({"kind":"wait"}, {"kind":"wait"})
        self.assertEqual(training_hash.digest(), referee_hash.digest())
        self.assertEqual(result, receipt["result"])
