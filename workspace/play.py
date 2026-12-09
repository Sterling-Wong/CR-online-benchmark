"""Run or resume a single preview match."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.compiler import COMPILER_TAG
from referee.deckbuild import LINEUP_FILES, S1, S2
from referee.evaluate import evaluate
from referee.packages import directory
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
    p.add_argument("--season", type=lambda value: S1 if value == "s0-preview" else value,
                   choices=(S1, S2), help="defaults to S2 if either seat supplies deck.json or decks.json")
    args = p.parse_args()
    inputs = []
    for path in (args.bot_a, args.bot_b):
        path = path.resolve()
        origin = {"official": path.name} if path.parent == ROOT / "bots" else {}
        inputs.append((directory(path), origin))
    season = args.season or (S2 if any(LINEUP_FILES.intersection(files) for files, _ in inputs) else S1)
    receipt = evaluate(inputs,
                       [args.deck_a, args.deck_b], args.seed, local=args.local, image=args.image,
                       compiler_image=args.compiler_image, season=season)
    publish_site(RUNTIME, ROOT / "results" / S1)
    print(json.dumps(receipt, ensure_ascii=False, indent=2))
    return int(receipt["status"] != "completed")


if __name__ == "__main__":
    sys.exit(main())
