"""Exercise the opening roster through community plans and history."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import competition, finals, history, packages, records, s1_opening
from referee.deckbuild import S1, S2


BOT_SHA = "b" * 64
VERSION = {"author": "Alice", "commit": "a" * 40, "slug": "Alice__entry", "season": S1,
           "name": "Community entry", "method": "handwritten", "track": "code", "sha256": "c" * 64}


def standings(count):
    return [{"rank": i + 1, "rating": i * 10,
             "version": {"event_entrant": f"model-{i}", "author": "S1", "name": f"Model {i}",
                         "sha256": BOT_SHA, "season": S1, "track": "code"}}
            for i in range(count)]


class OpeningOpponentTests(unittest.TestCase):
    def test_community_plan_keeps_existing_threshold_and_freezes_entrant_identity(self):
        with (patch.object(competition.history, "stage_manifest", return_value=None),
              patch.object(competition.packages, "pull_request", return_value=({}, VERSION.copy())),
              patch.object(competition.portal, "leaderboard") as board):
            for size, expected_count in ((9, 0), (10, 120)):
                with self.subTest(size=size):
                    board.return_value = {"s1": standings(size), "s2": []}
                    plan = competition.plan("d" * 40, VERSION["commit"], VERSION["author"], 1, "preview", 42)
                    rows = [game for game in plan["games"] if game["opponent"].startswith("entrant:")]
                    self.assertEqual(len(plan["games"]), 144)
                    self.assertEqual(len(rows), expected_count)
                    for row in rows:
                        self.assertEqual(row["opponent_version"],
                                         {"event_entrant": row["opponent"].split(":", 1)[1], "sha256": BOT_SHA})
                        self.assertIsNotNone(row["opponent_rating"])

    def test_only_s1_accepts_a_frozen_entrant_and_loads_its_package(self):
        files = packages.directory(records.ROOT / "submissions/_example/s1/code")
        frozen = {"event_entrant": "model-1", "sha256": packages.inspect(files)["sha256"]}
        loaded = files, {"event_entrant": "model-1"}
        with TemporaryDirectory() as tmp, patch.object(s1_opening, "OPENING", Path(tmp)):
            packages.materialize(files, Path(tmp) / "entrants" / "model-1")
            self.assertEqual(competition.load_opponent("entrant:model-1", S1, duel=False, frozen=frozen), loaded)
            for season, duel, version in ((S2, False, frozen), (S1, True, frozen), (S1, False, None),
                                          (S1, False, {"event_entrant": "model-1", "sha256": "bad"}),
                                          (S1, False, {**frozen, "event_entrant": "model-2"})):
                with self.assertRaisesRegex(ValueError, "frozen assignment"):
                    competition.load_opponent("entrant:model-1", season, duel=duel, frozen=version)
            with self.assertRaisesRegex(ValueError, "frozen version"):
                competition.load_opponent("entrant:model-1", S1, duel=False, frozen={**frozen, "sha256": BOT_SHA})

    def test_ranked_receipt_binds_opening_opponent_and_pr_challenger(self):
        version = {**VERSION, "pr": 1, "status": "completed"}
        challenger = {key: value for key, value in version.items() if key in history.PUBLIC_BOT}
        frozen = {"event_entrant": "model-1", "sha256": BOT_SHA}
        opponent = {**frozen, "track": "code"}
        game = {"challenger_seat": 1, "opponent": "entrant:model-1", "opponent_version": frozen,
                "deck_ids": ["p01", "p02"], "seed": 61001}
        spec = {"runtime": "docker", "season": S1, "competition": game, "deck_ids": game["deck_ids"],
                "seed": game["seed"], "replay_public": False}
        outcome = {"status": "completed", "result": {"winner": 1, "tick": 10}}
        with TemporaryDirectory() as tmp:
            def read(spec_case, game_case):
                receipt = records.seal(spec_case, outcome)
                path = Path(tmp) / receipt["match_id"] / "receipt.json"
                records.write(path, receipt)
                return history._receipt(path, version, game=game_case)

            read({**spec, "bots": [opponent, challenger]}, game)
            for bots in ([{**opponent, "event_entrant": "model-2"}, challenger],
                         [{**opponent, "sha256": "d" * 64}, challenger],
                         [{**opponent, "pr": 2}, challenger],
                         [opponent, {**challenger, "event_entrant": "model-1"}]):
                with self.assertRaises(ValueError):
                    read({**spec, "bots": bots}, game)
            with self.assertRaisesRegex(ValueError, "frozen assignment"):
                read({**spec, "season": S2, "bots": [opponent, challenger]}, game)

    def test_finals_distinguishes_entrants_even_when_works_have_identical_bytes(self):
        with patch("referee.portal.leaderboard", return_value={"s1": standings(8), "s2": []}):
            plan = finals.make_plan(Path(), S1, "test-opening-final")
        self.assertEqual(len(plan["games"]), 4032)
        self.assertEqual(finals._draw_identity(plan["roster"][0]), f"entrant:model-0@{BOT_SHA}")
        self.assertNotEqual(finals._draw_identity(plan["roster"][0]), finals._draw_identity(plan["roster"][1]))
        row = plan["games"][0]
        self.assertEqual(row["opponent"], "entrant:model-1")
        spec = {"competition": {**row, "event_plan": plan["plan_id"]},
                "bots": [plan["roster"][i] for i in row["players"]],
                "season": S1, "seed": row["seed"], "replay_public": row["selected_replay"]}
        outcome = {"status": "completed", "result": {"winner": 1, "tick": 10}}
        with TemporaryDirectory() as tmp:
            runtime = Path(tmp)
            receipt = records.seal(spec, outcome)
            records.write(runtime / "matches" / receipt["match_id"] / "receipt.json", receipt)
            self.assertEqual(finals._completed(plan, runtime), {row["schedule_id"]: receipt})
            spec["bots"][0] = {**spec["bots"][0], "event_entrant": "other"}
            forged = records.seal(spec, outcome)
            records.write(runtime / "matches" / forged["match_id"] / "receipt.json", forged)
            with self.assertRaisesRegex(ValueError, "frozen entrant version"):
                finals._completed(plan, runtime)
