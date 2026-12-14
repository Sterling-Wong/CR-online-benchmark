"""Starter submission packages match the local checker and preserve existing work."""
import json
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from workspace import check, scaffold


class ScaffoldTests(unittest.TestCase):
    def setUp(self):
        root = self.enterContext(TemporaryDirectory())
        self.root = Path(root)
        source = scaffold.ROOT
        for directory in ("workspace/cpp", "workspace/templates", "submissions/_example", "seasons/s2-deckbuild"):
            shutil.copytree(source / directory, self.root / directory)
        for season in ("s1", "s2"):
            (self.root / "submissions" / season).mkdir()
        self.enterContext(patch.object(scaffold, "ROOT", self.root))
        self.enterContext(patch.object(check, "ROOT", self.root))

    def test_four_starters_pass_submission_preflight(self):
        for season in ("s1", "s2"):
            for track in ("code", "model"):
                with self.subTest(season=season, track=track):
                    bot = scaffold.scaffold(season, track, "Alice__first-" + track)
                    files, profile = check.submission_files(bot, "Alice")
                    self.assertEqual(profile["track"], track)
                    self.assertEqual(profile["name"], "first-" + track)
                    self.assertEqual(profile["written_by"], "human")
                    self.assertIsNone(profile["model"])
                    self.assertIsNone(profile["tool"])
                    self.assertNotIn("Codex", files["meta.json"].decode())
                    self.assertEqual("deck.json" in files, season == "s2")
                    if track == "code":
                        self.assertEqual(files["bot.cpp"], (self.root / "workspace/cpp/template.cpp").read_bytes())
                    else:
                        self.assertEqual(files["policy.onnx"], (self.root / "workspace/templates/onnx/policy.onnx").read_bytes())

    def test_authorship_options_populate_meta_and_validate_model(self):
        bot = scaffold.scaffold("s1", "code", "Alice__ai-bot", model="DemoModel (high)", tool="DemoCLI")
        _, profile = check.submission_files(bot, "Alice")
        self.assertEqual(profile["written_by"], "ai")
        self.assertEqual(profile["model"], "DemoModel (high)")
        self.assertEqual(profile["tool"], "DemoCLI")
        with self.assertRaisesRegex(ValueError, "model"):
            scaffold.scaffold("s1", "code", "Alice__missing-model", written_by="ai")

    def test_invalid_package_and_existing_directories(self):
        parent = self.root / "submissions/s2"
        with self.assertRaises(ValueError):
            scaffold.scaffold("s2", "model", "../escape")
        target = parent / "Alice__bot"
        target.mkdir()
        with self.assertRaises(FileExistsError):
            scaffold.scaffold("s2", "model", target.name)
        self.assertEqual(list(target.iterdir()), [])
        marker = target / "bot.py"
        marker.write_text("existing submission")
        with self.assertRaises(FileExistsError):
            scaffold.scaffold("s2", "model", target.name)
        self.assertEqual(marker.read_text(), "existing submission")
        (self.root / "submissions/_example/s2/one-trick/deck.json").write_text(json.dumps({"cards": []}))
        with self.assertRaises(ValueError):
            scaffold.scaffold("s2", "code", "Alice__invalid")
        self.assertEqual(list(parent.iterdir()), [target])
