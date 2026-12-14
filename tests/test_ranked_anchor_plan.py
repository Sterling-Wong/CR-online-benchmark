"""Verify official S2 calibration reaches the immutable online stage plan."""

from collections import Counter
from pathlib import Path
import unittest
from unittest.mock import patch

from referee import anchors, competition, packages
from referee.deckbuild import S1, S2
from referee.records import ROOT
from workspace import challenge

VERSION = {"author": "alice", "commit": "a" * 40, "slug": "alice__duel", "season": S2,
           "submission_path": "submissions/s2/alice__duel", "name": "Duel example",
           "method": "handwritten", "track": "code", "sha256": "f" * 64}


class RankedS2AnchorPlanTests(unittest.TestCase):
    def setUp(self):
        self.files = packages.directory(ROOT / "submissions/_example/s2/five-deck")
        base = packages.directory(ROOT / "submissions/_example/s1/code")
        lineup = "submissions/_example/s2/five-deck/decks.json"
        self.anchor_files = {**base, "decks.json": (ROOT / lineup).read_bytes()}
        self.calibrated = {
            "id": "fixture-duel", "package": "submissions/_example/s1/code", "lineup": lineup,
            "rating": 236.5, "sha256": packages.inspect(self.anchor_files)["sha256"],
        }
        self.config = {
            S1: {"anchors": [{"id": "weak", "rating": 0}, {"id": "mid", "rating": 195.0}], "salt": "test-s1"},
            S2: {"anchors": [self.calibrated, {"id": "unrated-duel", "rating": None, "lineup": lineup}],
                 "salt": "test-s2", "cross_season_ratings": {"weak": 0, "mid": 178.1}},
        }
        self.enterContext(patch.object(competition, "load_anchors", side_effect=self.config.__getitem__))
        def test_cross_season(config):
            return {row["id"]: {**row, "rating": config["cross_season_ratings"][row["id"]]}
                    for row in self.config[S1]["anchors"]}
        for module in (competition, challenge):
            self.enterContext(patch.object(module, "cross_season_anchors", side_effect=test_cross_season))
        self.enterContext(patch.object(competition.portal, "leaderboard", return_value={"s1": [], "s2": []}))
        self.enterContext(patch.object(packages, "pull_request", return_value=(self.files, VERSION.copy())))
        self.enterContext(patch.object(packages, "read_submission", return_value=(self.files, VERSION.copy())))

    def plan(self, stage):
        return competition.plan("b" * 40, VERSION["commit"], VERSION["author"], 1, stage, 42)

    def test_preview_uses_calibrated_duel_and_fills_remaining_slots_with_s1(self):
        with patch.object(competition.history, "stage_manifest", return_value=None):
            preview = self.plan("preview")
        games = preview["games"]
        self.assertEqual(Counter(row["category"] for row in games), {"gauntlet": 110, "duel": 10})
        duel = games[60:70]
        frozen = {"official": self.calibrated["id"], "sha256": self.calibrated["sha256"]}
        self.assertTrue(all(row["opponent_version"] == frozen and row["opponent_rating"] == 236.5 for row in duel))
        self.assertEqual({row["opponent"]: row["opponent_rating"] for row in games
                          if row["category"] == "gauntlet"}, {"weak": 0, "mid": 178.1})
        files, origin = competition.load_opponent("fixture-duel", S2, duel=True, frozen=frozen)
        self.assertEqual(files, self.anchor_files)
        self.assertEqual(origin, {"official": "fixture-duel"})
        with self.assertRaisesRegex(ValueError, "calibration changed after planning"):
            competition.load_opponent("fixture-duel", S2, duel=True, frozen={**frozen, "sha256": "0" * 64})
        with self.assertRaisesRegex(ValueError, "frozen assignment"):
            competition.load_opponent("fixture-duel", S2, duel=True, frozen={**frozen, "official": "other"})

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_merged_reuses_prior_assignments_and_matches_frozen_ratings(self):
        with patch.object(competition.history, "stage_manifest", return_value=None):
            preview = self.plan("preview")
        preview["games"] = [{**row, "match_id": f"{i:064x}"} for i, row in enumerate(preview["games"])]
        self.calibrated["rating"] = 297.4
        self.config[S2]["cross_season_ratings"]["mid"] = 180.0
        completed = {"status": "completed", "result": {"winner": 0}}
        with (patch.object(competition.history, "stage_manifest",
                           side_effect=lambda runtime, pr, head, stage: preview if stage == "preview" else None),
              patch.object(competition, "read_receipt", return_value=completed),
              patch.object(competition, "fixed_rating", return_value=105) as fit):
            merged = self.plan("merged")
        fit.assert_called_once()
        self.assertEqual(fit.call_args.args[1], {"weak": 0, "mid": 178.1, "fixture-duel": 236.5})
        self.assertEqual(merged["games"][:120], preview["games"])
        self.assertEqual(len(merged["games"]), 300)
        fresh = merged["games"][120:]
        self.assertTrue(all(row["category"] == "duel" for row in fresh))
        self.assertTrue(all(row["opponent"] == "fixture-duel" and row["opponent_rating"] == 297.4 and
                            row["opponent_version"]["sha256"] == self.calibrated["sha256"] for row in fresh))

    def test_only_full_practice_samples_replays(self):
        with (patch.object(challenge, "load_anchors", side_effect=self.config.__getitem__),
              patch.object(challenge, "anchor_opponent", return_value=({}, {})),
              patch.object(challenge, "evaluate_many", side_effect=lambda jobs, **kw: [j[3] for j in jobs]),
              patch.object(challenge, "report", return_value="")):
            for season, lengths in ((S1, (24, 144, 600)), (S2, (20, 120, 300))):
                for mode, length in zip(("fast", "pr", "full"), lengths, strict=True):
                    with self.subTest(season=season, mode=mode):
                        games, _ = challenge.challenge(self.files, {**VERSION, "season": season},
                                                       runtime=Path(), mode=mode)
                        self.assertEqual(len(games), length)
                        sampled = [i for i, game in enumerate(games) if game["replay_public"]]
                        self.assertEqual(sampled, list(range(0, length, 11 if mode == "full" else 1)))
                        self.assertEqual({games[i]["competition"]["challenger_seat"] for i in sampled}, {0, 1})
                        self.assertTrue(all(g["competition"]["practice_diagnostics"] for g in games))

    def test_practice_includes_cross_season_and_duel_games_on_one_scale(self):
        def evaluate(jobs, **_settings):
            return [job[3]["competition"] for job in jobs]

        with (patch.object(challenge, "load_anchors", side_effect=self.config.__getitem__),
              patch.object(challenge, "anchor_opponent", return_value=({}, {})),
              patch.object(challenge, "evaluate_many", side_effect=evaluate),
              patch.object(challenge, "report", return_value="") as report):
            games, _ = challenge.challenge(self.files, VERSION, runtime=Path())
        self.assertEqual(len(games), 120)
        ratings = report.call_args.args[1]
        self.assertEqual({row["opponent"]: ratings[row["opponent"]] for row in games},
                         {"weak": 0, "mid": 178.1, "fixture-duel": 236.5})

    def test_fast_mode_stratifies_across_all_real_anchors_and_slots(self):
        with (patch.object(challenge, "cross_season_anchors", wraps=anchors.cross_season_anchors),
              patch.object(challenge, "anchor_opponent", return_value=({}, {})),
              patch.object(challenge, "evaluate_many", side_effect=lambda jobs, **kw: [j[3]["competition"] for j in jobs]),
              patch.object(challenge, "report", return_value="")):
            s1_fast, _ = challenge.challenge(self.files, {**VERSION, "season": S1}, runtime=Path(), mode="fast")
            s1_pr, _ = challenge.challenge(self.files, {**VERSION, "season": S1}, runtime=Path(), mode="pr")
            s2_fast, _ = challenge.challenge(self.files, {**VERSION, "season": S2}, runtime=Path(), mode="fast")
            s2_pr, _ = challenge.challenge(self.files, {**VERSION, "season": S2}, runtime=Path(), mode="pr")

        # One mirror pair and one cross pair for each of the six S1 anchors.
        self.assertEqual(len(s1_fast), 24)
        names = {*anchors.S1_CPP_TIERS, anchors.S1_PPO}
        self.assertEqual(Counter(r["opponent"] for r in s1_fast), {name: 4 for name in names})
        self.assertEqual(Counter(r["opponent"] for r in s1_pr), {name: 24 for name in names})
        self.assertEqual({r["category"] for r in s1_fast}, {"mirror", "cross"})
        s1_decks = {r["deck_ids"][r["challenger_seat"]] for r in s1_fast}
        self.assertGreaterEqual(len(s1_decks), 18)
        self.assertTrue({r["schedule_id"] for r in s1_fast}.issubset({r["schedule_id"] for r in s1_pr}))

        # S2 fast: 20 games = 10 gauntlet + 10 duel, covering all 8 anchors and all 5 challenger lineup slots equally.
        self.assertEqual(Counter(r["category"] for r in s2_pr), {"gauntlet": 80, "duel": 40})
        self.assertEqual(len(s2_fast), 20)
        self.assertEqual(Counter(r["category"] for r in s2_fast), {"gauntlet": 10, "duel": 10})
        self.assertEqual(len({r["opponent"] for r in s2_fast}), 8)
        self.assertEqual(Counter(r["deck_ids"][r["challenger_seat"]] for r in s2_fast),
                         {slot: 4 for slot in range(5)})
        self.assertTrue({r["schedule_id"] for r in s2_fast}.issubset({r["schedule_id"] for r in s2_pr}))

    def test_s2_gauntlet_retains_the_original_four_anchors(self):
        s1 = anchors.load_anchors(S1)
        s2 = anchors.load_anchors(S2)
        self.assertEqual(s1["reference"], "strong")
        self.assertEqual(s2["reference"], "weak")
        cross = anchors.cross_season_anchors(s2)
        self.assertEqual(list(cross), ["weak", "mid", "strong", "moonlight_ppo_basic_128"])
        self.assertEqual([row["rating"] for row in cross.values()], [0.0, 185.0082, 358.7989, 538.4777])
        self.assertEqual([row["sha256"] for row in cross.values()],
                         [row["sha256"] for row in anchors.s1_legacy_anchors()["anchors"]])


class RankedS1AnchorPlanTests(unittest.TestCase):
    def test_prior_weak_basis_receipts_are_converted_without_mutation(self):
        rows = [{"opponent": "weak", "opponent_rating": 0},
                {"opponent": "mid", "opponent_rating": -237.1903, "rating_basis": anchors.S1_BASIS},
                {"opponent": "strong", "opponent_rating": 0, "rating_basis": anchors.S1_BASIS},
                {"opponent": "unrated", "opponent_rating": None}]
        converted = competition.assigned_ratings(rows, S1)
        self.assertAlmostEqual(converted["weak"], -444.07330442322854)
        self.assertEqual(converted["mid"], -237.1903)
        self.assertEqual(converted["strong"], 0)
        self.assertIsNone(converted["unrated"])
        self.assertEqual(rows[0], {"opponent": "weak", "opponent_rating": 0})

    def test_community_gatekeepers_retain_strong_and_ignore_unrated_projects(self):
        version = {**VERSION, "season": S1}
        peers = [{"version": {**version, "pr": i, "slug": f"alice__{i}", "commit": f"{i:040x}"},
                  "rating": i * 10} for i in range(1, 12)]
        peers[-1]["rating"] = None
        with (patch.object(competition.history, "stage_manifest", return_value=None),
              patch.object(packages, "pull_request", return_value=({}, version)),
              patch.object(competition.portal, "leaderboard", return_value={"s1": peers, "s2": []})):
            preview = competition.plan("b" * 40, VERSION["commit"], VERSION["author"], 1, "preview", 42)
        assignments = Counter(row["opponent"] for row in preview["games"])
        self.assertEqual(len(assignments), 6)
        self.assertEqual(assignments["strong"], 24)
        self.assertNotIn(competition.opponent_key(peers[-1]["version"]), assignments)
        self.assertEqual({row["opponent_rating"] for row in preview["games"] if row["opponent"] == "strong"}, {0})


if __name__ == "__main__":
    unittest.main()
