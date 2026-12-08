"""Run or resume a single preview match."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.evaluate import evaluate
from referee.packages import directory
from referee.records import RUNTIME, publish
from referee.runner import IMAGE_TAG


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bot-a", type=Path, default=ROOT / "bots/weak")
    p.add_argument("--bot-b", type=Path, default=ROOT / "bots/mid")
    p.add_argument("--deck-a", default="p01")
    p.add_argument("--deck-b", default="p02")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--image", default=IMAGE_TAG)
    p.add_argument("--local", action="store_true", help="use host Python for your own trusted bots")
    args = p.parse_args()
    receipt = evaluate([(directory(p), {}) for p in (args.bot_a, args.bot_b)],
                       [args.deck_a, args.deck_b], args.seed, local=args.local, image=args.image)
    publish(RUNTIME, ROOT / "results/s0-preview")
    print(json.dumps(receipt, ensure_ascii=False, indent=2))
    return int(receipt["status"] != "completed")


if __name__ == "__main__":
    sys.exit(main())
