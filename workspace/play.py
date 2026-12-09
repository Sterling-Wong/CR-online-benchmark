"""Run or resume a single preview match."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.compiler import COMPILER_TAG
from referee.deckbuild import LINEUP_FILES, S1, S2, SUBMISSION_SEASONS
from referee.evaluate import evaluate
from referee.packages import check_submission_path, directory, inspect
from referee.records import RUNTIME, publish_site
from referee.runner import IMAGE_TAG


def deck_choice(value):
    """Choose a fixed preset ID or an S2 lineup slot (0–4)."""
    return int(value) if value in {"0", "1", "2", "3", "4"} else value


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bot-a", type=Path, default=ROOT / "bots/weak")
    p.add_argument("--bot-b", type=Path, default=ROOT / "bots/mid")
    p.add_argument("--deck-a", type=deck_choice, default="p01")
    p.add_argument("--deck-b", type=deck_choice, default="p02")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--image", default=IMAGE_TAG)
    p.add_argument("--compiler-image", default=COMPILER_TAG)
    p.add_argument("--local", action="store_true", help="use host Python or g++ for trusted bots")
    p.add_argument("--season", type=lambda value: {**SUBMISSION_SEASONS, "s0-preview": S1}.get(value, value),
                   choices=(S1, S2), help="defaults to the submission directory's season")
    args = p.parse_args()
    inputs, seasons = [], set()
    for path in (args.bot_a, args.bot_b):
        path = path.resolve()
        origin = {"official": path.name} if path.parent == ROOT / "bots" else {}
        files = directory(path)
        if path.parent.parent == ROOT / "submissions":
            try:
                selected, _ = check_submission_path(path.relative_to(ROOT).as_posix())
                inspect(files, season=selected)
            except ValueError as error:
                p.error(str(error))
            seasons.add(selected)
        inputs.append((files, origin))
    if not args.season and len(seasons) > 1:
        p.error("choose --season for packages from different seasons")
    season = args.season or next(iter(seasons), None)
    if season is None:
        season = S2 if any(LINEUP_FILES.intersection(files) for files, _ in inputs) else S1
    receipt = evaluate(inputs,
                       [args.deck_a, args.deck_b], args.seed, local=args.local, image=args.image,
                       compiler_image=args.compiler_image, season=season)
    publish_site(RUNTIME, ROOT / "results" / S1)
    print(json.dumps(receipt, ensure_ascii=False, indent=2))
    return int(receipt["status"] != "completed")


if __name__ == "__main__":
    sys.exit(main())
