"""Create a starter package. S1 accepts submissions, S2 is for local practice only."""
import argparse
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee import packages
from referee.deckbuild import S2, SUBMISSION_SEASONS


def scaffold(season, track, slug, *, written_by=None, model=None, tool=None, description=None):
    relative = f"submissions/{season}/{slug}"
    season_id, _ = packages.check_submission_path(relative)
    target = ROOT / relative
    if target.parent.resolve() != target.parent:
        raise ValueError("submissions and season directories must not be symlinks")
    if track == "code":
        files = {"bot.cpp": (ROOT / "workspace/cpp/template.cpp").read_bytes()}
    elif track == "model":
        template = ROOT / "workspace/templates/onnx"
        files = {name: (template / name).read_bytes() for name in ("bot.py", "policy.onnx")}
    else:
        raise ValueError("track must be code or model")
    # Start from the packaged track metadata, but clear template authorship defaults so no stale model leaks.
    metadata = json.loads((ROOT / "submissions/_example/s1" / track / "meta.json").read_bytes())
    metadata["name"] = slug.partition("__")[2]
    metadata["written_by"] = written_by or ("ai" if model else "human")
    metadata["model"] = model
    metadata["tool"] = tool
    if description is not None:
        metadata["description"] = description
    files["meta.json"] = (json.dumps(metadata, ensure_ascii=False, indent=2) + "\n").encode()
    if season_id == S2:
        files["deck.json"] = (ROOT / "submissions/_example/s2/one-trick/deck.json").read_bytes()
    packages.inspect(files, require_profile=True, season=season_id)

    with TemporaryDirectory(dir=target.parent) as temp:
        staged = Path(temp) / "package"
        packages.materialize(files, staged)
        # Reserve even an empty destination exclusively, then publish the complete package.
        target.mkdir()
        try:
            staged.replace(target)
        except OSError:
            target.rmdir()
            raise
    return target


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("season", choices=SUBMISSION_SEASONS)
    parser.add_argument("track", choices=("code", "model"))
    parser.add_argument("slug", metavar="LOGIN__BOT", help="GitHub login and bot slug")
    parser.add_argument("--written-by", choices=("human", "ai", "human+ai"),
                        help="authorship mode (defaults to 'ai' if --model is set, else 'human')")
    parser.add_argument("--model", help="AI model version (and thinking tier, e.g. 'Claude Opus (high)')")
    parser.add_argument("--tool", help="CLI / IDE tool name (e.g. 'Claude Code', 'Cursor')")
    parser.add_argument("--description", help="one-line strategy description")
    args = parser.parse_args(argv)
    try:
        path = scaffold(args.season, args.track, args.slug, written_by=args.written_by,
                        model=args.model, tool=args.tool, description=args.description)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    if args.season == "s2":
        print("S2 暂未开放。此包仅供本地练习。", file=sys.stderr)
    print(f"Created and validated {path.relative_to(ROOT)}")
    if not args.model and not args.written_by:
        print("Update meta.json with your authorship, model, tools and sources (if AI-assisted, set written_by to ai or human+ai and fill model).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
