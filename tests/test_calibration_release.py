import unittest
from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory

from engine.runtime import LOCK
from referee import packages
from referee.anchors import anchor_opponent
from referee.calibration_audit import recover_manifest, release_checks, release_metrics
from referee.deckbuild import S1, S2, match_decks
from referee.records import digest, seal, write
from referee.runner import LIMITS, limits_for


class CalibrationReleaseTests(unittest.TestCase):
    def test_manifest_binds_the_actual_packages_decks_and_complete_schedule(self):
        ids = ("weak", "mid")
        entries = {name: anchor_opponent({"id": name, "package": "bots/" + name}) for name in ids}
        inputs = [entries[name] for name in ids]
        deck_ids = ["p01", "p02"]
        competition = {"deck_ids": deck_ids, "challenger_seat": 0}
        jobs = [(inputs, deck_ids, seed, {"competition": competition}) for seed in (17, 23)]
        bots = [{**packages.inspect(entries[name][0]), "official": name} for name in ids]
        spec = {**match_decks(inputs, deck_ids, S1, preset_only=True), "bots": bots,
                "competition": competition, "crforge_lock": LOCK, "replay_public": False,
                "limits": LIMITS, "seat_limits": [limits_for("code")] * 2}
        with TemporaryDirectory() as tmp:
            runtime = Path(tmp)
            manifest = runtime / "manifest.json"

            def receipt(seed, **changes):
                result = seal({**spec, "seed": seed, **changes},
                              {"status": "completed", "result": {"winner": 0, "tick": 100}})
                write(runtime / "matches" / result["match_id"] / "receipt.json", result)
                return result

            def recover(rows, checksum=None):
                records = [{k: row[k] for k in ("match_id", "sha256")} for row in rows]
                write(manifest, {"receipts": records,
                                 "receipts_sha256": checksum or digest(sorted(r["sha256"] for r in rows))})
                return recover_manifest(manifest, runtime, jobs, entries, S1)

            first, second = receipt(17), receipt(23)
            self.assertEqual(recover([second, first]), [second, first])
            for rows in ([first], [first, first], [first, receipt(24)],
                         [first, receipt(23, deck_ids=list(reversed(deck_ids)))],
                         [first, receipt(23, bots=[{**bots[0], "entrypoint": "other.cpp"}, bots[1]])],
                         [first, receipt(23, seat_limits=[LIMITS, LIMITS])],
                         [first, receipt(23, bots=[{**bots[0], "sha256": "changed"}, bots[1]])]):
                with self.assertRaises(ValueError):
                    recover(rows)
            with self.assertRaisesRegex(ValueError, "checksum"):
                recover([first, second], "wrong")

    def test_adjacent_results_external_reference_and_deck_coverage(self):
        tiers = ("weak", "mid", "strong")
        ratings = {n: {"rating": score, "low": score - 8, "high": score + 8}
                   for n, score in zip(tiers, (0, 240, 480), strict=True)}
        evidence = {"matchups": {}, "timeouts": {}, "decision_timings": {
            n: {"p95_us": 1000} for n in tiers}}
        decks = {}
        def record(name, opponent, wins):
            key = "/".join(sorted((name, opponent)))
            evidence["matchups"][key] = {"win": wins if name < opponent else 100 - wins,
                                         "loss": 100 - wins if name < opponent else wins}

        for low, high in zip(tiers, tiers[1:]):
            record(high, low, 80)
            decks[high + "/" + low] = {f"p{i:02}": {"score": 4, "games": 5} for i in range(1, 25)}
        for name, wins in zip(tiers, (9, 26, 51), strict=True):
            record(name, "moonlight_ppo_basic_128", wins)
        self.assertEqual(release_checks(S1, evidence, ratings, decks)["failed_checks"], [])
        record("strong", "mid", 90)
        for rating, accepted in ((399.99, False), (400, True), (444.07, True)):
            with self.subTest(strong_rating=rating):
                measured = {**ratings, "strong": {"rating": rating, "low": rating - 8, "high": rating + 8}}
                failures = release_checks(S1, evidence, measured, decks)["failed_checks"]
                self.assertEqual(failures, [] if accepted else ["S1 strong − weak is below the release minimum of 400"])
        record("strong", "moonlight_ppo_basic_128", 26)
        record("strong", "mid", 95)
        ratings["mid"]["high"] = ratings["strong"]["low"]
        evidence["timeouts"]["strong"] = 1
        evidence["decision_timings"]["strong"]["p95_us"] = 15000
        for i in range(1, 6):
            decks["strong/mid"][f"p{i:02}"]["score"] = 1
        failures = release_checks(S1, evidence, ratings, decks)["failed_checks"]
        for condition in ("75–90%", "intervals overlap", "19/24", "PPO", "timed out", "15 ms"):
            self.assertTrue(any(condition in error for error in failures), failures)

    def test_s2_duel_rate_boundaries(self):
        tiers = ("weak-duel", "mid-duel", "strong-duel")
        ratings = {name: {"rating": value, "low": value - 10, "high": value + 10}
                   for name, value in zip(tiers, (0, 260, 560), strict=True)}
        decks = {f"{high}/{low}": {i: {"score": 30, "games": 36} for i in range(5)}
                 for low, high in zip(tiers, tiers[1:])}
        evidence = {"timeouts": {}, "decision_timings": {
            name: {"p95_us": 14999} for name in (*tiers, "ppo-duel")}, "matchups": {}}

        def record(name, opponent, scored):
            first, second = sorted((name, opponent))
            evidence["matchups"][f"{first}/{second}"] = (
                {"win": scored, "loss": 180 - scored} if name == first else
                {"win": 180 - scored, "loss": scored})

        for name, wins in zip(tiers, (12, 48, 90), strict=True):
            record(name, "ppo-duel", wins)
        for low, high in zip(tiers, tiers[1:]):
            for wins in (134, 135, 155, 162, 163):
                with self.subTest(pair=(high, low), wins=wins):
                    record("mid-duel", "weak-duel", 144)
                    record("strong-duel", "mid-duel", 144)
                    record(high, low, wins)
                    failures = release_checks(S2, evidence, ratings, decks)["failed_checks"]
                    if 135 <= wins <= 162:
                        self.assertEqual(failures, [])
                    else:
                        self.assertEqual(len(failures), 1)
                        self.assertIn("outside 75–90%", failures[0])

    def test_six_anchor_release_requires_new_tiers_and_strong_zero(self):
        tiers = ("weak", "mid", "strong", "expert", "master")
        ratings = {name: {"rating": score, "low": score - 8, "high": score + 8}
                   for name, score in zip(tiers, (-480, -240, 0, 220, 440), strict=True)}
        ratings["strong"] = dict(rating=0, low=0, high=0)
        evidence = {"matchups": {}, "timeouts": {}, "bot_faults": {},
                    "decision_timings": {name: {"p95_us": 1000} for name in tiers}}
        decks = {}

        def record(a, b, wins):
            key = "/".join(sorted((a, b)))
            evidence["matchups"][key] = {"win": wins if a < b else 100 - wins,
                                         "loss": 100 - wins if a < b else wins}

        for low, high in zip(tiers, tiers[1:]):
            record(high, low, 80)
            decks[high + "/" + low] = {f"p{i:02}": {"score": 4, "games": 5} for i in range(1, 25)}
        for name, wins in zip(tiers, (3, 9, 26, 51, 76), strict=True):
            record(name, "moonlight_ppo_basic_128", wins)
        self.assertEqual(release_checks(S1, evidence, ratings, decks, expanded=True)["failed_checks"], [])
        record("master", "expert", 69)
        record("master", "moonlight_ppo_basic_128", 49)
        ratings["expert"]["high"] = ratings["master"]["low"]
        ratings["weak"]["rating"] = -360
        for row in decks["master/expert"].values():
            row["score"] = 2
        report = release_checks(S1, evidence, ratings, decks, expanded=True)
        self.assertEqual(report["failed_checks"], [])
        for text in ("master vs expert", "overlap", "0/24", "PPO", "mid − weak", "strong − weak"):
            self.assertTrue(any(text in issue for issue in report["difficulty_notes"]))
        decks["master/expert"].pop("p24")
        ratings["strong"]["low"] = -1
        evidence["bot_faults"]["master"] = 1
        evidence["decision_timings"]["expert"]["p95_us"] = 15000
        evidence["timeouts"]["expert"] = 1
        report = release_checks(S1, evidence, ratings, decks, expanded=True)
        self.assertEqual(report["against_ppo_exceptions"], ["expert/master"])
        for text in ("fixed at zero", "faults", "P95", "timed out", "23/24"):
            self.assertTrue(any(text in failure for failure in report["failed_checks"]))

    def test_p95_counts_every_step_on_both_seats_and_binds_the_sdk(self):
        def game(ns):
            return {"spec": {"bots": [{"official": "a", "track": "code"}, {"official": "b", "track": "model"}], "referee_sha256": "f",
                             "image": "image", "runtime": "docker", "engine_build": {}, "crforge_lock": {},
                             "limits": LIMITS, "seat_limits": [limits_for("code"), limits_for("model")],
                             "compiler": "gcc14"},
                    "metrics": [{"steps": len(xs), "ranked_decision_ns": xs} for xs in ns]}
        with TemporaryDirectory() as tmp:
            sdk = Path(tmp) / "cards.hpp"
            sdk.write_bytes(b"fixture")
            evidence = release_metrics([game(([1320] * 95, [3000])),
                                        game(([1_000_000] * 5, [4001]))], Path(tmp), [sdk])
            first = game(([1200], [3500]))
            for key, value, error in (
                    ("compiler", "gcc15", r"multiple C\+\+ compilers"),
                    ("local_runtime", {"kernel": "another-machine"}, "inconsistent referee, engine or runtime"),
                    ("limits", {**LIMITS, "match_s": 1}, "timing or resource limits"),
                    ("seat_limits", [limits_for("model")] * 2, "timing or resource limits")):
                second = deepcopy(first)
                second["spec"][key] = value
                with self.subTest(key=key), self.assertRaisesRegex(ValueError, error):
                    release_metrics([first, second], Path(tmp), [sdk])
        self.assertEqual(evidence["environment"]["limits"], LIMITS)
        self.assertEqual(evidence["environment"]["track_limits"]["code"], limits_for("code"))
        self.assertEqual(evidence["decision_timings"], {"a": {"steps": 100, "p95_us": 2},
                                                       "b": {"steps": 2, "p95_us": 5}})
        self.assertEqual(len(evidence["environment"]["sdk_files_sha256"]["cards.hpp"]), 64)
