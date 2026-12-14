"""Classify changes using trusted Git trees, without checking out a PR head."""
import os
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from referee import deckbuild, packages


def is_submission(base, head, internal):
    if not internal:
        return True
    changed = packages.git("diff", "--no-renames", "--name-only", "-z", base + "..." + head)
    paths = {p for p in changed.split(b"\0") if re.match(rb"^submissions/(s[12]/)?[^/]+__[^/]+/", p)}
    if not paths:
        return False

    # Only retire a complete release trial copied from a closed season's example.
    package = next(iter(paths)).decode().rsplit("/", 1)[0]
    if (deckbuild.S2 in deckbuild.OPEN_SEASONS
            or not re.fullmatch(r"submissions/s2/[A-Za-z0-9-]+__release-trial", package)
            or paths != {f"{package}/{name}".encode() for name in ("bot.cpp", "deck.json", "meta.json")}
            or packages.git("ls-tree", "-z", head, "--", package)):
        return True
    start = packages.git("merge-base", base, head).decode().strip()
    files, _ = packages.read_git_package(start, package, season=deckbuild.S2)
    example, _ = packages.read_git_package(start, "submissions/_example/s2/one-trick", season=deckbuild.S2)
    files.pop("meta.json")
    example.pop("meta.json")
    if files != example:
        return True
    print(f"Verified full removal of archived S2 example {package}", file=sys.stderr)
    return False


if __name__ == "__main__":
    submission = is_submission(os.environ["BASE_SHA"], os.environ["HEAD_SHA"], os.environ["INTERNAL"] == "true")
    print("submission=" + str(submission).lower())
