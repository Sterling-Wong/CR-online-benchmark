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
from workspace.challenge import practice_summary, report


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
        self.assertEqual(Counter((row["opponent"], row["category"]) for row in pr),
                         {(gate, category): games for gate in GATES
                          for category, games in (("mirror", 8), ("cross", 16))})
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

    def test_six_anchor_fast_sample_keeps_pairs_and_covers_eighteen_decks(self):
        for index in range(32):
            pr = schedule.s1_schedule(DECKS, GATES, f"{index:040x}", salt=SALT, local=True)
            fast = schedule.s1_fast_sample(pr)
            self.assertEqual(len(fast), 24)
            self.assertEqual(fast, schedule.s1_fast_sample(pr))
            self.assertEqual(Counter((row["opponent"], row["category"]) for row in fast),
                             {(gate, category): 2 for gate in GATES for category in ("mirror", "cross")})
            self.assertEqual(len({d for row in fast for d in row["deck_ids"]}), 18)
            pairs = {row["schedule_id"]: (row, second) for row, second in zip(pr[::2], pr[1::2], strict=True)}
            for first, second in zip(fast[::2], fast[1::2], strict=True):
                self.assertEqual((first, second), pairs[first["schedule_id"]])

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

    def test_historical_archive_reproduces_ratings_and_reanchored_intervals(self):
        archive = anchors.s1_legacy_anchors()
        official = anchors.load_anchors()
        matchups = archive["calibration"]["matchups"]
        games = [(*pair.split("/"), score) for pair, counts in matchups.items()
                 for outcome, score in (("loss", 0), ("draw", .5), ("win", 1))
                 for _ in range(counts.get(outcome, 0))]
        self.assertEqual(len(games), 3600)
        old = rating.fit_rating(games, reference="weak")
        new = rating.fit_rating(games, reference="strong", keep_samples=True)
        self.assertEqual((new["strong"]["rating"], new["strong"]["low"], new["strong"]["high"]), (0, 0, 0))
        self.assertEqual(new["strong"]["samples"], [0] * 200)
        self.assertEqual(sorted(old, key=lambda k: old[k]["rating"]), sorted(new, key=lambda k: new[k]["rating"]))
        previous = official["calibration"]["previous_ratings"]
        self.assertAlmostEqual(official["legacy_s1_offset"], old["strong"]["rating"])
        for entry in archive["anchors"]:
            name = entry["id"]
            self.assertEqual(entry["rating"], round(old[name]["rating"], 4))
            self.assertEqual(previous[name], round(old[name]["rating"] - old["strong"]["rating"], 4))
        for pair in matchups:
            a, b = pair.split("/")
            old_difference = old[a]["rating"] - old[b]["rating"]
            new_difference = new[a]["rating"] - new[b]["rating"]
            self.assertAlmostEqual(old_difference, new_difference, places=3)
            self.assertAlmostEqual(rating._probability(old_difference / rating.SCALE),
                                   rating._probability(new_difference / rating.SCALE), places=6)
        scores = [("strong", 0), ("mid", .5), ("weak", 1)]
        legacy = rating.fixed_rating(scores, {name: row["rating"] for name, row in old.items()})
        updated = rating.fixed_rating(scores, previous)
        self.assertAlmostEqual(updated, legacy - old["strong"]["rating"], places=3)


class AnchorTests(unittest.TestCase):
    def test_published_six_anchor_scores_reproduce_from_the_9000_game_matrix(self):
        config = anchors.load_anchors()
        evidence = config["calibration"]
        self.assertEqual(evidence["failed_checks"], [])
        self.assertEqual(evidence["reused_historical_receipts"], 0)
        self.assertEqual(len(evidence["matchups"]), 15)
        self.assertTrue(all(sum(counts.values()) == 600 for counts in evidence["matchups"].values()))
        games = [(*pair.split("/"), score) for pair, counts in evidence["matchups"].items()
                 for outcome, score in (("loss", 0), ("draw", .5), ("win", 1))
                 for _ in range(counts.get(outcome, 0))]
        fitted = rating.fit_rating(games, reference="strong")
        for entry in config["anchors"]:
            result = fitted[entry["id"]]
            self.assertEqual(entry["rating"], round(result["rating"], 4))
            self.assertEqual(entry["calibration_ci"], [round(result[side], 4) for side in ("low", "high")])
            if entry["id"] in anchors.S1_CPP_TIERS:
                anchors.anchor_opponent(entry)

    def test_six_anchors_add_5400_games_without_changing_the_3600_original_assignments(self):
        with patch.object(anchors, "anchor_opponent", side_effect=lambda entry, **_: (None, {"official": entry["id"]})):
            with patch.object(anchors, "load_anchors", return_value=anchors.s1_legacy_anchors()):
                old_config, _, original = anchors.calibration_schedule(schedule.S1)
            new_config, _, candidate = anchors.calibration_schedule(schedule.S1)
            _, _, pilot = anchors.calibration_schedule(schedule.S1, candidate=True, pilot=True)
        names = {row["id"] for row in old_config["anchors"]}
        pairs = [tuple(sorted(b[1]["official"] for b in job[0])) for job in candidate]
        self.assertEqual(len(pairs), 9000)
        self.assertEqual(len(set(pairs)), 15)
        self.assertEqual(set(Counter(pairs).values()), {600})
        self.assertEqual(original, [job for pair, job in zip(pairs, candidate, strict=True) if set(pair) <= names])
        self.assertEqual(new_config["reference"], "strong")
        self.assertTrue(all(row["rating"] is not None for row in new_config["anchors"]))
        self.assertEqual(new_config, anchors.load_anchors(schedule.S1, candidate=True))
        self.assertEqual(len(pilot), len(candidate))
        self.assertNotEqual([row[2] for row in pilot], [row[2] for row in candidate])

    def test_s1_amendment_changes_only_both_seats_of_the_failed_opening(self):
        config = anchors.load_anchors(schedule.S1, candidate=True)
        original = dict(config)
        original.pop("calibration_amendment")
        with patch.object(anchors, "anchor_opponent", side_effect=lambda x, **_: x["id"]):
            with patch.object(anchors, "load_anchors", return_value=original):
                _, _, before = anchors.calibration_schedule(schedule.S1)
            _, _, after = anchors.calibration_schedule(schedule.S1, candidate=True)
        changed = [(a, b) for a, b in zip(before, after, strict=True) if a != b]
        self.assertEqual([b[0] for a, b in changed], [("strong", "expert"), ("expert", "strong")])
        self.assertNotIn(46848, {job[2] for job in before})
        for (seats, decks, seed, opts), new in changed:
            self.assertEqual((decks, seed), (["p13", "p22"], 46847))
            row = {**opts["competition"], "seed": 46848}
            self.assertEqual(new, (seats, decks, 46848, {**opts, "competition": row}))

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
    def test_s2_report_uses_cli_slots_at_both_ends(self):
        receipts = [
            dict(spec=dict(season=schedule.S2, deck_ids=["p01", f"custom-{slot}"],
                           competition=dict(challenger_seat=1, deck_ids=["p01", slot],
                                            opponent="weak", category="gauntlet")),
                 metrics=[{}, {"timeouts": 0}], match_id=str(slot), status="completed", result={"winner": 1})
            for slot in (0, 4)
        ]
        with TemporaryDirectory() as temp:
            summary = report(receipts, {"weak": 0}, Path(temp), practice=True)
        for slot in (0, 4):
            self.assertIn(f"| {slot} | 1 | 0 | 0 | 100.0% |", summary)
            self.assertIn(f"| CLI 槽位 {slot} |", summary)
        self.assertIn("| p01 | 2 | 0 | 0 | 100.0% |", summary)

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
        self.assertIn("| CLI 槽位 0/1 | 0 / 2 | 0.0% | 无回放", summary)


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
