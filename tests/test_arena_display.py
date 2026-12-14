"""Public calibration labels and spectator-only v1 fields used by the arena."""
import gzip
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from referee import portal, records, replay
from tests.test_replay import views


class ArenaDisplayTests(unittest.TestCase):
    def test_season_calibration_is_separate_from_competitive_rank(self):
        board = {"overall": [], "s1": [], "s2": []}
        public = json.loads(portal.html_data("s1-preview", [], [], [], board))
        self.assertEqual(public["leaderboard"], board)
        for board_id, season in (("s1", "s1-preview"), ("s2", "s2-deckbuild")):
            anchors = json.loads((records.ROOT / "seasons" / season / "anchors.json").read_bytes())["anchors"]
            rows = [row for row in public["benchmarks"][board_id] if not row["candidate"]]
            self.assertEqual([row["rating"] for row in rows], [a["rating"] for a in anchors])
            for entry, row in zip(anchors, rows, strict=True):
                self.assertEqual((row["low"], row["high"]), tuple(entry.get("calibration_ci", (None, None))))
                self.assertIn(row["track"], {"code", "model"})
                self.assertNotIn("rank", row)
        self.assertIn("model", {row["track"] for row in public["benchmarks"]["s1"]})
        s1 = {row["id"]: row for row in public["benchmarks"]["s1"]}
        self.assertEqual(set(s1), {"weak", "mid", "strong", "expert", "master", "moonlight_ppo_basic_128"})
        self.assertTrue(all(not row["candidate"] and row["rating"] is not None for row in s1.values()))
        self.assertEqual(s1["strong"]["rating"], 0)

    def test_replay_retains_only_visible_shields_and_tower_troops(self):
        spec = {"bots": [{"name": "Pilot", "model": "example", "track": "model", "private": 42}]}
        collector = replay.Replay(records.digest(spec), spec["bots"])
        view = views(0)
        view[0]["towers"][0]["tower_troop_id"] = 159000004
        view[1]["entities"][0].update(name="BabyDragon", shield=125)
        view[0]["phase"] = "normal"
        view[0]["time"]["elixir_multiplier"] = 1
        collector.capture(view)
        timeline = {"ranked": {"StartingElixir": 6, "ElixirFullBarMS": [28000]}}
        with (tempfile.TemporaryDirectory() as tmp,
              patch("engine.runtime.tables_path", return_value=None),
              patch("engine.catalog.load_catalog", return_value=({}, {}, {72000464: "ranked"}, timeline))):
            collector.export(Path(tmp), {"winner": None, "tick": 0, "crowns": [0, 0], "finish": "terminal"}, [])
            data = json.loads(gzip.decompress((Path(tmp) / replay.FILE).read_bytes()))
        self.assertEqual(data["participants"], [{"name": "Pilot", "model": "example", "track": "model"}])
        self.assertEqual(data["flying_names"], ["BabyDragon"])
        self.assertEqual(data["initial_elixir"], 6)
        frame, = data["frames"]
        self.assertEqual((frame["phase"], frame["elixir_multiplier"]), ("normal", 1))
        self.assertEqual(frame["entities"][0]["shield"], 125)
        self.assertEqual(frame["towers"][0]["tower_troop_id"], 159000004)

    def test_new_local_site_has_a_finals_index_before_first_event(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            records.publish_site(root / "ledger", root / "site")
            page = (root / "site/finals/index.html").read_text()
        self.assertIn("首场决赛", page)

    def test_published_viewer_embeds_public_catalog_for_historical_replays(self):
        viewer = replay.viewer_document().decode()
        document = viewer.split('id="public-catalog">', 1)[1].split("</script>", 1)[0]
        catalog = json.loads(document)
        self.assertEqual(catalog["cards"]["28000000"]["radius"], 2500)
        self.assertIn("BabyDragon", catalog["flying"])
        self.assertNotIn("Knight", catalog["flying"])
