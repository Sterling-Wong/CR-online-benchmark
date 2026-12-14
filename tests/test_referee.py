import json
import os
import stat
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import call, patch

from referee import packages
from referee.evaluate import evaluate
from referee.records import ROOT, digest, publish, read_receipt, write
from referee.runner import BotFault, IMAGE_TAG, Seat, image_id, remove_container


def fixture(script="pass"):
    return {"bot.py":script.encode(), "policy.onnx":b"test fixture", "meta.json":json.dumps(dict(name="Example",
            entrypoint="bot.py", method="network", track="model", code_source="test", weights_source="fixture",
            license="Apache-2.0", written_by="human", model=None, tool=None,
            description="Test policy", based_on=None)).encode()}


class PackageTests(unittest.TestCase):
    def test_precheck(self):
        self.assertEqual(packages.inspect(fixture())["name"], "Example")
        for path in ("../bad.py", "pkg/x.so", "pkg/requirements.txt", ".github/x.py"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                packages.inspect({**fixture(), path:b"x"})

    def test_track_rules_and_legacy_boundary(self):
        code = packages.directory(ROOT / "bots/weak")
        model = packages.directory(ROOT / "workspace/templates/onnx")
        for tier in ("weak", "mid", "strong", "expert", "master"):
            with self.subTest(tier=tier):
                version = packages.inspect(packages.directory(ROOT / "bots" / tier))
                self.assertEqual((version["name"], version["track"], version["entrypoint"]),
                                 (tier, "code", "bot.cpp"))
        self.assertEqual(packages.inspect(model)["track"], "model")
        legacy = packages.directory(ROOT / "tests/fixtures/legacy_rule")
        self.assertNotIn("track", packages.inspect(legacy, allow_legacy=True))
        with self.assertRaisesRegex(ValueError, "track"):
            packages.inspect(legacy)
        invalid = [
            {**code, "weights.onnx": b"model"},
            {**code, "bot.py": b"pass"},
            {**code, "more.cpp": b""},
            {**code, "notice.txt": b"\x00weights"},
            {**code, "extra.hpp": b" " * packages.CODE_MAX_BYTES},
            {**code, **{f"extra{i}.h": b"" for i in range(packages.CODE_MAX_FILES)}},
            {**model, "extra.cpp": b""},
            {k: v for k, v in model.items() if not k.endswith(".onnx")},
        ]
        for i, files in enumerate(invalid):
            with self.subTest(case=i), self.assertRaises(ValueError):
                packages.inspect(files)

    def test_materialize_with_private_umask(self):
        with tempfile.TemporaryDirectory() as tmp:
            private = Path(tmp) / "private"
            package = private / "package"
            previous = os.umask(0o077)
            try:
                packages.materialize({"nested/code/bot.py":b"pass"}, package)
            finally:
                os.umask(previous)
            self.assertEqual(stat.S_IMODE(private.stat().st_mode), 0o700)
            for directory in (package, package / "nested", package / "nested/code"):
                self.assertEqual(stat.S_IMODE(directory.stat().st_mode), 0o755)
            self.assertEqual(stat.S_IMODE((package / "nested/code/bot.py").stat().st_mode), 0o644)

    def test_immutable_pr_and_path_boundary(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            def git(*args):
                return subprocess.check_output(["git", "-C", tmp, *args]).decode().strip()
            git("init", "--quiet")
            git("-c", "user.name=Test", "-c", "user.email=t@localhost", "commit",
                "--allow-empty", "-qm", "base")
            base = git("rev-parse", "HEAD")
            packages.materialize(fixture(), repo / "submissions/s1/alice__demo")
            def commit():
                git("add", ".")
                git("-c", "user.name=Test", "-c", "user.email=t@localhost", "commit", "-qm", "change")
                return git("rev-parse", "HEAD")
            head = commit()
            (repo / "trusted.py").write_text("")
            mixed = commit()
            with patch("referee.packages.git", side_effect=lambda *a:
                       subprocess.check_output(["git", "-C", tmp, *a])):
                self.assertEqual(packages.pull_request(base, head, "Alice")[0], fixture())
                for commit_id, owner in ((mixed, "alice"), (head, "bob")):
                    with self.assertRaises(ValueError):
                        packages.pull_request(base, commit_id, owner)


class LedgerTests(unittest.TestCase):
    def test_preflight_rejection_is_visible_without_running_code(self):
        from referee.submission import evaluate_pr
        with tempfile.TemporaryDirectory() as tmp:
            runtime = Path(tmp) / "runtime"
            public = Path(tmp) / "public"
            head = "1" * 40
            result = evaluate_pr("2" * 40, head, "Alice", 4, rejected=True,
                                 runtime=runtime, public=public)
            self.assertIsNone(result)
            version, = json.loads((public / "versions.json").read_bytes())
            self.assertEqual((version["commit"], version["status"]), (head, "failed"))
            self.assertIn(head, (public / "index.html").read_text())
            self.assertFalse((runtime / "matches").exists())


    def test_atomic_write_syncs_replaced_file_and_parent(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "receipt.json"
            calls = []
            fsync = os.fsync

            def record(fd):
                calls.append((stat.S_ISDIR(os.fstat(fd).st_mode), path.exists()))
                fsync(fd)

            with patch("referee.records.os.fsync", side_effect=record):
                write(path, {"status":"completed"})
            self.assertEqual(calls, [(False, False), (True, True)])

    def test_cleanup_retries_all_seats_and_preserves_worker_outcome(self):
        outcome = {"status":"completed", "result":{"winner":1, "tick":200}, "metrics":[]}
        for failed_worker in (False, True):
            with (self.subTest(failed_worker=failed_worker), tempfile.TemporaryDirectory() as tmp,
                  patch("engine.runtime.runtime_identity", return_value={}),
                  patch("referee.evaluate.official_image", return_value="test-image"),
                  patch("referee.evaluate.run_worker", return_value=outcome) as run,
                  patch("referee.evaluate.remove_container") as remove):
                runtime = Path(tmp)
                args = ([(fixture(), {}), (fixture(), {})], ["p01", "p02"], 3)
                if failed_worker:
                    run.side_effect = RuntimeError("engine failed")
                remove.side_effect = [RuntimeError("first seat unavailable"), None]
                with self.assertRaisesRegex(
                    RuntimeError, "engine failed" if failed_worker else "container cleanup pending"
                ):
                    evaluate(*args, runtime=runtime)
                folder, = (runtime / "matches").iterdir()
                attempt = folder / "attempt-00001"
                names = json.loads((attempt / "job.json").read_bytes())["containers"]
                self.assertEqual(remove.call_args_list, [call(name) for name in names])
                self.assertEqual((folder / "receipt.json").exists(), not failed_worker)
                pending = json.loads((attempt / "cleanup.json").read_bytes())
                self.assertEqual(pending["status"], "pending")
                self.assertEqual(pending["last_errors"], {names[0]:"first seat unavailable"})
                run.side_effect = remove.side_effect = None
                remove.reset_mock()
                receipt = evaluate(*args, runtime=runtime)
                self.assertEqual(remove.call_args_list[:2], [call(name) for name in names])
                self.assertEqual(run.call_count, 2 if failed_worker else 1)
                self.assertEqual(receipt, read_receipt(folder / "receipt.json"))
                confirmed = json.loads((attempt / "cleanup.json").read_bytes())
                self.assertEqual(confirmed, {**pending, "status":"complete"})
                if failed_worker:
                    state = json.loads((attempt / "status.json").read_bytes())
                    self.assertEqual(state["reason"], "engine failed")

    def test_identical_matches_in_separate_runtime_dirs_have_unique_containers(self):
        outcome = {"status":"completed", "result":{"winner":1, "tick":200}, "metrics":[]}
        with (tempfile.TemporaryDirectory() as tmp,
              patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.official_image", return_value="test-image"),
              patch("referee.evaluate.run_worker", return_value=outcome),
              patch("referee.evaluate.remove_container")):
            args = ([(fixture(), {}), (fixture(), {})], ["p01", "p02"], 3)
            runtime = Path(tmp)
            first = evaluate(*args, runtime=runtime / "first")
            second = evaluate(*args, runtime=runtime / "second")
            self.assertEqual(first["match_id"], second["match_id"])
            names = [name for path in runtime.glob("*/matches/*/attempt-00001/job.json")
                     for name in json.loads(path.read_bytes())["containers"]]
            self.assertEqual(len(set(names)), 4)

    def test_restart_dedup_and_tampering(self):
        outcome = {"status":"completed", "result":{"winner":1, "tick":200}, "metrics":[]}
        with tempfile.TemporaryDirectory() as tmp, patch("engine.runtime.runtime_identity", return_value={}):
            runtime = Path(tmp)
            args = ([(fixture(), {}), (fixture(), {})], ["p01", "p02"], 3)
            with patch("referee.evaluate.run_worker", side_effect=RuntimeError("engine failed")):
                with self.assertRaises(RuntimeError):
                    evaluate(*args, local=True, runtime=runtime)
            folder, = (runtime / "matches").iterdir()
            self.assertFalse((folder / "receipt.json").exists())
            # Recreate the status left by an abrupt worker/host interruption.
            write(folder / "attempt-00001/status.json", {"status":"running"})
            with patch("referee.evaluate.run_worker", return_value=outcome) as run:
                first = evaluate(*args, local=True, runtime=runtime)
                self.assertEqual(evaluate(*args, local=True, runtime=runtime), first)
                self.assertEqual(run.call_count, 1)
            status = json.loads((folder / "attempt-00001/status.json").read_bytes())
            self.assertEqual(status["status"], "interrupted")
            publish(runtime, runtime / "site")
            self.assertEqual(len((runtime / "site/matches.csv").read_text().splitlines()), 2)
            self.assertEqual(len(list((runtime / "site/receipts").glob("*.json"))), 1)
            write(folder / "receipt.json", {**first, "status":"other"})
            with self.assertRaises(ValueError):
                read_receipt(folder / "receipt.json")


class OfficialImageTests(unittest.TestCase):
    def test_default_uses_lock_and_explicit_override_keeps_its_tag(self):
        from referee.evaluate import _environment
        with (patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.official_image", return_value="locked") as locked,
              patch("referee.evaluate.image_id", return_value="custom") as lookup):
            self.assertEqual(_environment(False, None)["image"], "locked")
            self.assertEqual(_environment(False, "test:custom")["image"], "custom")
            self.assertIsNone(_environment(True, None)["image"])
            locked.assert_called_once_with()
            lookup.assert_called_once_with("test:custom")

    def test_classic_store_uses_frozen_config(self):
        from referee.runner import ROOT, official_image
        config = (ROOT / "seasons/s1-preview/bot-image-config.txt").read_text().strip()
        missing_manifest = subprocess.CalledProcessError(1, "docker inspect")
        with patch("referee.runner.image_id", side_effect=[missing_manifest, config]) as inspect:
            self.assertEqual(official_image(), config)
            self.assertEqual(inspect.call_args.args, (config,))
        with patch("referee.runner.image_id", return_value="sha256:" + "0" * 64):
            with self.assertRaises(ValueError):
                official_image()


class ContainerCleanupTests(unittest.TestCase):
    def test_retry_is_limited_to_a_removal_already_in_progress(self):
        pending = subprocess.CompletedProcess([], 1, b"", b"removal of container seat is already in progress")
        missing = subprocess.CompletedProcess([], 1, b"", b"No such container: seat")
        denied = subprocess.CompletedProcess([], 1, b"", b"permission denied")
        with patch("referee.runner.subprocess.run", side_effect=[pending, missing, denied]) as docker:
            remove_container("seat")
            self.assertEqual(docker.call_count, 2)
            with self.assertRaisesRegex(RuntimeError, "permission denied"):
                remove_container("seat")
            self.assertEqual(docker.call_count, 3)


@unittest.skipUnless(os.getenv("CR_TEST_DOCKER") == "1", "set CR_TEST_DOCKER=1 for container acceptance")
class IsolationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = image_id(IMAGE_TAG)

    def exercise(self, code, timeout=5):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "pkg"
            packages.materialize(fixture(code), path)
            name = "crbench-test-" + os.urandom(8).hex()
            with Seat(0, path, "bot.py", self.image, name) as bot:
                return bot.exchange({"run":True}, timeout, "decision_timeout")

    def test_resource_failures(self):
        for code, fault in [
            ("input()\nwhile True: pass", "decision_timeout"),
            ("input()\nprint('broken')", "invalid_json"),
            ("input()\nprint('x' * 9000)", "output_limit"),
            ("input()\nblocks=[]\nwhile True: blocks.append(bytearray(16*1024**2))", "out_of_memory"),
        ]:
            with self.subTest(fault=fault), self.assertRaises(BotFault) as caught:
                self.exercise(code, timeout=2)
            self.assertEqual(caught.exception.code, fault)

    def test_readonly_mount_and_no_credentials(self):
        reply = self.exercise("""import os, json
input()
try:
    open('/bot/write-test', 'w')
    readonly = False
except OSError:
    readonly = True
print(json.dumps(dict(readonly=readonly, uid=os.getuid(), interfaces=os.listdir('/sys/class/net'),
                      gh_token='GITHUB_TOKEN' in os.environ, socket=os.path.exists('/var/run/docker.sock'))))
""")
        self.assertEqual(reply, {"readonly":True, "uid":65534, "interfaces":["lo"],
                                 "gh_token":False, "socket":False})
