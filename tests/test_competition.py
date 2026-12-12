"""Published schedule, Bradley–Terry and round evaluator contracts."""
from collections import Counter
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import anchors, battle, packages, rating, schedule
from referee.evaluate import evaluate_many
from referee.records import ROOT
from referee.runner import BotFault, Seat
from workspace.challenge import practice_summary


DECKS = [f"p{i:02}" for i in range(1, 25)]
GATES = list("abcdef")
COMMIT = "a" * 40
SALT = "test"
WAIT = {"kind": "wait"}


class ScheduleTests(unittest.TestCase):
    def test_s1_qualification_and_supplement_cover_all_pairs_once(self):
        pr = schedule.s1_schedule(DECKS, GATES, COMMIT, salt=SALT)
        formal = schedule.s1_schedule(DECKS, GATES, COMMIT, salt=SALT, stage="full")
        self.assertEqual((len(pr), len(formal)), (144, 456))
        self.assertEqual(len({game["schedule_id"] for game in pr + formal}), 600)
        self.assertEqual(Counter(game["opponent"] for game in pr), dict.fromkeys(GATES, 24))
        self.assertEqual(Counter(game["opponent"] for game in formal), dict.fromkeys(GATES, 76))
        pairs = Counter()
        for first, second in zip((pr + formal)[::2], (pr + formal)[1::2]):
            self.assertEqual(first["deck_ids"], second["deck_ids"])
            self.assertEqual(first["seed"], second["seed"])
            self.assertEqual(first["opponent"], second["opponent"])
            self.assertEqual((first["challenger_seat"], second["challenger_seat"]), (0, 1))
            pairs[tuple(sorted(first["deck_ids"]))] += 1
        self.assertEqual(pairs, {(a, b): 1 for i, a in enumerate(DECKS) for b in DECKS[i:]})
        self.assertEqual(pr, schedule.s1_schedule(DECKS, GATES, COMMIT, salt=SALT))
        practice = schedule.s1_schedule(DECKS, GATES, COMMIT, salt=SALT, local=True)
        self.assertTrue(all(10001 <= row["seed"] < 61001 for row in practice))
        self.assertTrue(all(row["seed"] >= 61001 for row in pr + formal))

    def test_s2_preserves_challenger_slots_and_covers_s1_gauntlet(self):
        pr = schedule.s2_schedule(DECKS, GATES, COMMIT, salt=SALT, duel_gates=GATES)
        first_submission = schedule.s2_schedule(DECKS, GATES, COMMIT, salt=SALT)
        supplement = schedule.s2_schedule(DECKS, GATES, COMMIT, salt=SALT, stage="full", duel_gates=GATES)
        self.assertEqual((len(pr), len(first_submission), len(supplement)), (120, 120, 180))
        self.assertEqual(Counter(row["category"] for row in pr), {"gauntlet": 60, "duel": 60})
        self.assertTrue(all(row["category"] == "gauntlet" for row in first_submission))
        self.assertTrue(all(row["category"] == "duel" for row in supplement))
        self.assertEqual({row["deck_ids"][1 - row["challenger_seat"]] for row in pr[:60]}, set(DECKS))
        self.assertTrue(all(a != b for row in supplement for a, b in [row["deck_ids"]]))
        counts = Counter()
        for first, second in zip((pr + supplement)[::2], (pr + supplement)[1::2]):
            self.assertEqual(first["deck_ids"], second["deck_ids"][::-1])
            self.assertEqual(first["seed"], second["seed"])
            self.assertEqual(first["series"], second["series"])
            for row in (first, second):
                seat = row["challenger_seat"]
                counts[(row["deck_ids"][seat], seat)] += 1
        self.assertEqual(counts, {(slot, seat): 30 for slot in range(5) for seat in (0, 1)})

    def test_s2_late_stage_samples_18_distinct_opponents(self):
        standings = {str(i): 10 * i for i in range(32)}
        opponents = schedule.s2_neighbors(standings, 150, COMMIT, salt=SALT, exclude=("15",))
        self.assertEqual(len(set(opponents)), 18)
        self.assertNotIn("15", opponents)
        self.assertEqual(opponents, schedule.s2_neighbors(standings, 150, COMMIT, salt=SALT, exclude=("15",)))
        self.assertEqual(schedule.s1_neighbors(standings, 150)[:3], ["15", "14", "16"])

    def test_s2_qualification_backfills_each_missing_duel_gate(self):
        for local in (False, True):
            for available in (0, 4, 6):
                with self.subTest(local=local, available=available):
                    duel_gates = [f"duel-{i}" for i in range(available)]
                    rows = schedule.s2_schedule(DECKS, GATES, COMMIT, salt=SALT,
                                                local=local, duel_gates=duel_gates)
                    duel = [row for row in rows if row["category"] == "duel"]
                    self.assertEqual(len(rows), 120)
                    self.assertEqual(Counter(row["opponent"] for row in duel), dict.fromkeys(duel_gates, 10))
                    gauntlet = [row for row in rows if row["category"] == "gauntlet"]
                    self.assertEqual(len(gauntlet), 120 - 10 * available)
                    self.assertEqual({r["deck_ids"][1 - r["challenger_seat"]] for r in gauntlet}, set(DECKS))
                    for first, second in zip(rows[::2], rows[1::2], strict=True):
                        self.assertEqual(first["seed"], second["seed"])
                        self.assertEqual(first["deck_ids"], second["deck_ids"][::-1])
                        self.assertEqual((first["challenger_seat"], second["challenger_seat"]), (0, 1))
                        self.assertEqual(10001 <= first["seed"] <= 61000, local)


class RatingTests(unittest.TestCase):
    def test_scale_anchor_uncertainty_and_disconnected_games(self):
        records = [("pro", "weak", 1)] * 100 + [("pro", "weak", 0)] * 10
        records += [("off-graph", "unknown", 1)]
        self.assertAlmostEqual(rating.fixed_rating([("weak", s) for _, b, s in records if b == "weak"],
                                                   {"weak": 0}), 400, delta=10)
        result = rating.fit_rating(records, bootstrap=50, keep_samples=True)
        self.assertEqual(result["weak"]["rating"], 0)
        self.assertEqual(len(result["pro"]["samples"]), 50)
        self.assertAlmostEqual(result["pro"]["rating"], 400, delta=10)
        self.assertLess(result["pro"]["low"], result["pro"]["rating"])
        self.assertLess(result["pro"]["rating"], result["pro"]["high"])
        self.assertNotIn("off-graph", result)


class AnchorTests(unittest.TestCase):
    def test_calibration_runs_full_round_robin_and_freezes_versions(self):
        config = {"schema": "cr.anchors.v1", "salt": "test", "reference": "weak",
                  "anchors": [{"id": tier, "package": f"bots/{tier}", "rating": None}
                              for tier in ("weak", "mid", "strong")]}

        def play(jobs, **options):
            self.assertEqual(options["season"], schedule.S1)
            counts = Counter(tuple(sorted(row["official"] for _, row in inputs))
                             for inputs, *_ in jobs)
            self.assertEqual(counts, {("mid", "strong"): 600, ("mid", "weak"): 600,
                                      ("strong", "weak"): 600})
            return [{"status": "completed", "result": {"winner": None}, "sha256": f"{index:064x}",
                     "metrics": [{"timeouts": 0, "decision_percentiles_ns": {"p95": 1000}}] * 2,
                     "spec": {"bots": [bot for _, bot in inputs], "deck_ids": decks}}
                    for index, (inputs, decks, *_) in enumerate(jobs)]

        with (TemporaryDirectory() as tmp, patch.object(anchors, "load_anchors", return_value=config),
              patch.object(anchors, "evaluate_many", side_effect=play),
              patch.object(anchors.calibration_audit, "release_metrics", return_value={"environment": {"referee_sha256": "test"}}),
              patch.object(anchors, "source_hash", return_value="test"),
              patch.object(anchors.calibration_audit, "release_checks", return_value={"failed_checks": []})):
            output = Path(tmp) / "anchors.json"
            ratings = anchors.calibrate(output)
            frozen = json.loads(output.read_bytes())
        self.assertEqual(ratings["weak"]["rating"], 0)
        self.assertTrue(all(row["rating"] == 0 and len(row["sha256"]) == 64 for row in frozen["anchors"]))
        bad = {**frozen["anchors"][0], "sha256": "0" * 64}
        with self.assertRaisesRegex(ValueError, "calibrated package"):
            anchors.anchor_opponent(bad)


class RoundTests(unittest.TestCase):
    def test_trusted_local_calibration_can_build_in_the_pinned_image(self):
        inputs = [(packages.directory(ROOT / "bots" / tier), {"official": tier}) for tier in ("weak", "mid")]
        jobs = [(inputs, ["p01", "p02"], 123)]
        with (TemporaryDirectory() as folder,
              patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.compile_bot") as build,
              patch("referee.evaluate.compiler_identity", return_value="pinned-image") as identify,
              patch("referee.evaluate.remove_container") as remove,
              patch("referee.evaluate.run_worker", return_value={
                  "status": "completed", "result": {"winner": 0, "tick": 10}})):
            result, = evaluate_many(jobs, local=True, container_compiler=True, runtime=Path(folder))
        self.assertFalse(identify.call_args.kwargs["local"])
        self.assertEqual([c.kwargs["local"] for c in build.call_args_list], [False, False])
        self.assertEqual(remove.call_count, 2)
        self.assertEqual(result["spec"]["compiler"], "pinned-image")
        self.assertEqual(result["spec"]["runtime"], "local")
        self.assertIn("jdk_release_sha256", result["spec"]["local_runtime"])

    def test_concurrency_compiles_each_package_once_and_reuses_receipts(self):
        inputs = [(packages.directory(ROOT / "bots" / tier), {}) for tier in ("weak", "mid")]
        jobs = [(inputs, ["p01", "p02"], i) for i in range(4)]
        outcome = {"status": "completed", "result": {"winner": 0, "tick": 10}}
        with (TemporaryDirectory() as folder,
              patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.compile_bot") as build,
              patch("referee.evaluate.compiler_identity", return_value="mock"),
              patch("referee.evaluate.run_worker", return_value=outcome) as worker):
            args = {"local": True, "runtime": Path(folder), "workers": 3}
            first = evaluate_many(jobs, **args)
            self.assertEqual(first, evaluate_many(jobs, **args))
            self.assertEqual([r["spec"]["seed"] for r in first], list(range(4)))
            self.assertEqual(build.call_count, 2)
            self.assertEqual(worker.call_count, 4)


class PracticeSummaryTests(unittest.TestCase):
    def test_uses_challenger_seat_and_links_existing_representative_loss(self):
        receipts = []
        with TemporaryDirectory() as temp:
            root = Path(temp)
            for i, (deck, seat, win) in enumerate([
                ("p01", 0, True), ("p01", 1, False), ("p02", 1, True),
                ("p03", 1, False), ("p04", 0, False),
            ]):
                ids = [deck, "p24"] if seat == 0 else ["p24", deck]
                metrics = [{}, {}]
                metrics[seat]["practice"] = dict(decisions=4, at_elixir_cap=i, unused_ability_steps=1)
                receipt = dict(spec=dict(season=schedule.S1, deck_ids=ids, competition={"challenger_seat": seat}),
                               metrics=metrics, match_id=str(i), status="completed",
                               result={"winner": seat if win else 1 - seat}, replay={"schema": "example"})
                receipts.append(receipt)
                if i != 4:
                    replay = root / "matches" / str(i) / "replay.json.gz"
                    replay.parent.mkdir(parents=True)
                    replay.touch()
            summary = practice_summary(receipts, root)
        self.assertIn("50.0%（10/20）", summary)
        self.assertIn("未选择释放 5 个决策步", summary)
        self.assertIn("| p01 | 1 / 2 | 50.0% | [负局](matches/1/replay.json.gz)", summary)
        self.assertIn("| p04 | 0 / 1 | 0.0% | 无回放", summary)
        self.assertNotIn("p02", summary)
        self.assertNotIn("p24", summary)

    def test_one_trick_deck_groups_slots_and_startup_fault_has_no_samples(self):
        receipts = [dict(spec=dict(season=schedule.S2, deck_ids=["p01", "custom-a"],
                                   competition={"challenger_seat": 1, "deck_ids": ["p01", slot]}),
                         metrics=[{}, {}], match_id=str(slot), status="bot_fault", fault={"seat": 1})
                    for slot in (0, 1)]
        summary = practice_summary(receipts, ROOT)
        self.assertIn("没有可统计的决策步", summary)
        self.assertIn("| 阵容位 1/2 | 0 / 2 | 0.0% | 无回放", summary)


class TimeoutTests(unittest.TestCase):
    def test_late_response_cannot_be_reused_for_next_observation(self):
        with TemporaryDirectory() as temp:
            folder = Path(temp)
            (folder / "bot.py").write_text(
                "import json, sys, time\n"
                "for line in sys.stdin:\n"
                "    tick = json.loads(line)['tick']\n"
                "    if tick == 1: time.sleep(0.12)\n"
                "    print(json.dumps({'tick': tick}), flush=True)\n"
            )
            with Seat(0, folder, "bot.py", None, "timeout-test") as seat:
                self.assertEqual(seat.exchange({"tick": 0}, 2, "startup_timeout"), {"tick": 0})
                with self.assertRaises(BotFault) as caught:
                    seat.exchange({"tick": 1}, 0.025, "decision_timeout")
                self.assertEqual(caught.exception.code, "decision_timeout")
                self.assertTrue(caught.exception.request_queued)
                with self.assertRaises(BotFault) as skipped:
                    seat.exchange({"tick": 2}, 0.01, "decision_timeout")
                self.assertFalse(skipped.exception.request_queued)
                self.assertEqual(seat.exchange({"tick": 3}, 1, "decision_timeout"), {"tick": 3})

    def test_fourteen_steps_wait_and_fifteenth_timeout_forfeits(self):
        class Game:
            tick = 0

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

            def views(self):
                return tuple({"tick": self.tick, "owner": index} for index in (0, 1))

            def result(self):
                return None

            def step(self, *actions):
                self.tick += 5
                self.actions.append(actions)
                return []

            actions = []

        def inject(seat, request, *_args, **_kwargs):
            if request["type"] == "start":
                return {"type": "ready", "protocol": battle.PROTOCOL}
            if seat.seat == 0:
                raise BotFault("decision_timeout", 0)
            return {"type": "action", "protocol": battle.PROTOCOL, "action": WAIT}

        job = {"spec": {"bots": [{"entrypoint": "bot.py"}] * 2, "replay_public": False,
                        "seed": 1, "settings": {}, "decks": ["p01", "p02"]},
               "packages": ["unused"] * 2, "containers": ["a", "b"], "image": None}
        with (TemporaryDirectory() as temp,
              patch("engine.match.Game", return_value=Game()),
              patch.object(Seat, "__enter__", lambda seat: seat),
              patch.object(Seat, "__exit__", lambda *args: None),
              patch.object(Seat, "exchange", inject),
              patch.object(battle.SeatProtocol, "observation", lambda _, raw: raw)):
            result = battle.run(job, Path(temp))
        self.assertEqual(Game.actions, [(WAIT, WAIT)] * 14)
        self.assertEqual(result["fault"], {"code": "timeout_limit", "seat": 0, "tick": 70})
        self.assertEqual([metric["timeouts"] for metric in result["metrics"]], [15, 0])
        self.assertGreater(result["metrics"][0]["decision_percentiles_ns"]["p95"], 0)
