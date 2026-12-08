"""Evaluate an immutable PR head with the trusted referee and publish version status."""
import argparse
import json
import re

from . import packages
from .evaluate import evaluate
from .records import ROOT, RUNTIME, lock, publish, write


def evaluate_pr(base, head, author, pr, *, runtime=RUNTIME, public=None, image=None, rejected=False):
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
            if rejected:
                update("failed", reason="preflight_failed")
                return None
            update("queued")
            update("checking")
            files, version = packages.pull_request(base, head, author)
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
            receipt = evaluate([(files, origin), (opponent, {})],
                               [trial["deck_a"], trial["deck_b"]], trial["seed"],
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
    parser.add_argument("--rejected", action="store_true", help="record a trusted preflight failure")
    args = parser.parse_args()
    result = evaluate_pr(**vars(args))
    if result is None:
        raise SystemExit(0)
    print(result["match_id"], result["status"])
    raise SystemExit(result["status"] != "completed")
