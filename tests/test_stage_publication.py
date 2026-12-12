"""A complete fork-version ledger enters the three boards through sealed shards."""
import gzip
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from engine.season import load_decks
from referee import history, portal, records, replay, schedule
from referee.deckbuild import S1, S2, match_decks, submitted_lineup


class StagePublicationTests(unittest.TestCase):
    def setUp(self):
        self.temp = self.enterContext(TemporaryDirectory())
        self.root = Path(self.temp)
        self.runtime = self.root / "evaluate"
        self.published = self.root / "restore"

    def build(self, season, pr, slug, *, five_decks=False):
        head = f"{pr:040x}"
        bot = {"pr": pr, "author": "alice", "slug": slug, "commit": head, "method": "search",
               "name": "Demo <bot>", "track": "code", "sha256": f"{pr:064x}",
               "written_by": "human+ai", "model": "Test model", "tool": "Test tool",
               "description": "Plays a test move", "based_on": None}
        version = {**bot, "season": season, "status": "completed", "updated_at": pr,
                   "notes": "<script>allowed as text</script>"}
        weak = {"official": "weak", "name": "Weak", "track": "code", "sha256": "f" * 64}
        generate = schedule.s1_schedule if season == S1 else schedule.s2_schedule
        submitted = {}
        full_options = {}
        if season == S2:
            filename = "decks.json" if five_decks else "deck.json"
            file = records.ROOT / "seasons" / S2 / ("example-" + filename)
            submitted[filename] = file.read_bytes()
            version["lineup"] = submitted_lineup(submitted)
            full_options["neighbors"] = ["weak"]
        pr_rows = generate(list(load_decks()), ["weak"], head, salt="fixture")
        full = generate(list(load_decks()), ["weak"], head, salt="fixture", stage="full", **full_options)
        for index, game in enumerate(pr_rows + full):
            game["opponent_version"] = {"official": "weak"}
            seat = game["challenger_seat"]
            peer_decks = submitted if game["category"] == "duel" else {}
            players = [(submitted, bot), (peer_decks, weak)]
            if seat:
                players.reverse()
            decks = match_decks(players, game["deck_ids"], season, preset_only=True)
            spec = {**decks, "competition": game, "seed": game["seed"], "replay_public": index == 1,
                    "bots": [item[1] for item in players], "runtime": "docker"}
            if index % 4 == 3:
                outcome = {"status": "bot_fault", "fault": {"code": "timeout_limit", "seat": seat}}
            else:
                result = {"winner": seat, "tick": 90, "crowns": [0, 1] if seat else [1, 0],
                          "finish": "terminal"}
                outcome = {"status": "completed", "result": result}
            if spec["replay_public"]:
                mid = records.digest(spec)
                payload = {"schema": replay.SCHEMA, "match_id": mid, "result": result,
                           "frames": [{"tick": 0}, {"tick": 90, "crowns": result["crowns"]}],
                           "events": [{"tick": 20, "kind": "reveal", "owner": 1, "card_id": 26000000}]}
                public = gzip.compress(records.canonical(payload), mtime=0)
                records.atomic(self.runtime / "matches" / mid / history.REPLAY, public)
                outcome["replay"] = {"schema": replay.SCHEMA, "sha256": hashlib.sha256(public).hexdigest()}
            receipt = records.seal(spec, outcome)
            records.write(self.runtime / "matches" / receipt["match_id"] / history.RECEIPT, receipt)
        return version, pr_rows, full

    def transfer(self, version, games, stage, *, stop=None):
        pr, head, author = (version[key] for key in ("pr", "commit", "author"))
        count = 2 if stage == "preview" else 6
        plan = {"version": version, "games": games}
        for i in range(count if stop is None else stop):
            filename = f"pr-{pr}-{head}-{stage}-{i}-of-{count}.zip"
            bundle = self.root / filename
            args = {"stage": stage, "plan": plan, "shard": (i, count)}
            expected = history.pack_stage(self.runtime, bundle, pr, head, author, **args)
            restored = history.restore_stage(self.published, bundle, pr, head, author, **args)
            self.assertEqual(restored, expected)

    def test_preview_qualification_and_merged_reuse(self):
        first, preview, full = self.build(S1, 1, "alice__demo")
        self.transfer(first, preview, "preview", stop=1)
        self.assertIsNone(history.stage_manifest(self.published, 1, first["commit"], "preview"))
        self.transfer(first, preview, "preview")
        qualification = history.stage_manifest(self.published, 1, first["commit"], "preview")
        self.assertEqual(qualification["games"], [
            {**row, "match_id": result["match_id"]} for row, result in zip(preview, qualification["games"], strict=True)
        ])
        self.assertEqual(portal.leaderboard(self.published), {"overall": [], "s1": [], "s2": []})
        self.transfer(first, qualification["games"] + full, "merged", stop=5)
        self.assertIsNone(history.stage_manifest(self.published, 1, first["commit"], "merged"))
        self.assertFalse(portal.leaderboard(self.published)["s1"])
        self.transfer(first, qualification["games"] + full, "merged")
        boards = portal.leaderboard(self.published)
        entry, = boards["s1"]
        self.assertEqual((entry["wins"], entry["losses"], entry["draws"]), (450, 150, 0))
        self.assertIsNone(entry["rating"])
        self.assertIsNone(entry["rank"])
        self.assertIn("strong", entry["calibration_reason"])
        self.assertIsNone(boards["overall"][0]["rank"])

        for pr, slug in [(2, "alice__superseded"), (3, "alice__demo")]:
            version, preview, full = self.build(S2, pr, slug, five_decks=(pr == 3))
            self.transfer(version, preview, "preview")
            qualification = history.stage_manifest(self.published, pr, version["commit"], "preview")
            self.transfer(version, qualification["games"] + full, "merged")
            if pr == 2:
                historical, = portal.leaderboard(self.published)["s2"]
                one_trick, = historical["lineup"]
                self.assertEqual(sum(one_trick["games"]), 300)
                self.assertEqual(historical["lineup_label"], "[单套绝活]")

        out = self.root / "site"
        repo_board = self.root / "LEADERBOARD.md"
        records.publish_site(self.published, out, leaderboard_path=repo_board)
        boards = json.loads((out / "leaderboard.json").read_bytes())
        final, = boards["overall"]
        self.assertEqual(final["rank"], 1)
        self.assertEqual(final["rating"], (final["s1"]["overall_rating"] + final["s2"]["rating"]) / 2)
        self.assertIn("weak", final["calibration_reason"])
        self.assertLess(final["low"], final["rating"])
        self.assertGreater(final["high"], final["rating"])
        lineup = final["s2"]["lineup"]
        self.assertEqual(len(lineup), 5)
        self.assertTrue(all(sum(deck["games"]) == 60 for deck in lineup))
        self.assertEqual(final["s2"]["lineup_label"], "[全能 40 卡]")
        self.assertEqual(len(final["s2"]["series"]), 18)
        self.assertTrue(all(sum(series["games"]) == 10 for series in final["s2"]["series"]))
        self.assertEqual(len(final["s2"]["archetypes"]), 24)
        self.assertEqual(final["s2"]["version"]["notes"], "<script>allowed as text</script>")
        html = (out / S2 / "index.html").read_text()
        self.assertNotIn("<script>allowed as text", html)
        self.assertIn(r"\u003cscript>allowed as text", html)
        self.assertEqual((out / "LEADERBOARD.md").read_text(), repo_board.read_text())
        self.assertIn("Demo &lt;bot&gt;", repo_board.read_text())
        self.assertEqual(len(list((out / S2 / "receipts").glob("*.json"))), 600)
        self.assertEqual(len(list((out / S2 / "replays").glob("*.json.gz"))), 2)

    def test_shard_conflict_and_missing_binding(self):
        version, games, _ = self.build(S1, 1, "alice__demo")
        self.transfer(version, games, "preview", stop=1)
        filename = f"pr-1-{version['commit']}-preview-1-of-2.zip"
        bundle = self.root / filename
        plan = {"version": {**version, "updated_at": 100}, "games": games}
        history.pack_stage(self.runtime, bundle, 1, version["commit"], "alice", stage="preview", plan=plan, shard=(1, 2))
        with self.assertRaisesRegex(ValueError, "mixed stage plans"):
            history.restore_stage(self.published, bundle)
        games[1] = {**games[1], "match_id": "0" * 64}
        with self.assertRaisesRegex(ValueError, "missing 1 finalized shard receipts"):
            history.pack_stage(self.runtime, bundle, 1, version["commit"], "alice", stage="preview",
                               plan={"version": version, "games": games}, shard=(1, 2))
