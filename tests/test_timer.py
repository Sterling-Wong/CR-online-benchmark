"""Unit tests for the timed benchmark helper workspace/timer.py."""
import io
import json
from contextlib import redirect_stderr, redirect_stdout
from gzip import compress
from pathlib import Path
from shutil import copytree
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import packages
from referee.deckbuild import S1
from workspace import challenge, check, timer

ROOT = Path(__file__).resolve().parents[1]


class TimerTests(unittest.TestCase):
    def setUp(self):
        self.tmp = TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()
        self.runtime = self.root / ".runtime"
        self.package = self.root / "submissions/s1/alice__first"

    def _create_code_pkg(self, code="// v1\nint main() { return 0; }\n"):
        self.package.mkdir(parents=True, exist_ok=True)
        (self.package / "bot.cpp").write_text(code, encoding="utf-8")
        (self.package / "meta.json").write_text(json.dumps({
            "track": "code",
            "name": "first",
            "entrypoint": "bot.cpp",
            "method": "ai",
            "model": "TestModel",
            "tool": "TestCLI",
            "license": "Apache-2.0",
        }), encoding="utf-8")

    def test_full_lifecycle_pause_hooks_and_finish_exports(self):
        # Start before package directory even exists
        state, sdir = timer.start_session(
            "submissions/s1/alice__first",
            budget_minutes=60,
            root=self.root,
            runtime=self.runtime,
            now=1000.0,
        )
        self.assertEqual(state["track"], "code")
        self.assertEqual(state["budget_seconds"], 3600)

        # Create package and record a manual mark + snapshot
        self._create_code_pkg()
        _, _, mark_event, _ = timer.mark_session(
            "初版原型",
            root=self.root,
            runtime=self.runtime,
            now=1600.0,
        )
        self.assertEqual(mark_event["elapsed_seconds"], 600.0)
        self.assertEqual(mark_event["entry_lines"], 2)
        self.assertIn("snapshot", mark_event)
        self.assertTrue((sdir / mark_event["snapshot"] / "bot.cpp").is_file())

        # Pause for 300s (e.g. API rate limit), then resume
        timer.pause_session(reason="api_rate_limit", root=self.root, runtime=self.runtime, now=2200.0)
        # Hook during pause should be ignored
        self.assertIsNone(timer.record_hook(self.package, "smoke", root=self.root, runtime=self.runtime, now=2300.0))
        timer.resume_session(root=self.root, runtime=self.runtime, now=2500.0)

        # Status check at active=1200+600=1800s (30m remaining -> <=30m phase hint)
        _, _, timing, hint = timer.status_session(root=self.root, runtime=self.runtime, now=3100.0)
        self.assertEqual(timing["active_seconds"], 1800.0)
        self.assertEqual(timing["paused_seconds"], 300.0)
        self.assertEqual(timing["remaining_seconds"], 1800.0)
        self.assertIn("最后 30 分钟", hint)

        # Modify code and trigger automatic challenge hook
        self._create_code_pkg("// v2\n// defense\nint main() { return 0; }\n")
        notice = timer.record_hook(
            self.package,
            "challenge_fast",
            note="本地 fast 测强（24 局）",
            metrics={"mode": "fast", "matches": 24, "bt_estimate": 245.5, "faults": 0},
            root=self.root,
            runtime=self.runtime,
            now=4000.0,
        )
        self.assertIsNotNone(notice)
        self.assertIn("challenge_fast", notice)
        self.assertIn("快照", notice)

        # Finish at active=3900s (300s overtime)
        _, _, final_timing, timeline_path, conditions_path = timer.finish_session(
            note="完成最终提交",
            root=self.root,
            runtime=self.runtime,
            now=5200.0,
        )
        self.assertEqual(final_timing["active_seconds"], 3900.0)
        self.assertEqual(final_timing["wall_seconds"], 4200.0)
        self.assertEqual(final_timing["paused_seconds"], 300.0)
        self.assertEqual(final_timing["overtime_seconds"], 300.0)
        self.assertTrue(timeline_path.is_file())
        self.assertTrue(conditions_path.is_file())

        timeline = json.loads(timeline_path.read_text(encoding="utf-8"))
        self.assertEqual(timeline["schema"], timer.SCHEMA)
        self.assertNotIn("referee_package_sha256", timeline)
        self.assertEqual(len(timeline["pauses"]), 1)
        self.assertEqual(timeline["pauses"][0]["reason"], "api_rate_limit")
        kinds = [e["kind"] for e in timeline["events"]]
        self.assertEqual(kinds, ["start", "mark", "pause", "resume", "check", "challenge_fast", "finish"])

        draft = conditions_path.read_text(encoding="utf-8")
        self.assertIn("+245.5", draft)
        self.assertIn("api_rate_limit", draft)
        self.assertIn("TestModel", draft)

    def test_default_budget_infers_model_track_and_protects_existing_session(self):
        self.package.mkdir(parents=True, exist_ok=True)
        (self.package / "meta.json").write_text(json.dumps({"track": "model"}), encoding="utf-8")
        state, _ = timer.start_session(self.package, root=self.root, runtime=self.runtime, now=100.0)
        self.assertEqual(state["track"], "model")
        self.assertEqual(state["budget_minutes"], 480)
        with self.assertRaises(ValueError):
            timer.start_session(self.package, root=self.root, runtime=self.runtime, now=120.0)
        restarted, _ = timer.start_session(self.package, budget_minutes=120, force=True, root=self.root,
                                           runtime=self.runtime, now=120.0)
        self.assertEqual(restarted["budget_minutes"], 120)

    def test_cli_check_alias_and_json_output(self):
        self._create_code_pkg()
        stdout = io.StringIO()
        with patch.object(timer, "ROOT", self.root), patch.object(timer, "RUNTIME", self.runtime):
            with redirect_stdout(stdout):
                self.assertEqual(timer.main(["start", str(self.package), "--budget", "90", "--participant"]), 0)
            _, _, state = timer._resolve_session(self.package)
            self.assertTrue(state["participant"])
            stdout.truncate(0)
            stdout.seek(0)
            with redirect_stdout(stdout):
                self.assertEqual(timer.main(["check", "--json"]), 0)
            payload = json.loads(stdout.getvalue())
            self.assertEqual(payload["package"], "submissions/s1/alice__first")
            self.assertEqual(payload["budget_seconds"], 5400)
            self.assertEqual(payload["status"], "running")

    def test_check_smoke_hook_writes_notice_to_stderr_and_records_event(self):
        pkg = self.root / "submissions/s1/Alice__first"
        copytree(ROOT / "workspace/templates/onnx", pkg)
        copytree(ROOT / "bots/weak", self.root / "bots/weak")
        timer.start_session(pkg, budget_minutes=120, root=self.root, runtime=self.runtime, now=500.0)
        stdout = io.StringIO()
        stderr = io.StringIO()
        with (
            patch.object(check, "ROOT", self.root),
            patch.object(timer, "ROOT", self.root),
            patch.object(timer, "RUNTIME", self.runtime),
            patch.object(check, "evaluate_many", return_value=[{"match_id": "m1", "status": "completed"}] * 4),
            redirect_stdout(stdout),
            redirect_stderr(stderr),
        ):
            self.assertEqual(check.main([str(pkg), "--smoke", "--local"]), 0)
        self.assertIn("[timer]", stderr.getvalue())
        self.assertIn("smoke", stderr.getvalue())
        _, _, state = timer._resolve_session(pkg, root=self.root, runtime=self.runtime)
        self.assertEqual(state["events"][-1]["kind"], "smoke")
        self.assertTrue(state["events"][-1]["metrics"]["passed"])

    def test_participant_finish_checks_materials_and_exports_referee_digest(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        started, session = timer.start_session(
            self.package, participant=True, root=self.root, runtime=self.runtime, now=100.0,
        )

        def finish():
            return timer.finish_session(self.package, root=self.root, runtime=self.runtime, now=200.0)

        with self.assertRaisesRegex(ValueError, "DEVLOG.md"):
            finish()
        (session / "DEVLOG.md").write_text("开发记录", encoding="utf-8")
        (session / "POSTMORTEM.md").touch()
        with self.assertRaisesRegex(ValueError, "POSTMORTEM.md"):
            finish()
        (session / "POSTMORTEM.md").write_text("复盘", encoding="utf-8")
        highlights = session / "highlights"
        highlights.mkdir()
        (highlights / "win.json.gz").write_bytes(compress(b"{}"))
        (highlights / "loss.json.gz").touch()
        with self.assertRaisesRegex(ValueError, "highlights"):
            finish()
        (highlights / "loss.json.gz").write_bytes(compress(b"{}"))

        for name, reported in (("DEVLOG.md", "DEVLOG.md"), ("notes/POSTMORTEM.md", "POSTMORTEM.md"),
                               ("highlights/replay.json.gz", "highlights")):
            with self.subTest(misplaced=name):
                misplaced = self.package / name
                misplaced.parent.mkdir(parents=True, exist_ok=True)
                misplaced.write_bytes(compress(b"{}") if name.endswith(".gz") else b"misplaced")
                try:
                    with self.assertRaisesRegex(ValueError, f"作品包内有横评素材.*{reported}"):
                        finish()
                finally:
                    misplaced.unlink()
                    if misplaced.parent != self.package:
                        misplaced.parent.rmdir()
        self.assertEqual(timer._resolve_session(self.package, root=self.root, runtime=self.runtime)[2], started)
        self.assertFalse((session / "timeline.json").exists())

        _, _, _, timeline_path, conditions_path = finish()
        timeline = json.loads(timeline_path.read_text(encoding="utf-8"))
        expected = packages.inspect(packages.directory(self.package), require_profile=True, season=S1)["sha256"]
        self.assertEqual(timeline["referee_package_sha256"], expected)
        self.assertEqual(timeline["final_package_sha256"], started["events"][0]["package_sha256"])
        self.assertIn(expected, conditions_path.read_text(encoding="utf-8"))

    def test_participant_pause_notice_is_printed_before_smoke_and_challenge(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        stderr = io.StringIO()
        with (
            patch.object(check, "ROOT", self.root),
            patch.object(challenge, "ROOT", self.root),
            patch.object(timer, "RUNTIME", self.runtime),
            patch.object(check, "anchor_opponent", return_value=({}, {})),
            redirect_stdout(io.StringIO()),
            redirect_stderr(stderr),
        ):
            for participant in (None, False, True):
                if participant is not None:
                    timer.start_session(self.package, participant=participant, force=True,
                                        root=self.root, runtime=self.runtime, now=100.0)
                    timer.pause_session(self.package, root=self.root, runtime=self.runtime, now=110.0)
                for module, runner, args, result in (
                    (check, "evaluate_many", ["--smoke"], []),
                    (challenge, "challenge", ["--output", str(self.runtime / "practice")], ([], "")),
                ):
                    with self.subTest(participant=participant, command=runner):
                        stderr.seek(0)
                        stderr.truncate(0)

                        def evaluate(*_args, **_kwargs):
                            self.assertEqual("timer.py resume" in stderr.getvalue(), participant is True)
                            return result

                        with patch.object(module, runner, side_effect=evaluate) as evaluation:
                            self.assertEqual(module.main([str(self.package), *args]), 0)
                        evaluation.assert_called_once()


if __name__ == "__main__":
    unittest.main()
