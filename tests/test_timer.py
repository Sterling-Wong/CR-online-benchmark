"""Unit tests for the timed benchmark helper workspace/timer.py."""
import io
import json
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from gzip import compress
from pathlib import Path
from shutil import copytree
from tempfile import TemporaryDirectory
from threading import Event
import unittest
from unittest.mock import patch

from referee import packages, replay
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

    def _record_acceptance(self, kind, *, sha=None, start=120, end=130, passed=True):
        metrics = {"passed": passed, "matches": 4} if kind == "smoke" else {
            "mode": "pr", "matches": 144, "faults": 0 if passed else 1,
        }
        return timer.record_hook(self.package, kind, metrics=metrics, root=self.root, runtime=self.runtime,
                                 referee_package_sha256=sha or self._referee_sha(), started_epoch=start, now=end)

    def _referee_sha(self):
        return packages.inspect(packages.directory(self.package), require_profile=True, season=S1)["sha256"]

    def _highlight(self, path, match, *, winner=0):
        crowns = [1, 0] if winner == 0 else [0, 1] if winner == 1 else [0, 0]
        data = {"schema": replay.SCHEMA, "match_id": f"{match:064x}", "events": [],
                "board": {"cols": 18, "rows": 32, "units_per_cell": 1000},
                "result": {"winner": winner, "tick": 5, "crowns": crowns, "finish": "terminal"},
                "frames": [{"tick": tick, "elapsed_ms": tick * 50, "crowns": count, "entities": [], "towers": []}
                           for tick, count in ((0, [0, 0]), (5, crowns))]}
        path.write_bytes(compress(json.dumps(data).encode()))

    def _write_materials(self, session):
        (session / "DEVLOG.md").write_text("开发记录", encoding="utf-8")
        (session / "POSTMORTEM.md").write_text("复盘", encoding="utf-8")
        highlights = session / "highlights"
        highlights.mkdir()
        for match in (1, 2):
            self._highlight(highlights / f"win-{match}.json.gz", match)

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

        # Status check at active=1200+600=1800s
        _, _, timing, hint = timer.status_session(root=self.root, runtime=self.runtime, now=3100.0)
        self.assertEqual(timing["active_seconds"], 1800.0)
        self.assertEqual(timing["paused_seconds"], 300.0)
        self.assertEqual(timing["remaining_seconds"], 1800.0)
        self.assertEqual(hint, "计时中。")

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

    def test_check_waits_for_in_progress_hook_before_appending(self):
        self._create_code_pkg()
        settings = {"root": self.root, "runtime": self.runtime}
        timer.start_session(self.package, now=100, **settings)
        hook_entered = Event()
        check_waiting = Event()
        release_hook = Event()
        original_append = timer._append_event
        original_lock = timer.lock

        def append_event(state, session, kind, **kwargs):
            if kind == "challenge_fast":
                hook_entered.set()
                if not release_hook.wait(timeout=5):
                    raise TimeoutError("test could not release challenge hook")
            return original_append(state, session, kind, **kwargs)

        @contextmanager
        def observe_lock(session):
            if hook_entered.is_set():
                check_waiting.set()
            with original_lock(session):
                yield

        with (patch.object(timer, "_append_event", side_effect=append_event),
              patch.object(timer, "lock", observe_lock), ThreadPoolExecutor(2) as pool):
            hook = pool.submit(timer.record_hook, self.package, "challenge_fast", now=120, **settings)
            try:
                self.assertTrue(hook_entered.wait(timeout=5))
                check = pool.submit(timer.status_session, self.package, now=130, **settings)
                self.assertTrue(check_waiting.wait(timeout=5))
                self.assertFalse(check.done())
            finally:
                release_hook.set()
            self.assertIn("challenge_fast", hook.result(timeout=5))
            check.result(timeout=5)

        state, _, _, _ = timer.status_session(self.package, now=140, log_check=False, **settings)
        self.assertEqual([event["kind"] for event in state["events"]], ["start", "challenge_fast", "check"])
        self.assertEqual([event["index"] for event in state["events"]], [1, 2, 3])

    def test_snapshot_includes_large_legal_source_and_warns_on_oversize_file(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        source = self.package / "bot.cpp"
        with source.open("a", encoding="utf-8") as stream:
            stream.write("\n//" + "x" * (300 * 1024) + "\n")
        license_file = self.package / "LICENSE"
        license_file.write_text("Fixture license", encoding="utf-8")
        self._referee_sha()

        settings = {"root": self.root, "runtime": self.runtime}
        state, session = timer.start_session(self.package, now=100, **settings)
        snapshot = session / state["events"][0]["snapshot"]
        self.assertEqual((snapshot / source.name).read_bytes(), source.read_bytes())
        self.assertEqual((snapshot / license_file.name).read_bytes(), license_file.read_bytes())

        too_large = self.package / "large.txt"
        too_large.write_bytes(b"x" * (timer.SNAPSHOT_MAX_BYTES + 1))
        stderr = io.StringIO()
        with redirect_stderr(stderr):
            _, _, event, _ = timer.mark_session("large file", now=120, **settings)
        self.assertIn(too_large.name, stderr.getvalue())
        self.assertIn(f"{timer.SNAPSHOT_MAX_BYTES:,}", stderr.getvalue())
        self.assertFalse((session / event["snapshot"] / too_large.name).exists())
        self.assertTrue((session / event["snapshot"] / source.name).is_file())

    def test_cli_check_alias_and_json_output(self):
        self._create_code_pkg()
        stdout = io.StringIO()
        with patch.object(timer, "ROOT", self.root), patch.object(timer, "RUNTIME", self.runtime):
            with patch("workspace.doctor.participant_ready", return_value=False), redirect_stderr(io.StringIO()) as err:
                with self.assertRaises(SystemExit):
                    timer.main(["start", str(self.package), "--participant"])
                self.assertIn("无法开表", err.getvalue())
                self.assertFalse((self.runtime / "timer").exists())
            with patch("workspace.doctor.participant_ready", return_value=True), redirect_stdout(stdout):
                self.assertEqual(timer.main(["start", str(self.package), "--budget", "90", "--participant"]), 0)
            _, _, state = timer._resolve_session(self.package)
            self.assertTrue(state["participant"])
            self.assertIn("正式横评", stdout.getvalue())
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
            self.package, participant=True, budget_minutes=5, root=self.root, runtime=self.runtime, now=100.0,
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
        self._highlight(highlights / "win.json.gz", 1)
        (highlights / "loss.json.gz").touch()
        with self.assertRaisesRegex(ValueError, "loss.json.gz.*无效"):
            finish()
        (highlights / "loss.json.gz").write_bytes(compress(b"{}"))
        with self.assertRaisesRegex(ValueError, "loss.json.gz.*无效"):
            finish()
        self._highlight(highlights / "loss.json.gz", 1)
        with self.assertRaisesRegex(ValueError, "同一局"):
            finish()
        self._highlight(highlights / "loss.json.gz", 2)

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

        self._record_acceptance("smoke")
        self._record_acceptance("challenge_pr", start=135, end=150)
        _, _, _, timeline_path, conditions_path = finish()
        timeline = json.loads(timeline_path.read_text(encoding="utf-8"))
        expected = packages.inspect(packages.directory(self.package), require_profile=True, season=S1)["sha256"]
        self.assertEqual(timeline["referee_package_sha256"], expected)
        self.assertEqual(timeline["final_package_sha256"], started["events"][0]["package_sha256"])
        self.assertIn(expected, conditions_path.read_text(encoding="utf-8"))

    def test_participant_finish_checks_digest_order_and_latest_attempt(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        _, session = timer.start_session(self.package, participant=True, budget_minutes=5,
                                         root=self.root, runtime=self.runtime, now=100)
        self._write_materials(session)

        def reject(reason):
            state = (session / "state.json").read_bytes()
            with self.assertRaisesRegex(ValueError, reason):
                timer.finish_session(self.package, root=self.root, runtime=self.runtime, now=300)
            self.assertEqual((session / "state.json").read_bytes(), state)
            self.assertFalse((session / "timeline.json").exists())

        reject("最终 smoke")
        old_sha = self._referee_sha()
        (self.package / "NOTES.md").write_text("metadata changed", encoding="utf-8")
        self._record_acceptance("smoke", sha=old_sha)
        reject("最终 smoke")
        self._record_acceptance("smoke", start=131, end=140)
        self._record_acceptance("challenge_pr", start=135, end=150)
        reject("challenge")
        self._record_acceptance("challenge_pr", sha=old_sha, start=151, end=160)
        reject("challenge")
        self._record_acceptance("challenge_pr", start=161, end=170, passed=False)
        reject("challenge")
        self._record_acceptance("challenge_pr", start=171, end=180)
        self._record_acceptance("smoke", start=181, end=190, passed=False)
        reject("最终 smoke")
        self._record_acceptance("smoke", start=191, end=200)
        self._record_acceptance("challenge_fast", start=201, end=210)
        state, *_ = timer.finish_session(self.package, root=self.root, runtime=self.runtime, now=300)
        self.assertEqual(state["status"], "finished")

    def test_acceptance_hooks_keep_digest_of_package_loaded_for_the_run(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        settings = {"root": self.root, "runtime": self.runtime}
        timer.start_session(self.package, participant=True, **settings)
        receipts = [{"status": "completed", "match_id": f"m{i}"} for i in range(4)]
        notes = self.package / "NOTES.md"
        with (patch.object(check, "ROOT", self.root), patch.object(challenge, "ROOT", self.root),
              patch.object(timer, "RUNTIME", self.runtime), patch.object(check, "anchor_opponent", return_value=({}, {})),
              redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO())):
            for module, runner, flags, result in (
                (check, "evaluate_many", ["--smoke"], receipts),
                (challenge, "challenge", ["--output", str(self.runtime / "practice")], (receipts, "")),
            ):
                with self.subTest(module=module.__name__):
                    tested_sha = self._referee_sha()

                    def edit_during_run(*args, **kwargs):
                        notes.write_text(module.__name__, encoding="utf-8")
                        return result

                    with patch.object(module, runner, side_effect=edit_during_run):
                        self.assertEqual(module.main([str(self.package), *flags]), 0)
                    _, _, state = timer._resolve_session(self.package, **settings)
                    self.assertEqual(state["events"][-1]["referee_package_sha256"], tested_sha)
                    self.assertNotEqual(self._referee_sha(), tested_sha)

    def test_participant_early_finish_counts_active_time_and_uses_custom_budget(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        settings = {"root": self.root, "runtime": self.runtime}
        for budget, override, minimum in ((180, None, 120), (60, 15, 15)):
            with self.subTest(budget=budget, override=override):
                _, session = timer.start_session(self.package, participant=True, budget_minutes=budget,
                                                 min_finish_minutes=override, force=True, now=100, **settings)
                if not (session / "highlights").exists():
                    self._write_materials(session)
                self._record_acceptance("smoke")
                self._record_acceptance("challenge_pr", start=140, end=150)
                timer.pause_session(self.package, now=200, **settings)
                timer.resume_session(self.package, now=500, **settings)
                deadline = 100 + 300 + minimum * 60
                with self.assertRaisesRegex(ValueError, f"有效用时未满 {minimum} 分钟"):
                    timer.finish_session(self.package, now=deadline - 0.01, **settings)
                _, _, timing, *_ = timer.finish_session(self.package, now=deadline, **settings)
                self.assertEqual(timing["active_seconds"], minimum * 60)

    def test_participant_deadline_is_exclusive_and_uses_unrounded_active_time(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        settings = {"root": self.root, "runtime": self.runtime}
        for minimum in (1, 0.999):
            with self.assertRaisesRegex(ValueError, "--min-finish"):
                timer.start_session(self.package, participant=True, budget_minutes=1,
                                    min_finish_minutes=minimum, now=100, **settings)
        _, session = timer.start_session(self.package, participant=True, budget_minutes=1, now=100, **settings)
        self._write_materials(session)
        self._record_acceptance("smoke")
        self._record_acceptance("challenge_pr", start=140, end=150)
        timer.pause_session(now=151, **settings)
        with self.assertRaisesRegex(ValueError, "暂停"):
            timer.finish_session(now=152, **settings)
        timer.resume_session(now=161, **settings)
        before = (session / "state.json").read_bytes()
        for now in (170, 170.01):
            with self.subTest(now=now):
                _, _, timing, hint = timer.status_session(now=now, **settings)
                self.assertEqual(timing["remaining_seconds"], 0)
                self.assertIn("已耗尽", hint)
                for action in (timer.finish_session, timer.pause_session, lambda **kw: timer.mark_session("x", **kw)):
                    with self.assertRaisesRegex(ValueError, "已耗尽"):
                        action(now=now, **settings)
                self.assertIn("已耗尽", timer.record_hook(self.package, "smoke", now=now, **settings))
                self.assertEqual((session / "state.json").read_bytes(), before)
                self.assertFalse((session / "timeline.json").exists())
        _, _, _, path, _ = timer.finish_session(now=169.99, **settings)
        self.assertAlmostEqual(json.loads(path.read_bytes())["active_seconds"], 59.99)

    def test_expired_practice_cannot_start_matches(self):
        copytree(ROOT / "submissions/_example/s1/code", self.package)
        timer.start_session(self.package, participant=True, budget_minutes=120, now=100,
                            root=self.root, runtime=self.runtime)
        for module, runner, args in ((check, "evaluate_many", ["--smoke"]), (challenge, "challenge", [])):
            with (self.subTest(command=runner), patch.object(check, "ROOT", self.root),
                  patch.object(challenge, "ROOT", self.root),
                  patch.object(timer, "RUNTIME", self.runtime), patch.object(timer.time, "time", return_value=7300),
                  patch.object(module, runner) as run, redirect_stderr(io.StringIO()) as errors):
                with self.assertRaises(SystemExit):
                    module.main([str(self.package), *args])
                self.assertIn("已耗尽", errors.getvalue())
                run.assert_not_called()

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
                    (check, "evaluate_many", ["--smoke"], [{"status": "completed", "match_id": "m"}] * 4),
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
