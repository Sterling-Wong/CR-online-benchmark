"""Independent S1 roster and ledger contract tests with no real matches."""
from collections import Counter, defaultdict
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from engine.season import load_season
from referee import packages, records, replay, s1_event, s1_event_plan
from referee.deckbuild import S1
from referee.evaluate import _version
from workspace import timer


def _replay_data(match_id, result):
    return {"schema": replay.SCHEMA, "match_id": match_id, "events": [],
            "board": {"cols": 18, "rows": 32, "units_per_cell": 1000},
            "result": result,
            "frames": [{"tick": tick, "elapsed_ms": tick * 50, "crowns": count, "entities": [], "towers": []}
                       for tick, count in ((0, [0, 0]), (result["tick"], result["crowns"]))]}


class EventScheduleTests(unittest.TestCase):
    def test_event_ids_match_local_plan_and_hosted_matrix(self):
        script = records.ROOT / ".github/scripts/s1-matrix.py"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "plan.json"
            for event, valid in (("S1-Bot9", True), ("9", True), ("a" * 64, True), ("a" * 65, False),
                                 ("a_b", False), ("-abc", False), ("a.b", False), ("", False)):
                with self.subTest(event=event):
                    result = subprocess.run([sys.executable, "-B", str(script)], capture_output=True, text=True,
                                            env={"SETTINGS": json.dumps({"event": event}),
                                                 "GITHUB_OUTPUT": str(path.with_suffix(".out"))})
                    self.assertEqual(result.returncode == 0, valid, result.stderr)
                    data = {"event": event, "mode": "smoke", "schema": s1_event_plan.SCHEMA, "season": S1,
                            "schedule": s1_event_plan.SCHEDULE, "reference": s1_event_plan.REFERENCE}
                    records.write(path, {**data, "plan_id": records.digest(data)})
                    if valid:
                        self.assertEqual(s1_event_plan.read_plan(path)["event"], event)
                    else:
                        with self.assertRaisesRegex(ValueError, "event plan"):
                            s1_event_plan.read_plan(path)
                        with self.assertRaisesRegex(ValueError, "event ID"):
                            s1_event_plan.make_plan(event, "smoke")

    def test_published_event_binding_matches_current_referee(self):
        config = s1_event_plan.anchors.load_anchors()
        bound = s1_event_plan._calibrated_environment(config)
        self.assertEqual(bound["referee_sha256"], s1_event_plan.source_hash())

    def test_amendment_pins_distinct_archive_and_event_source_hashes(self):
        env = {"referee_sha256": "a" * 64, "image": "locked", "engine_build": {}, "crforge_lock": {},
               "runtime": "docker", "limits": {}, "compilers": ["docker-compiler:test"]}
        config = {"calibration": {"environment": env},
                  "calibration_amendment": {"receipt_referee_sha256": "a" * 64, "event_referee_sha256": "b" * 64}}
        archived = s1_event_plan._calibrated_environment(config, receipts=True)
        current = s1_event_plan._calibrated_environment(config)
        self.assertEqual(archived["referee_sha256"], "a" * 64)
        self.assertEqual(current, {**archived, "referee_sha256": "b" * 64})
        config["calibration_amendment"]["event_compiler"] = "docker-compiler:" + "c" * 64
        self.assertEqual(s1_event_plan._calibrated_environment(config)["compiler"], "docker-compiler:" + "c" * 64)
        self.assertEqual(s1_event_plan._calibrated_environment(config, receipts=True), archived)
        env["referee_sha256"] = "c" * 64
        with self.assertRaises(ValueError):
            s1_event_plan._calibrated_environment(config)

    def test_size_exam_and_symmetric_pairs(self):
        deck_ids = list(load_season()["decks"])
        anchor_ids = ["official:" + key for key in s1_event_plan.ANCHORS]
        for count, total in ((3, 864), (9, 6480), (10, 7920), (12, 11232), (16, 19584)):
            with self.subTest(entrants=count):
                entrants = [f"entrant:{i:02}" for i in range(count)]
                games = s1_event_plan.games_for("test-event", "rehearsal", entrants, anchor_ids, deck_ids)
                self.assertEqual(len(games), total)
                self.assertEqual(len({r["id"] for r in games}), total)
                pairs = defaultdict(list)
                exams = defaultdict(list)
                pairings = defaultdict(Counter)
                for g in games:
                    self.assertGreaterEqual(g["seed"], 61001)
                    self.assertLess(g["seed"], 2**31)
                    pairs[g["pair"]].append(g)
                    a, b = sorted(g["players"])
                    pairings[a, b][g["category"]] += 1
                    if b.startswith("official:"):
                        exams[a].append((b, g["category"], g["deck_ids"], g["seed"], g["players"].index(a)))
                self.assertEqual(len({str(exam) for exam in exams.values()}), 1)
                self.assertEqual(set(deck_ids), {deck for exam in exams.values() for row in exam for deck in row[2]})
                for (a, b), counts in pairings.items():
                    self.assertEqual(counts, {"mirror": 8, "cross": 16} if b.startswith("official:")
                                     else {"mirror": 48, "cross": 96})
                self.assertEqual(len(pairs), total // 2)
                for a, b in pairs.values():
                    self.assertEqual(a["players"], b["players"][::-1])
                    self.assertEqual(a["deck_ids"], b["deck_ids"])
                    self.assertEqual(a["seed"], b["seed"])
                shards = [s1_event.shard_games({"games": games}, f"{i}/7") for i in range(7)]
                self.assertEqual({r["id"] for core in shards for r in core}, {r["id"] for r in games})
                self.assertEqual(sum(map(len, shards)), total)
                self.assertTrue(all(all(n == 2 for n in Counter(g["pair"] for g in core).values())
                                    for core in shards))

    def test_distinct_id_pairings_and_same_anchor_exam(self):
        roster, _ = s1_event_plan.fixtures()
        ids = [r["id"] for r in roster]
        oath = ["official:" + key for key in s1_event_plan.ANCHORS]
        decks = list(load_season()["decks"])
        games = s1_event_plan.games_for("exam", "smoke", ids, oath, decks)
        self.assertEqual(len(games), 14)
        self.assertEqual(sum(g["selected_replay"] for g in games), 2)


class EventCollectionTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.roster = self.root / "roster.json"
        self.timer_runtime = self.root / "history"

    def entrant(self, identifier):
        path = self.root / "submissions" / "s1" / f"same-login__{identifier}"
        shutil.copytree(s1_event_plan.FIXTURES / "pressure", path)
        _, session = timer.start_session(path, participant=True, budget_minutes=1, root=self.root,
                                         runtime=self.timer_runtime, now=100.0)
        (session / "DEVLOG.md").write_text("dev record")
        (session / "POSTMORTEM.md").write_text("postmortem")
        (session / "highlights").mkdir()
        for i in (1, 2):
            result = {"winner": 0, "tick": 5, "crowns": [1, 0], "finish": "terminal"}
            raw = gzip.compress(records.canonical(_replay_data(f"{i:064x}", result)), mtime=0)
            (session / "highlights" / f"{i}.json.gz").write_bytes(raw)
        sha = packages.inspect(packages.directory(path), require_profile=True, season=S1)["sha256"]
        for event, metrics, start, end in (("smoke", {"passed": True}, 110.0, 120.0),
                                             ("challenge_fast", {"faults": 0, "matches": 24, "mode": "fast"}, 130.0, 140.0)):
            timer.record_hook(path, event, metrics=metrics, root=self.root, runtime=self.timer_runtime,
                              referee_package_sha256=sha, started_epoch=start, now=end)
        _, _, _, timeline, _ = timer.finish_session(path, root=self.root, runtime=self.timer_runtime, now=159.99)
        seal = json.loads(timeline.read_bytes())
        seal["git_head"] = "abcde" * 8
        records.write(timeline, seal)
        return {"id": identifier, "name": "封箱测试", "model": "same model", "tool": "test",
                "package": path.relative_to(self.root).as_posix(), "timeline": timeline.relative_to(self.root).as_posix(),
                "referee_package_sha256": sha}

    def collect(self, rows):
        records.write(self.roster, {"schema": s1_event_plan.ROSTER_SCHEMA, "entrants": rows})
        return s1_event_plan.collect(self.roster, self.root)

    def test_seal_receipts_and_roster_order(self):
        one, two = self.entrant("one"), self.entrant("two")
        roster, _ = self.collect([two, one])
        self.assertEqual(roster, self.collect([one, two])[0])
        self.assertEqual(roster[0]["commit"], roster[1]["commit"])
        self.assertEqual(roster[0]["sha256"], roster[1]["sha256"])
        self.assertNotEqual(roster[0]["version_sha256"], roster[1]["version_sha256"])
        self.assertNotIn("timeline", roster[0])
        self.assertNotIn("package", roster[0])
        with self.assertRaisesRegex(ValueError, "referee package SHA-256"):
            self.collect([one, {**two, "referee_package_sha256": "0" * 64}])
        with self.assertRaisesRegex(ValueError, "duplicate entrant ID"):
            self.collect([one, {**two, "id": "ONE"}])
        with self.assertRaisesRegex(ValueError, "unsupported path"):
            self.collect([one, {**two, "package": "../other"}])
        path = self.root / two["timeline"]
        seal = json.loads(path.read_bytes())
        seal["referee_package_sha256"] = seal["final_package_sha256"]
        records.write(path, seal)
        with self.assertRaisesRegex(ValueError, "seal or referee package SHA-256"):
            self.collect([one, two])

    def test_collection_rejects_expired_or_incomplete_timing(self):
        one, two = self.entrant("one"), self.entrant("two")
        path = self.root / two["timeline"]
        seal = json.loads(path.read_bytes())
        for change in ({"active_seconds": 60}, {"active_seconds": 61}, {"overtime_seconds": 1},
                       {"active_seconds": None}, {"budget_seconds": None}):
            with self.subTest(change=change):
                records.write(path, {**seal, **change})
                with self.assertRaisesRegex(ValueError, "active time budget"):
                    self.collect([one, two])

    def test_missing_acceptance_and_materials_rejected(self):
        one, two = self.entrant("one"), self.entrant("two")
        path = self.root / two["timeline"]
        seal = json.loads(path.read_bytes())
        challenge = next(e for e in seal["events"] if e["kind"] == "challenge_fast")
        challenge["metrics"]["matches"] = 22
        records.write(path, seal)
        with self.assertRaisesRegex(ValueError, "successful final acceptance"):
            self.collect([one, two])
        challenge["metrics"]["matches"] = 24
        challenge["started_epoch"] = 115.0
        records.write(path, seal)
        with self.assertRaisesRegex(ValueError, "successful final acceptance"):
            self.collect([one, two])
        (path.parent / "POSTMORTEM.md").unlink()
        with self.assertRaisesRegex(ValueError, "POSTMORTEM.md"):
            self.collect([one, two])


class SyntheticReceipts:
    def write_receipt(self, runtime, game, *, fault=None, changed_seed=False, scored_win=False):
        versions = [self.versions[key] for key in game["players"]]
        spec = s1_event._spec(self.plan, game, versions, self.pool)
        if changed_seed:
            spec["seed"] += 1
        mid = records.digest(spec)
        path = runtime / "matches" / mid
        metrics = [{"timeouts": int(fault == i)} for i in range(2)]
        result = {"winner": 0 if scored_win else None, "tick": 5,
                  "crowns": [1, 0] if scored_win else [0, 0], "finish": "terminal"}
        outcome = {"status": "completed", "metrics": metrics, "result": result}
        if fault is not None:
            outcome = {"status": "bot_fault", "metrics": metrics,
                       "fault": {"seat": fault, "code": "timeout_limit", "tick": 5}}
        elif game["selected_replay"]:
            raw = gzip.compress(records.canonical(_replay_data(mid, result)), mtime=0)
            records.atomic(path / replay.FILE, raw)
            outcome["replay"] = {"schema": replay.SCHEMA, "sha256": hashlib.sha256(raw).hexdigest()}
        records.write(path / "receipt.json", records.seal(spec, outcome))
        return path / "receipt.json"


class EventLedgerTests(SyntheticReceipts, unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.runtime = self.root / "ledger"
        roster, entries = s1_event_plan.fixtures()
        anchor_versions = {}
        for anchor in s1_event_plan.ANCHORS:
            key = "official:" + anchor
            files, _ = entries[roster[0]["id"]]
            anchor_versions[key] = _version((files, {"official": anchor}))
        self.versions = {**{key: _version(entry) for key, entry in entries.items()}, **anchor_versions}
        anchors = [{"id": key, "name": key, "track": version["track"], "frozen_rating": None,
                    "version_sha256": records.digest(version)} for key, version in anchor_versions.items()]
        self.pool = load_season()
        games = s1_event_plan.games_for("test", "smoke", list(entries), list(anchor_versions),
                                        list(self.pool["decks"]))
        plan = {"event": "test", "season": S1, "mode": "smoke", "schema": s1_event_plan.SCHEMA,
                "schedule": s1_event_plan.SCHEDULE, "roster": roster, "anchors": anchors,
                "deck_pool_sha256": records.digest(self.pool), "reference": "official:strong",
                "environment": {"runtime": "docker", "compiler": "mock compiler"},
                "calibration": {"status": "test-only", "games": 0}, "games": games}
        self.plan = {**plan, "plan_id": records.digest(plan)}

    def test_validate_resume_conflicts_and_environment_drift(self):
        first = self.plan["games"][0]
        self.write_receipt(self.runtime, first)
        completed = s1_event.completed(self.plan, self.runtime)
        self.assertEqual(list(completed), [first["id"]])
        self.assertEqual(s1_event.status(self.plan, completed, 3)["remaining_by_shard"], {0: 5, 1: 4, 2: 4})
        copy = self.root / "transfer"
        self.assertEqual(s1_event.copy_ledger(self.plan, self.runtime, copy)["completed"], 1)
        self.assertEqual(s1_event.copy_ledger(self.plan, copy, self.runtime)["completed"], 1)
        self.write_receipt(copy, first, scored_win=True)
        with self.assertRaisesRegex(ValueError, "conflicting receipt"):
            s1_event.copy_ledger(self.plan, copy, self.runtime)
        self.write_receipt(copy, self.plan["games"][1], changed_seed=True)
        with self.assertRaisesRegex(ValueError, "frozen S1 assignment"):
            s1_event.completed(self.plan, copy)

    def test_corrupt_or_missing_receipts_block_publication(self):
        path = self.write_receipt(self.runtime, self.plan["games"][0])
        with self.assertRaisesRegex(ValueError, "missing 13"):
            s1_event.publish(self.plan, self.runtime, self.root / "site")
        path.write_bytes(path.read_bytes().replace(b'"timeouts":0', b'"timeouts":1'))
        with self.assertRaisesRegex(ValueError, "invalid receipt"):
            s1_event.completed(self.plan, self.runtime)

    def test_frozen_resume_only_runs_missing_rows(self):
        self.plan["referee_sha256"] = "same-referee"
        first, second = self.plan["games"][:2]
        self.write_receipt(self.runtime, first)

        def evaluator(jobs, **kwargs):
            self.assertEqual(len(jobs), 1)
            self.assertEqual(jobs[0][-1]["competition"]["id"], second["id"])
            self.assertTrue(kwargs["stable_compiler"])
            path = self.write_receipt(self.runtime, second)
            return [records.read_receipt(path)]

        with (patch.object(s1_event, "evaluate_many", side_effect=evaluator),
              patch.object(s1_event, "source_hash", return_value="same-referee"),
              patch.object(s1_event, "environment", return_value=self.plan["environment"]),
              patch.object(s1_event, "official_image", return_value="some-image"),
              patch.object(s1_event, "_inputs", return_value=dict.fromkeys(self.versions, None))):
            status = s1_event.evaluate(self.plan, self.runtime, shard="0/1", limit=1)
        self.assertEqual(status, {"selected": 14, "already_complete": 1, "played": 1, "missing": 12})

    def test_joint_bt_and_idempotent_publication(self):
        for index, game in enumerate(self.plan["games"]):
            self.write_receipt(self.runtime, game, fault=0 if index == 1 else None)
        event = s1_event.publish(self.plan, self.runtime, self.root / "site")
        report = json.loads((event / "ranking.json").read_bytes())
        self.assertEqual(report["fitted_games"], 14)
        self.assertEqual(next(row["joint_bt"] for row in report["anchors"] if row["id"] == "official:strong"),
                         {"rating": 0, "low": 0, "high": 0})
        stats = [row["results"] for row in report["ranking"] + report["anchors"]]
        self.assertEqual(sum(row["faults"] for row in stats), 1)
        self.assertEqual(sum(row["draw"] for row in stats), 26)
        self.assertEqual(sum(row["timeouts"] for row in stats), 1)
        self.assertIn("viewer.html?replay=", (event / "index.html").read_text())
        before = (event / "ranking.json").read_bytes()
        self.assertEqual(event, s1_event.publish(self.plan, self.runtime, self.root / "site"))
        self.assertEqual(before, (event / "ranking.json").read_bytes())
