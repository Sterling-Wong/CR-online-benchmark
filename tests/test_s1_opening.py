"""Synthetic S1 opening. No evaluator, timer, Docker or network access."""
from datetime import date
from itertools import combinations
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from engine.season import load_season
from referee import anchors, history, packages, portal, rating, records, s1_event, s1_event_plan, s1_opening
from referee.deckbuild import S1
from referee.evaluate import _version
from tests import test_s1_event


class OpeningTests(test_s1_event.SyntheticReceipts, unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.runtime = self.root / "community"
        self.source = self.root / "event"
        self.output = self.root / "public"
        self.enterContext(patch.object(s1_opening, "OPENING", self.output / "opening"))
        roster, entries = s1_event_plan.fixtures()
        roster = [dict(row, seal_sha256="a" * 64, commit="b" * 40) for row in roster[:2]]
        self.versions = {}
        for row in roster:
            files, origin = entries[row["id"]]
            packages.materialize(files, self.root / "entrants" / origin["event_entrant"])
            self.versions[row["id"]] = _version((files, origin))
        config = {"anchors": [{"id": name, "rating": 0} for name in s1_event_plan.ANCHORS]}
        self.enterContext(patch.object(anchors, "load_anchors", return_value=config))
        self.enterContext(patch.object(anchors, "anchor_opponent", side_effect=lambda row: (files, {"official": row["id"]})))
        gates, official = s1_event_plan.official_anchors(config)
        self.versions.update({key: _version(entry) for key, entry in official.items()})
        self.pool = load_season()
        games = s1_event_plan.games_for("first", "official", [row["id"] for row in roster],
                                        list(official), list(self.pool["decks"]))
        env = {"runtime": "docker", "referee_sha256": "e" * 64}
        provenance = {"status": "audited", "games": 9000, "sha256": "f" * 64}
        self.calibration = [(a, b, 0.5) for a, b in combinations(official, 2)] * 600
        self.enterContext(patch.object(s1_event_plan, "calibration", return_value=(provenance, self.calibration)))
        self.enterContext(patch.object(s1_event_plan, "_calibrated_environment", return_value=env))
        plan = {"event": "first", "season": S1, "mode": "official", "schema": s1_event_plan.SCHEMA,
                "schedule": s1_event_plan.SCHEDULE, "roster": roster, "anchors": gates,
                "deck_pool_sha256": records.digest(self.pool), "reference": "official:strong",
                "anchor_config_sha256": records.digest(config), "referee_sha256": env["referee_sha256"],
                "environment": env, "calibration": provenance, "games": games}
        self.plan = {**plan, "plan_id": records.digest(plan)}
        records.write(self.root / "plan.json", self.plan)

    def pack(self):
        return s1_opening.pack(self.root / "plan.json", self.source, self.root / "entrants",
                               None, None, date(2026, 1, 1), self.output)

    def test_only_complete_official_events(self):
        for mode in ("smoke", "rehearsal"):
            with self.assertRaisesRegex(ValueError, "official"):
                s1_opening._check_plan({**self.plan, "mode": mode})
        with self.assertRaisesRegex(ValueError, "schedule"):
            s1_opening._check_plan({**self.plan, "games": self.plan["games"][:-1]})
        with self.assertRaisesRegex(ValueError, "missing official"):
            self.pack()
        self.assertFalse(self.output.exists())
        self.assertFalse(portal.leaderboard(self.runtime)["s1"])

    def test_recovery_pins_old_outcomes_and_runs_only_missing_games(self):
        old = self.plan
        old["engine_lock"] = old["environment"]["crforge_lock"] = {"patch_sha256": "1" * 64}
        old["plan_id"] = records.digest({k: v for k, v in old.items() if k != "plan_id"})
        first, second = old["games"][:2]
        old_path = self.write_receipt(self.source, first)
        original_bytes = old_path.read_bytes()
        old_sha = records.read_receipt(old_path)["sha256"]
        fresh = dict(old, referee_sha256="3" * 64, environment={**old["environment"], "referee_sha256": "3" * 64})
        self.plan = s1_event_plan.recover_plan(fresh, old, {first["id"]: old_sha}, run=42, commit="a" * 40)
        records.write(self.root / "recovered.json", self.plan)
        self.assertEqual(self.plan, s1_event_plan.read_plan(self.root / "recovered.json"))
        with self.assertRaisesRegex(ValueError, "restore the original shard"):
            s1_event.evaluate(self.plan, self.root / "empty")

        def play(jobs, **kwargs):
            self.assertEqual(len(jobs), 1)
            self.assertEqual(jobs[0][3]["competition"]["id"], second["id"])
            return [records.read_receipt(self.write_receipt(self.source, second))]

        with (patch.object(s1_event, "evaluate_many", side_effect=play),
              patch.object(s1_event, "environment", return_value=fresh["environment"]),
              patch.object(s1_event, "source_hash", return_value=fresh["referee_sha256"]),
              patch.object(s1_event, "official_image", return_value="test")):
            result = s1_event.evaluate(self.plan, self.source, entrants=self.root / "entrants", limit=1)
        self.assertEqual((result["already_complete"], result["played"]), (1, 1))
        self.assertEqual(original_bytes, old_path.read_bytes())
        self.write_receipt(self.source, first, scored_win=True)
        with self.assertRaisesRegex(ValueError, "original receipt changed"):
            s1_event.completed(self.plan, self.source)
        with self.assertRaisesRegex(ValueError, "original draw"):
            s1_event_plan.recover_plan({**fresh, "games": fresh["games"][1:]}, old,
                                       {first["id"]: old_sha}, run=42, commit="a" * 40)

    def test_extension_preserves_original_receipts_and_only_plays_new_pairs(self):
        original = self.plan
        for game in original["games"]:
            self.write_receipt(self.source, game)
        roster, entries = s1_event_plan.fixtures()
        extra = dict(roster[2], seal_sha256="c" * 64, commit="d" * 40)
        files, origin = entries[extra["id"]]
        packages.materialize(files, self.root / "entrants" / origin["event_entrant"])
        self.versions[extra["id"]] = _version((files, origin))
        plan = {k: v for k, v in original.items() if k != "plan_id"}
        plan["roster"] = original["roster"] + [extra]
        plan["games"] = s1_event_plan.games_for("first", "official", [r["id"] for r in plan["roster"]],
                                               [r["id"] for r in plan["anchors"]], list(self.pool["decks"]))
        s1_event_plan.extend_plan(plan, original)
        records.write(self.root / "plan.json", {**plan, "plan_id": records.digest(plan)})
        self.plan = s1_event_plan.read_plan(self.root / "plan.json")
        incoming = self.root / "new"
        delta = [g for i in range(20) for g in s1_event.shard_games(self.plan, f"{i}/20")]
        self.assertEqual(len(delta), 432)
        self.assertTrue(all(extra["id"] in g["players"] for g in delta))
        for game in delta:
            self.write_receipt(incoming, game)
        stats = s1_event.status(self.plan, s1_event.completed(self.plan, incoming), 20)
        self.assertEqual(stats["missing_previous"], 432)
        self.assertFalse(stats["missing_shards"])
        self.assertEqual(s1_event.copy_ledger(self.plan, incoming, self.source)["missing"], 0)
        s1_opening.restore(self.runtime, self.pack())
        self.assertEqual(len(s1_opening.read(self.runtime)[1]), 864)
        with self.assertRaisesRegex(ValueError, "frozen S1 assignment"):
            s1_event.completed(original, incoming)

        for change in ({"environment": {"runtime": "other"}},
                       {"roster": [{**plan["roster"][0], "sha256": "a" * 64}, *plan["roster"][1:]]},
                       {"games": [{**plan["games"][0], "seed": 0}, *plan["games"][1:]]}):
            changed = {**plan, **change}
            records.write(self.root / "bad.json", {**changed, "plan_id": records.digest(changed)})
            with self.assertRaisesRegex(ValueError, "frozen ancestor"):
                s1_event_plan.read_plan(self.root / "bad.json")
        with self.assertRaisesRegex(ValueError, "strictly expand"):
            s1_event_plan.extend_plan(dict(original), original)

    def test_restore_scores_and_publish_once_then_join_pr(self):
        for i, game in enumerate(self.plan["games"]):
            self.write_receipt(self.source, game, fault=0 if i == 0 else None, scored_win=i % 3 == 0)
        bundle = self.pack()
        receipts = s1_event.completed(self.plan, self.source)
        report, _ = s1_event.summarize(self.plan, receipts, self.calibration)
        with patch.object(s1_event, "evaluate", side_effect=AssertionError):
            s1_opening.restore(self.runtime, bundle)
            s1_opening.restore(self.runtime, bundle)
        with patch.object(rating, "fit_rating", wraps=rating.fit_rating) as fit:
            boards = portal.leaderboard(self.runtime)
        self.assertEqual(len(fit.call_args_list[0].args[0]), 9000 + 432)
        self.assertEqual(len(boards["s1"]), 2)
        self.assertEqual(boards["s2"], [])
        for row, expected in zip(boards["s1"], report["ranking"], strict=True):
            self.assertEqual(row["id"], expected["id"])
            self.assertEqual(row["version"]["method"], self.versions[row["id"]]["method"])
            self.assertNotIn("pr", row["version"])
            self.assertNotIn("commit", row["version"])
            self.assertEqual({key: row[key] for key in ("rating", "low", "high")}, expected["joint_bt"])
            self.assertEqual(row["wins"] + row["losses"] + row["draws"], 288)
            self.assertEqual(row["losses"], expected["results"]["loss"])
        site = self.root / "site"
        with patch.object(portal, "official_benchmarks", return_value={}):
            records.publish(self.runtime, site, boards=boards)
        self.assertEqual(len(list((site / "receipts").glob("*.json"))), 432)
        self.assertEqual(len(list((site / "replays").glob("*.json.gz"))), 1)
        self.assertEqual(len(json.loads((site / "versions.json").read_bytes())), 2)
        self.assertIn("entrant:cycle", (site / "index.html").read_text())

        challenger = {"pr": 1, "commit": "c" * 40, "author": "user", "slug": "user__cycle", "track": "code",
                      "season": S1, "updated_at": 100, "sha256": self.versions["entrant:cycle"]["sha256"]}
        games = []
        for peer in ("entrant:cycle", "official:mid"):
            spec = {"season": S1, "bots": [challenger, self.versions[peer]]}
            receipt = records.seal(spec, {"status": "completed", "result": {"tick": 5, "winner": 0}})
            records.write(self.runtime / "matches" / receipt["match_id"] / "receipt.json", receipt)
            games.append({"challenger_seat": 0, "match_id": receipt["match_id"]})
        with (patch.object(history, "series_for", return_value=[{"version": challenger, "games": games}]),
              patch.object(rating, "fit_rating", wraps=rating.fit_rating) as fit):
            joined = portal.leaderboard(self.runtime, bootstrap=0)
        self.assertEqual(len(joined["s1"]), 3)
        graph = fit.call_args_list[0].args[0]
        self.assertEqual([b for a, b, score in graph[-2:]], ["entrant:cycle", "official:mid"])
        self.assertNotEqual(graph[-2][0], "entrant:cycle")
        self.assertEqual(len(graph), 9434)

        # A withdrawn head-to-head removes one graph edge and one result for each side.
        last = receipts[self.plan["games"][-1]["id"]]
        with patch.object(portal, "operations", return_value=[{"kind": "withdrawal", "matches": [last["match_id"]]}]):
            revised = portal.leaderboard(self.runtime, bootstrap=0)
        self.assertEqual([r["wins"] + r["losses"] + r["draws"] for r in revised["s1"]], [287, 287])

        changed = self.runtime / "s1-opening/calibration.json"
        records.write(changed, [("official:weak", "official:strong", 1), *self.calibration[1:]])
        with self.assertRaisesRegex(ValueError, "evidence"):
            portal.leaderboard(self.runtime, bootstrap=0)
        bundle.write_bytes(b"broken")
        with self.assertRaisesRegex(ValueError, "checksum"):
            s1_opening.restore(self.runtime, bundle)
