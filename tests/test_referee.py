import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from referee import packages
from referee.evaluate import evaluate
from referee.records import ROOT, digest, publish, read_receipt, write
from referee.runner import BotFault, IMAGE_TAG, Seat, image_id


def fixture(script="pass"):
    return {"bot.py":script.encode(), "meta.json":json.dumps(dict(name="Example",
            entrypoint="bot.py", method="rule", code_source="test", weights_source=None,
            license="Apache-2.0")).encode()}


class PackageTests(unittest.TestCase):
    def test_precheck(self):
        self.assertEqual(packages.inspect(fixture())["name"], "Example")
        for path in ("../bad.py", "pkg/x.so", "pkg/requirements.txt", ".github/x.py"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                packages.inspect({**fixture(), path:b"x"})

    def test_immutable_pr_and_path_boundary(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            def git(*args):
                return subprocess.check_output(["git", "-C", tmp, *args]).decode().strip()
            git("init", "--quiet")
            git("-c", "user.name=Test", "-c", "user.email=t@localhost", "commit",
                "--allow-empty", "-qm", "base")
            base = git("rev-parse", "HEAD")
            packages.materialize(fixture(), repo / "submissions/alice__demo")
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
