"""Exercise the PR pipeline with a local Git repository and two real containers per game."""
import json
import os
import shutil
import subprocess
from contextlib import chdir
from pathlib import Path
from tempfile import TemporaryDirectory

from referee.records import ROOT, RUNTIME
from referee.submission import evaluate_pr
from referee.runner import IMAGE_TAG


def main():
    output = RUNTIME / "pr-trial"
    runtime, public = output / "runtime", output / "site"
    versions_expected = set()
    env = {**os.environ, "GIT_AUTHOR_DATE":"2026-12-01T00:00:00Z",
           "GIT_COMMITTER_DATE":"2026-12-01T00:00:00Z"}
    with TemporaryDirectory() as tmp, chdir(tmp):
        def git(*args):
            return subprocess.check_output(["git", *args], env=env).decode().strip()
        git("init", "-q")
        git("config", "user.name", "Local acceptance fixture")
        git("config", "user.email", "fixture@localhost")
        git("commit", "-qm", "trusted base", "--allow-empty")
        for number, template in enumerate(("rule", "onnx"), 1):
            base = git("rev-parse", "HEAD")
            slug = "fixture__" + template
            shutil.copytree(ROOT / "workspace/templates" / template, Path("submissions") / slug,
                            ignore=shutil.ignore_patterns("__pycache__"))
            git("add", "submissions/" + slug)
            git("commit", "-qm", "add " + template)
            head = git("rev-parse", "HEAD")
            versions_expected.add(head)
            result = evaluate_pr(base, head, "fixture", number, runtime=runtime, public=public, image=IMAGE_TAG)
            if result["status"] != "completed":
                raise RuntimeError(result.get("fault"))
            retry = evaluate_pr(base, head, "fixture", number, runtime=runtime, public=public, image=IMAGE_TAG)
            if retry["sha256"] != result["sha256"]:
                raise RuntimeError("duplicate finalization")
            print(template, head, result["match_id"], result["result"])
    versions = json.loads((public / "versions.json").read_bytes())
    completed = {v["commit"] for v in versions if v["status"] == "completed"}
    assert versions_expected <= completed
    print(public / "index.html")


if __name__ == "__main__":
    main()
