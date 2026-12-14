"""Exercise fork PR refs, retries and season publication with local Git and real containers."""
import json
import os
import shutil
import subprocess
from contextlib import chdir
from pathlib import Path
from tempfile import TemporaryDirectory

from referee import history, packages
from referee.compiler import COMPILER_TAG
from referee.deckbuild import S1, S2
from referee.records import ROOT, RUNTIME
from referee.submission import evaluate_pr
from referee.runner import IMAGE_TAG


def main():
    output = RUNTIME / "pr-trial"
    runtime, public = output / "runtime", output / "site"
    env = {**os.environ, "GIT_AUTHOR_DATE":"2026-12-01T00:00:00Z",
           "GIT_COMMITTER_DATE":"2026-12-01T00:00:00Z"}

    def git(*args):
        return subprocess.check_output(["git", *args], env=env).decode().strip()

    with TemporaryDirectory() as temp, chdir(temp):
        git("init", "--bare", "-q", "upstream")
        git("init", "-q", "fork")
        git("-C", "fork", "config", "user.name", "Local acceptance fixture")
        git("-C", "fork", "config", "user.email", "fixture@localhost")
        git("-C", "fork", "commit", "-qm", "trusted base", "--allow-empty")
        base = git("-C", "fork", "rev-parse", "HEAD")
        git("-C", "fork", "push", "-q", "../upstream", "HEAD:refs/heads/main")
        git("clone", "-q", "-b", "main", "upstream", "trusted")
        for number, (label, template, season) in enumerate(
                (("broken", "submissions/_example/s1/code", S1), ("code", "submissions/_example/s1/code", S1),
                 ("model", "workspace/templates/onnx", S1),
                 ("deck", "submissions/_example/s2/one-trick", S2)), 1):
            git("-C", "fork", "switch", "-q", "-c", label, base)
            slug = "fixture__" + label
            relative = f"submissions/{'s2' if season == S2 else 's1'}/{slug}"
            folder = Path("fork") / relative
            shutil.copytree(ROOT / template, folder,
                            ignore=shutil.ignore_patterns("__pycache__"))
            if label == "broken":
                (folder / "bot.cpp").write_text('#error "intentional compiler diagnostic"\n')
            if season == S2:
                shutil.copyfile(ROOT / "seasons" / S2 / "example-deck.json", folder / "deck.json")
            git("-C", "fork", "add", relative)
            git("-C", "fork", "commit", "-qm", "add " + label)
            head = git("-C", "fork", "rev-parse", "HEAD")
            ref = f"refs/pull/{number}/head"
            git("-C", "fork", "push", "-q", "../upstream", "HEAD:" + ref)
            site = public if season == S1 else public / S2
            with chdir("trusted"):
                git("fetch", "--no-tags", "origin", ref)
                assert git("rev-parse", "FETCH_HEAD") == head
                args = (base, head, "fixture", number)
                options = dict(runtime=runtime, public=site, image=IMAGE_TAG,
                               compiler_image=os.getenv("CR_TEST_COMPILER_IMAGE", COMPILER_TAG))
                if season == S2:
                    try:
                        packages.pull_request(base, head, "fixture")
                    except ValueError as exc:
                        assert "S2 暂未开放" in str(exc)
                    else:
                        raise AssertionError("closed S2 entry passed preflight")
                    assert evaluate_pr(*args, rejected=True, **options) is None
                    continue
                result = evaluate_pr(*args, **options)
                if label == "broken":
                    assert result["status"] == "bot_fault"
                    assert result["fault"] == {"code": "compile_error", "seat": 0, "tick": 0}
                elif result["status"] != "completed":
                    raise RuntimeError(result.get("fault"))
                track = "model" if label == "model" else "code"
                assert [bot["track"] for bot in result["spec"]["bots"]] == [track, track]
                assert evaluate_pr(*args, **options)["sha256"] == result["sha256"]
            archive = Path(temp) / "archives" / f"pr-{number}-{head}.zip"
            history.pack(runtime, archive, number, head, "fixture")
            history.restore(Path(temp) / "restored", archive)
            versions = json.loads((site / "versions.json").read_bytes())
            expected_status = "failed" if label == "broken" else "completed"
            assert any(v["commit"] == head and v["status"] == expected_status and v["track"] == track
                       for v in versions)
            assert all(v.get("season", S1) == season for v in versions)
            print(label, head, result["match_id"], result.get("result") or result["fault"], flush=True)
        # Advance the same fork ref after approval. An old event must fail the workflow SHA check.
        (folder / "deck.json").write_text('{"schema":"cr.deck.v1","cards":[],"tower":159000000}')
        git("-C", "fork", "add", relative)
        git("-C", "fork", "commit", "-qm", "incomplete S2 deck")
        newer = git("-C", "fork", "rev-parse", "HEAD")
        git("-C", "fork", "push", "-q", "../upstream", "HEAD:" + ref)
        with chdir("trusted"):
            git("fetch", "--no-tags", "origin", ref)
            assert git("rev-parse", "FETCH_HEAD") == newer != head
            try:
                packages.pull_request(base, newer, "fixture")
            except ValueError as exc:
                assert "S2 暂未开放" in str(exc)
            else:
                raise AssertionError("invalid deck passed preflight")
            assert evaluate_pr(base, newer, "fixture", number, rejected=True, **options) is None
        versions = json.loads((site / "versions.json").read_bytes())
        assert any(v["commit"] == newer and v["status"] == "failed" and v["slug"] == slug for v in versions)
        assert any(v["commit"] == head and v["status"] == "failed" for v in versions)
    print(public / "index.html")


if __name__ == "__main__":
    main()
