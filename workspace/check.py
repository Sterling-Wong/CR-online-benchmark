"""Validate the package. Add --smoke for an isolated full game."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.evaluate import evaluate
from referee.packages import directory, inspect


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("package", type=Path)
    p.add_argument("--smoke", action="store_true")
    args = p.parse_args()
    files = directory(args.package)
    print(json.dumps(inspect(files), ensure_ascii=False))
    if args.smoke:
        result = evaluate([(files, {}), (directory(ROOT / "bots/weak"), {})], ["p01", "p01"], 1)
        print(result["match_id"], result["status"])
        return int(result["status"] != "completed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
