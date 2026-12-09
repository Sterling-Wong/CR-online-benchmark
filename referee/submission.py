"""Evaluate an immutable PR head with the trusted referee and publish version status."""
import argparse
import json
import re
import subprocess
import time

from . import packages
from .deckbuild import S0, S2
from .evaluate import evaluate
from .records import ROOT, RUNTIME, lock, publish, write


def evaluate_pr(base, head, author, pr, *, runtime=RUNTIME, public=None, image=None, rejected=False):
    if not packages.HEX.fullmatch(head) or not pr > 0:
        raise ValueError("invalid PR identity")
    version_id = f"pr-{pr}-{head}"
    path = runtime / "versions" / (version_id + ".json")
    state = {"pr":pr, "commit":head, "author":author, "slug":"", "season":S0}

    def update(status, **fields):
        state.update(status=status, updated_at=int(time.time()), **fields)
        write(path, state)
        season = state["season"]
        output = ROOT / "results/s0-preview"
        if season == S2:
            output = output / S2
        publish(runtime, public or output, season=season)

    with lock(runtime / "jobs" / version_id):
        try:
            if rejected and path.is_file() and json.loads(path.read_bytes()).get("match_id"):
                return None
            try:
                identity = packages.submission_identity(base, head, author)
            except (ValueError, subprocess.CalledProcessError):
                if not rejected:
                    raise
                identity = {}
            state.update(identity)
            if rejected:
                update("failed", reason="preflight_failed")
                return None
            update("queued")
            update("checking")
            files, version = packages.read_submission(identity)
            state.update(version)
            # The PR number and verified author are bound to the match, including retries.
            origin = {"pr":pr, "commit":head, "author":author, "slug":version["slug"]}
            trial = json.loads((ROOT / "seasons/s0-preview/trial.json").read_bytes())
            packages.check_name(trial["opponent"])
            opponent = packages.directory(ROOT / "bots" / trial["opponent"])
            if image is None:
                image = (ROOT / "seasons/s0-preview/bot-image.txt").read_text().strip()
                if not re.fullmatch(r"sha256:[0-9a-f]{64}", image):
                    raise ValueError("expected the official immutable Docker image ID")
            receipt = evaluate([(files, origin), (opponent, {"official": trial["opponent"]})],
                               [trial["deck_a"], trial["deck_b"]], trial["seed"],
                               runtime=runtime, image=image, season=state["season"],
                               on_start=lambda mid: update("evaluating", match_id=mid))
            update(receipt["status"] if receipt["status"] == "completed" else "failed",
                   match_id=receipt["match_id"])
            return receipt
        except Exception:
            update("failed")
            raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("base", "head", "author"):
        parser.add_argument("--" + field, required=True)
    parser.add_argument("--pr", required=True, type=int)
    parser.add_argument("--rejected", action="store_true", help="record a trusted preflight failure")
    args = parser.parse_args()
    result = evaluate_pr(**vars(args))
    if result is None:
        raise SystemExit(0)
    print(result["match_id"], result["status"])
    raise SystemExit(result["status"] != "completed")
