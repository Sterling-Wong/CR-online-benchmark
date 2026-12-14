"""Freeze season finalists and render symmetric duel matrices."""
from collections import Counter, defaultdict
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import finals, finals_archive, records
from referee.deckbuild import S1, S2


def standings(size):
    return [
        {"version": dict(pr=i, commit=f"{i:040x}", author=f"author{i}", slug=f"author{i}__entry",
                         sha256=f"{i:064x}", name=f"Entrant <{i}>", track="code"),
         "rank": i}
        for i in range(1, size + 1)
    ]


class FinalsTests(unittest.TestCase):
    def test_closed_season_cannot_start_or_resume_finals(self):
        with self.assertRaisesRegex(ValueError, "S2 暂未开放"):
            finals.make_plan(Path(), S2, "closed")
        with self.assertRaisesRegex(ValueError, "S2 暂未开放"):
            finals.run({"season": S2, "status": "scheduled"}, Path())

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_frozen_top_cutoff_and_complete_duel_schedule(self):
        with patch("referee.portal.leaderboard", return_value={"s1": standings(10), "s2": standings(14)}):
            s1 = finals.make_plan(Path(), S1, "2026-12")
            s2 = finals.make_plan(Path(), S2, "2026-12")
            self.assertEqual(finals.make_plan(Path(), S2, "2026-12"), s2)
        self.assertEqual((len(s1["roster"]), len(s1["games"])), (8, 4032))
        self.assertEqual((len(s2["roster"]), len(s2["games"])), (12, 660))
        self.assertEqual(s2["roster"][-1]["pr"], 12)
        self.assertEqual(len({g["schedule_id"] for g in s2["games"]}), 660)
        counts = Counter(g["series"] for g in s2["games"])
        self.assertEqual(len(counts), 66)
        self.assertEqual(set(counts.values()), {10})
        matches = defaultdict(list)
        for game in s2["games"]:
            matches[game["series"]].append(game)
        for games in matches.values():
            self.assertEqual(sorted(game["deck_ids"][0] for game in games), [i for i in range(5) for _ in range(2)])
            for first, second in zip(games[::2], games[1::2], strict=True):
                self.assertEqual(first["seed"], second["seed"])
                self.assertEqual(first["deck_ids"], list(reversed(second["deck_ids"])))
                self.assertEqual(first["players"], list(reversed(second["players"])))

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_short_roster_skips_and_completed_subset_renders_matrix(self):
        with TemporaryDirectory() as folder, patch(
            "referee.portal.leaderboard", return_value={"s1": standings(7), "s2": standings(12)}
        ):
            root = Path(folder)
            skipped = finals.make_plan(root, S1, "2026-12")
            self.assertEqual(skipped["status"], "skipped")
            self.assertIn("7 ranked entrants", skipped["reason"])
            finals.publish(skipped, root, root / "skipped")
            self.assertIn("7 ranked entrants", (root / "skipped/index.html").read_text())

            plan = finals.make_plan(root, S2, "2026-12")
            plan["games"] = [{**row, "selected_replay": False} for row in plan["games"][:2]]
            del plan["plan_id"]
            plan["plan_id"] = records.digest(plan)
            for row in plan["games"]:
                game = {**row, "event_plan": plan["plan_id"]}
                spec = {"competition": game, "bots": [plan["roster"][i] for i in row["players"]],
                        "season": plan["season"], "seed": game["seed"], "replay_public": False}
                result = {"status": "completed", "result": {"winner": row["challenger_seat"], "tick": 42}}
                receipt = records.seal(spec, result)
                records.write(root / "matches" / receipt["match_id"] / "receipt.json", receipt)
            finals.publish(plan, root, root / "public")
            matrix = json.loads((root / "public/matrix.json").read_bytes())["matrix"]
            self.assertEqual(matrix[0][1], [2, 0, 0])
            self.assertEqual(matrix[1][0], [0, 2, 0])
            self.assertIn("Entrant &lt;1&gt;", (root / "public/index.html").read_text())
            records.write(root / "plan.json", plan)
            bundle = root / f"{S2}-2026-12.zip"
            finals_archive.pack(root / "plan.json", root, bundle)
            site = root / "pages/finals"
            finals_archive.restore(bundle, site)
            finals_archive.index(site)
            self.assertIn(f'{S2}/2026-12/index.html', (site / "index.html").read_text())
            self.assertEqual((site / S2 / "2026-12/matrix.json").read_bytes(),
                             (root / "public/matrix.json").read_bytes())
