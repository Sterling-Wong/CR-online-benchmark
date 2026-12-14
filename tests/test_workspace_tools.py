"""Unit tests for workspace/play.py and workspace/arena.py helpers."""
import io
import json
import os
from contextlib import redirect_stdout
from pathlib import Path
from shutil import copytree
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee.deckbuild import S1, S2
from workspace import arena, baselines, doctor, play

ROOT = Path(__file__).resolve().parents[1]


class PlayAndArenaTests(unittest.TestCase):
    def setUp(self):
        tmp = self.enterContext(TemporaryDirectory())
        self.tmp = Path(tmp)

    def test_participant_requires_private_temp_and_no_bytecode(self):
        folder = self.tmp / ".runtime/tmp"
        folder.mkdir(parents=True)
        env = {key: str(folder) for key in ("TMPDIR", "TMP", "TEMP")}
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        with (patch.object(doctor, "ROOT", self.tmp), patch.dict(os.environ, env),
              patch.object(doctor.sys, "dont_write_bytecode", True),
              patch("tempfile.gettempdir", return_value=str(folder)),
              patch("os.access", return_value=False) as access):
            self.assertTrue(doctor.participant_ready())
            for key in env:
                with self.subTest(key=key), patch.dict(os.environ, {key: ""}):
                    self.assertFalse(doctor.participant_ready())
            access.return_value = True
            self.assertFalse(doctor.participant_ready())
            access.return_value = False
            folder.rmdir()
            folder.symlink_to(self.tmp, target_is_directory=True)
            self.assertFalse(doctor.participant_ready())

    def test_all_official_cpp_baselines_use_their_own_package(self):
        with (patch.object(baselines, "compiler_identity", return_value="fixture"),
              patch.object(baselines, "compile_bot") as build):
            for level in ("weak", "mid", "strong", "expert", "master"):
                with baselines.compiled_baseline(level, local=True):
                    self.assertEqual(build.call_args.args[0], ROOT / "bots" / level)
            with self.assertRaisesRegex(ValueError, "unknown official baseline"):
                with baselines.compiled_baseline("ppo", local=True):
                    self.fail("PPO is not a C++ baseline")

    def test_play_summary_and_no_publish_skips_site_rebuild(self):
        receipt = {
            "match_id": "a" * 64,
            "status": "completed",
            "result": {"winner": 0, "crowns": [2, 1], "tick": 3601, "finish": "terminal"},
            "metrics": [
                {"decision_percentiles_ns": {"p95": 1_200_000}, "timeouts": 0},
                {"decision_percentiles_ns": {"p95": 900_000}, "timeouts": 1},
            ],
            "replay": {"schema": "cr-benchmark.replay.v1", "sha256": "b" * 64},
        }
        out = io.StringIO()
        with (
            patch.object(play, "evaluate", return_value=receipt) as evaluate,
            patch.object(play, "publish_site") as publish,
            redirect_stdout(out),
        ):
            rc = play.main(["--local", "--no-publish", "--summary", "--output", str(self.tmp)])
        self.assertEqual(rc, 0)
        publish.assert_not_called()
        self.assertEqual(evaluate.call_args.kwargs["runtime"], self.tmp)
        text = out.getvalue()
        self.assertIn("A 胜（皇冠 A 2–1 B，tick 3601）", text)
        self.assertIn("A P95 1.20ms（超时 0）", text)
        self.assertIn(str(self.tmp / "matches" / ("a" * 64) / "replay.json.gz"), text)

    def test_arena_builds_symmetric_s1_and_s2_jobs_and_summarizes(self):
        pkg_a = self.tmp / "v_new"
        pkg_b = self.tmp / "v_old"
        copytree(ROOT / "submissions/_example/s1/code", pkg_a)
        copytree(ROOT / "submissions/_example/s1/code", pkg_b)

        player, _ = arena._load_package(pkg_a)
        opp_label, opp = arena._resolve_opponent(str(pkg_b), S1)
        self.assertEqual(opp_label, "v_old")
        jobs = arena.build_jobs(player, [(opp_label, opp)], season=S1, pairs=3, mirror=True, seed_start=21000)
        self.assertEqual(len(jobs), 6)
        for first, second in zip(jobs[::2], jobs[1::2]):
            self.assertEqual(first[1][0], first[1][1])
            self.assertEqual(first[1], second[1])
            self.assertEqual(first[2], second[2])
            self.assertEqual((first[3]["competition"]["challenger_seat"], second[3]["competition"]["challenger_seat"]), (0, 1))

        # S2 swaps seats while keeping each bot's own lineup slot.
        s2_a = self.tmp / "s2_new"
        s2_b = self.tmp / "s2_old"
        copytree(ROOT / "submissions/_example/s2/five-deck", s2_a)
        copytree(ROOT / "submissions/_example/s2/five-deck", s2_b)
        p2, _ = arena._load_package(s2_a, season=S2)
        o2_label, o2 = arena._resolve_opponent(str(s2_b), S2)
        s2_jobs = arena.build_jobs(p2, [(o2_label, o2)], season=S2, pairs=2)
        self.assertEqual(len(s2_jobs), 4)
        for first, second in zip(s2_jobs[::2], s2_jobs[1::2]):
            self.assertEqual(first[1], second[1][::-1])
            self.assertNotEqual(first[1][0], first[1][1])

        # Verify summary markdown & loss replay paths.
        out_dir = self.tmp / "out"
        r0 = out_dir / "matches" / "m0" / "replay.json.gz"
        r1 = out_dir / "matches" / "m1" / "replay.json.gz"
        for p in (r0, r1):
            p.parent.mkdir(parents=True)
            p.touch()
        receipts = [
            {
                "match_id": "m0", "sha256": "0" * 64, "status": "completed",
                "spec": {"competition": {"opponent": "v_old", "challenger_seat": 0, "deck_ids": ["p01", "p01"]}},
                "result": {"winner": 0, "crowns": [2, 1]},
                "metrics": [
                    {"timeouts": 0, "decision_percentiles_ns": {"p95": 1_000_000},
                     "practice": {"decisions": 10, "at_elixir_cap": 1, "unused_ability_steps": 2}},
                    {},
                ],
            },
            {
                "match_id": "m1", "sha256": "1" * 64, "status": "completed",
                "spec": {"competition": {"opponent": "v_old", "challenger_seat": 1, "deck_ids": ["p01", "p01"]}},
                "result": {"winner": 0, "crowns": [3, 0]},
                "metrics": [
                    {},
                    {"timeouts": 0, "decision_percentiles_ns": {"p95": 2_000_000},
                     "practice": {"decisions": 10, "at_elixir_cap": 3, "unused_ability_steps": 1}},
                ],
            },
        ]
        md, faults = arena.summarize(receipts, out_dir, challenger_label="v_new", season=S1)
        self.assertEqual(faults, 0)
        self.assertIn("胜 **1** / 平 **0** / 负 **1**", md)
        self.assertIn("净皇冠 **-2**", md)
        self.assertIn("满 10 费占比 **20.0%**（4/20）", md)
        self.assertIn(str(r1), md)
        self.assertNotIn(str(r0), md)

    def test_default_arena_output_tracks_both_package_versions(self):
        player, opponent = self.tmp / "player", self.tmp / "opponent"
        for path in (player, opponent):
            copytree(ROOT / "submissions/_example/s1/code", path)
        with (patch.object(arena, "RUNTIME", self.tmp),
              patch.object(arena, "evaluate_many", return_value=[]) as evaluate,
              redirect_stdout(io.StringIO())):
            def run():
                arena.main([str(player), "--opponent", str(opponent)])
                return evaluate.call_args.kwargs["runtime"]

            original = run()
            self.assertEqual(run(), original)
            (player / "bot.cpp").write_text("// new player")
            second = run()
            (opponent / "bot.cpp").write_text("// new opponent")
            self.assertEqual(len({original, second, run()}), 3)

    def test_arena_cli_end_to_end_with_mock_evaluator(self):
        pkg = self.tmp / "mybot"
        copytree(ROOT / "submissions/_example/s1/code", pkg)
        out_dir = self.tmp / "arena-out"

        def fake_eval(jobs, **_kw):
            return [
                {
                    "match_id": f"id{i}", "sha256": f"{i:064x}", "status": "completed",
                    "spec": {"competition": job[3]["competition"]},
                    "result": {"winner": job[3]["competition"]["challenger_seat"], "crowns": [1, 0]},
                    "metrics": [{"timeouts": 0, "decision_percentiles_ns": {"p95": 500_000}}] * 2,
                }
                for i, job in enumerate(jobs)
            ]

        buf = io.StringIO()
        with patch.object(arena, "evaluate_many", side_effect=fake_eval), redirect_stdout(buf):
            rc = arena.main([str(pkg), "--opponent", "mid", "strong", "--pairs", "2", "--output", str(out_dir)])
        self.assertEqual(rc, 0)
        self.assertTrue((out_dir / "summary.md").is_file())
        self.assertEqual(len(json.loads((out_dir / "match-ids.json").read_bytes())), 8)
        self.assertIn("| mid | 4 | 0 | 0 |", buf.getvalue())
        self.assertIn("| strong | 4 | 0 | 0 |", buf.getvalue())


if __name__ == "__main__":
    unittest.main()
