"""Validate a submission package and optionally play a full test game."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.deckbuild import S0, S2
from referee.evaluate import evaluate
from referee.packages import check_submission_slug, directory, inspect
from referee.submission import trial_opponent


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="submissions/<GitHub login>__<bot slug>")
    parser.add_argument("--author", help="check the submission against this GitHub login")
    parser.add_argument("--smoke", action="store_true", help="play a full test game against a baseline")
    parser.add_argument("--local", action="store_true", help="run --smoke with host Python or g++ for trusted bots")
    args = parser.parse_args(argv)

    if args.local and not args.smoke:
        parser.error("--local requires --smoke")
    parent = args.package.parent
    if parent.is_symlink() or parent.resolve() != ROOT / "submissions":
        parser.error("submission must be directly under this checkout's submissions/ directory")
    try:
        check_submission_slug(args.package.name, args.author)
        files = directory(args.package)
        metadata = inspect(files)
    except ValueError as error:
        parser.error(str(error))

    print(json.dumps(metadata, ensure_ascii=False))
    if not args.smoke:
        return 0
    season = S2 if "deck.json" in files else S0
    result = evaluate(
        [(files, {}), trial_opponent(metadata.get("track"))], ["p01", "p01"], 1,
        local=args.local, season=season,
    )
    print(result["match_id"], result["status"])
    if result["status"] == "bot_fault":
        fault = result["fault"]
        print(f"seat {fault['seat']}: {fault['code']}", file=sys.stderr)
    return int(result["status"] != "completed")


if __name__ == "__main__":
    sys.exit(main())
