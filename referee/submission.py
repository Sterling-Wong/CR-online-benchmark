"""Evaluate an immutable PR head with the trusted referee and publish version status."""
import argparse
import json
import re

from . import packages
from .evaluate import evaluate
from .records import ROOT, RUNTIME, lock, publish, write


def evaluate_pr(base, head, author, pr, *, runtime=RUNTIME, public=None, image=None):
    if not packages.HEX.fullmatch(head) or not pr > 0:
        raise ValueError("invalid PR identity")
    version_id = f"pr-{pr}-{head}"
    path = runtime / "versions" / (version_id + ".json")
    public = public or ROOT / "results/s0-preview"
    state = {"pr":pr, "commit":head, "author":author, "slug":""}

    def update(status, **fields):
        state.update(status=status, **fields)
        write(path, state)
        publish(runtime, public)

    with lock(runtime / "jobs" / version_id):
        try:
            update("queued")
            update("checking")
            files, version = packages.pull_request(base, head, author)
            state.update(version)
            # The PR number and verified author are bound to the match, including retries.
            origin = {"pr":pr, "commit":head, "author":author, "slug":version["slug"]}
            opponent = packages.directory(ROOT / "bots/mid")
            if image is None:
                image = (ROOT / "seasons/s0-preview/bot-image.txt").read_text().strip()
                if not re.fullmatch(r"sha256:[0-9a-f]{64}", image):
                    raise ValueError("expected the official immutable Docker image ID")
            receipt = evaluate([(files, origin), (opponent, {})], ["p01", "p02"], 1,
                               runtime=runtime, image=image, on_start=lambda mid: update("evaluating", match_id=mid))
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
    args = parser.parse_args()
    result = evaluate_pr(**vars(args))
    print(result["match_id"], result["status"])
    raise SystemExit(result["status"] != "completed")
