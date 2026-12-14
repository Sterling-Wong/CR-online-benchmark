"""Run publication helpers against a local Git remote and a recording GitHub CLI."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory
import unittest

SCRIPTS = Path(__file__).resolve().parents[1] / ".github/scripts"


class WorkflowPublication(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.env = {**os.environ, "PATH": str(self.root) + os.pathsep + os.environ["PATH"],
                    "RUNNER_TEMP": str(self.root), "GITHUB_REPOSITORY": "org/arena",
                    "GITHUB_STEP_SUMMARY": str(self.root / "summary"), "DEFAULT_BRANCH": "main",
                    "PR_NUMBER": "12", "HEAD_SHA": "1" * 40}
        stub = self.root / "gh"
        stub.write_text("""#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
with (Path(os.environ["RUNNER_TEMP"]) / "calls").open("a") as stream:
    print(json.dumps(sys.argv[1:]), file=stream)
args = sys.argv[1:3]
if args == ["api", "--paginate"] or args == ["pr", "list"]:
    print(os.environ.get("EXISTING", ""))
elif args == ["api", "repos/org/arena/actions/runs/42"]:
    print(os.environ["PRIOR_SHA"])
elif args == ["run", "download"]:
    sys.exit(1)
elif args == ["pr", "view"]:
    print(os.environ.get("REVIEW", ""))
elif args == ["pr", "create"]:
    print("https://github.com/org/arena/pull/1")
""")
        stub.chmod(0o755)

    def execute(self, *args):
        return subprocess.check_output(args, cwd=self.root, env=self.env, stderr=subprocess.STDOUT, text=True)

    def calls(self):
        return [json.loads(line) for line in (self.root / "calls").read_text().splitlines()]

    def test_cold_build_retries_rate_limit_and_validates_cache_hit(self):
        python = self.root / "python3.12"
        python.write_text("""#!/bin/sh
if [ "$2" = "-m" ]; then
    if [ ! -e "$RUNNER_TEMP/completed-once" ]; then
        touch "$RUNNER_TEMP/completed-once"
        echo 'Received status code 429 from server: Too Many Requests'
        exit 1
    fi
    mkdir -p "$RUNNER_TEMP/crforge"
    touch "$RUNNER_TEMP/crforge/build.json"
else
    echo verified >> "$RUNNER_TEMP/verifications"
fi
""")
        python.chmod(0o755)
        sleep = self.root / "sleep"
        sleep.write_text("#!/bin/sh\nexit 0\n")
        sleep.chmod(0o755)
        self.env["JAVA_HOME_21_X64"] = "/available-jdk"
        for _ in range(2):
            self.execute("bash", SCRIPTS / "prepare-crforge.sh")
        self.assertEqual((self.root / "verifications").read_text().splitlines(), ["verified", "verified"])

    def test_s1_resume_reads_only_the_named_job_and_rejects_source_drift(self):
        self.execute("git", "init", "-q")
        self.execute("git", "config", "user.name", "Test")
        self.execute("git", "config", "user.email", "test@example.org")
        self.execute("git", "commit", "--allow-empty", "-qm", "base")
        original = self.execute("git", "rev-parse", "HEAD").strip()
        script = self.root / ".github/scripts/s1-hosted.sh"
        script.parent.mkdir(parents=True)
        script.write_bytes((SCRIPTS / script.name).read_bytes())
        (script.parent / "s1_actions.py").symlink_to(SCRIPTS / "s1_actions.py")
        self.execute("git", "add", ".github/scripts/s1-hosted.sh")
        self.execute("git", "commit", "-qm", "change only the restore script")
        self.env.update(PRIOR_SHA=original, GITHUB_SHA=self.execute("git", "rev-parse", "HEAD").strip(),
                        INDEX="35", COUNT="64", RESUME="42", EVENT="test", LABEL="calibration",
                        EXISTING="107\ts1-benchmark / calibration · 3/64\n108\ts1-benchmark / calibration · 35/64",
                        CR_BENCH_PYTHON=sys.executable, PYTHONPATH=str(SCRIPTS.parents[1]))
        (self.root / "workspace").symlink_to(SCRIPTS.parents[1] / "workspace")
        (self.root / "python3.12").symlink_to(sys.executable)
        with tarfile.open(self.root / "test.tar.gz", "w:gz") as bundle:
            bundle.add(script, arcname="summary.json")
        log = self.execute("python3", "workspace/s1_evidence.py", "--emit",
                           "s1-test-calibration-35-of-64", "test.tar.gz")
        (self.root / "evidence.log").write_text(log)
        self.env["GH_TOKEN"] = "fixture"
        curl = self.root / "curl"
        curl.write_text("""#!/usr/bin/env python3
import sys
from pathlib import Path
assert sys.argv[-1].endswith('/repos/org/arena/actions/jobs/108/logs')
Path(sys.argv[sys.argv.index('--output') + 1]).write_bytes(Path('evidence.log').read_bytes())
""")
        curl.chmod(0o755)
        self.execute("bash", script, "restore")
        self.assertEqual(self.calls()[-1][:2], ["run", "download"])
        self.assertEqual((self.root / "s1/restore-42/summary.json").read_bytes(), script.read_bytes())
        (self.root / "bot.cpp").write_text("// changed")
        self.execute("git", "add", "bot.cpp")
        self.execute("git", "commit", "-qm", "drift")
        self.env["GITHUB_SHA"] = self.execute("git", "rev-parse", "HEAD").strip()
        with self.assertRaises(subprocess.CalledProcessError):
            self.execute("bash", script, "restore")
        self.assertEqual(self.calls()[-1][1], "repos/org/arena/actions/runs/42")

    def test_comment_creation_and_update(self):
        body = self.root / "score.md"
        body.write_text("120 games\n")
        self.execute("bash", SCRIPTS / "ranked-comment.sh", body)
        self.assertIn("repos/org/arena/issues/12/comments", self.calls()[-1])
        self.env["EXISTING"] = "88"
        self.execute("bash", SCRIPTS / "ranked-comment.sh", body)
        self.assertIn("repos/org/arena/issues/comments/88", self.calls()[-1])
        self.assertIn("PATCH", self.calls()[-1])
        self.assertTrue((self.root / "comment.md").read_text().startswith("<!-- cr-benchmark-ranked-summary -->"))

    def test_update_uses_an_isolated_branch_and_preserves_required_review(self):
        self.execute("git", "init", "-qb", "main")
        self.execute("git", "init", "--bare", "-q", str(self.root / "remote.git"))
        self.execute("git", "remote", "add", "origin", str(self.root / "remote.git"))
        (self.root / "LEADERBOARD.md").write_text("old standings\n")
        self.execute("git", "add", "LEADERBOARD.md")
        self.execute("git", "-c", "user.name=Test", "-c", "user.email=test@example.org", "commit", "-qm", "base")
        self.execute("git", "push", "origin", "main")
        snapshot = self.root / "new.md"
        snapshot.write_text("new standings\n")
        self.env["REVIEW"] = "REVIEW_REQUIRED"
        self.execute("bash", SCRIPTS / "standings-pr.sh", snapshot)
        show = ("git", "--git-dir", str(self.root / "remote.git"), "show")
        self.assertEqual(self.execute(*show, "main:LEADERBOARD.md"), "old standings\n")
        self.assertEqual(self.execute(*show, "automation/benchmark-standings:LEADERBOARD.md"), "new standings\n")
        self.assertIn(["pr", "create"], [call[:2] for call in self.calls()])
        self.assertNotIn(["pr", "merge"], [call[:2] for call in self.calls()])
        self.env.update(REVIEW="", EXISTING="42")
        self.execute("bash", SCRIPTS / "standings-pr.sh", snapshot)
        self.assertEqual(self.calls()[-1][:3], ["pr", "merge", "42"])
        self.assertIn("--match-head-commit", self.calls()[-1])
