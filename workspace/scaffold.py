"""Create and validate a starter submission for an open season and track."""
import argparse
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee import packages
from referee.deckbuild import S2, SUBMISSION_SEASONS


def scaffold(season, track, slug):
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
    # The packaged track examples declare the attribution for these starter files.
    metadata = json.loads((ROOT / "submissions/_example/s1" / track / "meta.json").read_bytes())
    metadata["name"] = slug.partition("__")[2]
    files["meta.json"] = (json.dumps(metadata, ensure_ascii=False, indent=2) + "\n").encode()
    if season_id == S2:
        files["deck.json"] = (ROOT / "seasons" / S2 / "example-deck.json").read_bytes()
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
    args = parser.parse_args(argv)
    try:
        path = scaffold(args.season, args.track, args.slug)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Created and validated {path.relative_to(ROOT)}")
    print("Update meta.json with your authorship, tools and sources as you adapt the starter.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
