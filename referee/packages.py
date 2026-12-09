"""Read-only package preflight. PR inputs are read as Git blobs, never checked out."""
import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
from pathlib import Path, PurePosixPath

MAX_BYTES = 100 * 1024**2
MAX_FILES = 256
SUFFIXES = {".py", ".json", ".txt", ".md", ".onnx", ".pt", ".npz", ".npy"}
FIELDS = ("name", "entrypoint", "method", "code_source", "license")
HEX = re.compile(r"[0-9a-f]{40}")
GITHUB_LOGIN = re.compile(r"(?=.{1,39}$)[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*")
BOT_SLUG = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}")


def check_submission_slug(slug, author=None):
    if author is not None and not GITHUB_LOGIN.fullmatch(author):
        raise ValueError("invalid GitHub author")
    login, separator, bot = slug.partition("__")
    if not separator or not GITHUB_LOGIN.fullmatch(login) or not BOT_SLUG.fullmatch(bot):
        raise ValueError("expected submissions/<GitHub login>__<bot slug>")
    if author is not None and login.lower() != author.lower():
        raise ValueError("submission directory must match the GitHub author")


def check_name(name):
    parts = name.split("/")
    if (len(parts) > 8 or len(name) > 240 or
            any(not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]*", part) for part in parts)):
        raise ValueError(f"unsupported path: {name!r}")


def check_files(entries):
    total = 0
    if not 1 <= len(entries) <= MAX_FILES:
        raise ValueError("file count exceeds package limits")
    for name, size in entries.items():
        check_name(name)
        if (PurePosixPath(name).suffix not in SUFFIXES and
                PurePosixPath(name).name not in {"LICENSE", "NOTICE"}):
            raise ValueError(f"unsupported file type: {name}")
        if PurePosixPath(name).name in {"requirements.txt", "setup.py"}:
            raise ValueError("the runtime provides all dependencies")
        total += size
    if total > MAX_BYTES:
        raise ValueError("package exceeds 100 MiB")


def inspect(files):
    check_files({k: len(v) for k, v in files.items()})
    meta = json.loads(files.get("meta.json", b"null"))
    if not isinstance(meta, dict) or not all(
        isinstance(meta.get(k), str) and 0 < len(meta[k].strip()) <= 2048 for k in FIELDS
    ):
        raise ValueError("incomplete meta.json")
    if meta["entrypoint"] not in files or not meta["entrypoint"].endswith(".py"):
        raise ValueError("entrypoint must name a packaged Python file")
    if "weights_source" not in meta or not (
        meta["weights_source"] is None or isinstance(meta["weights_source"], str)
    ):
        raise ValueError("weights_source must be text or null")
    if any(k.endswith((".onnx", ".pt", ".npz", ".npy")) for k in files) and not (
        meta["weights_source"] or ""
    ).strip():
        raise ValueError("weights or numeric assets require a source")
    digest = hashlib.sha256()
    for name, data in sorted(files.items()):
        if data.startswith(b"version https://git-lfs.github.com/spec/v1"):
            raise ValueError(f"LFS pointer without asset: {name}")
        digest.update(name.encode() + b"\0" + hashlib.sha256(data).digest())
    if "deck.json" in files:
        from .deckbuild import submitted_deck
        submitted_deck(files["deck.json"])
    return {"name": meta["name"], "entrypoint": meta["entrypoint"], "method": meta["method"],
            "sha256": digest.hexdigest()}


def directory(path):
    if path.is_symlink() or not path.is_dir():
        raise ValueError("expected a package directory")
    sizes = {}
    for item in path.rglob("*"):
        name = item.relative_to(path).as_posix()
        if "__pycache__" in item.relative_to(path).parts:
            continue
        info = item.lstat()
        if not stat.S_ISDIR(info.st_mode):
            if not stat.S_ISREG(info.st_mode):
                raise ValueError(f"non-regular package file: {name}")
            sizes[name] = info.st_size
    check_files(sizes)
    return {name: (path / name).read_bytes() for name in sizes}


def git(*args):
    return subprocess.check_output(["git", *args])


def submission_identity(base, head, author):
    if not HEX.fullmatch(base) or not HEX.fullmatch(head):
        raise ValueError("require full commit SHAs")
    changed = git("diff", "--no-renames", "--name-only", "-z", base + "..." + head)
    dirs = set()
    for raw in changed.rstrip(b"\0").split(b"\0"):
        name = raw.decode()
        parts = name.split("/")
        if len(parts) < 3 or parts[0] != "submissions":
            raise ValueError("PR may only change the author's submission")
        check_submission_slug(parts[1], author)
        dirs.add(parts[1])
    if len(dirs) != 1:
        raise ValueError("one submission per PR")
    slug = dirs.pop()
    deck_path = "submissions/" + slug + "/deck.json"
    from .deckbuild import S0, S2
    season = S2 if git("ls-tree", "-z", head, "--", deck_path) else S0
    return {"slug": slug, "author": author, "commit": head, "season": season}


def read_submission(identity):
    head, slug = identity["commit"], identity["slug"]
    listing = git("ls-tree", "-r", "-z", "-l", head + ":submissions/" + slug)
    blobs, sizes = {}, {}
    for record in listing.rstrip(b"\0").split(b"\0"):
        attrs, name = record.split(b"\t", 1)
        mode, kind, oid, size = attrs.split()
        if mode not in {b"100644", b"100755"} or kind != b"blob":
            raise ValueError("regular blobs required")
        sizes[name.decode()] = int(size)
        blobs[name.decode()] = oid.decode()
    check_files(sizes)
    files = {name: git("cat-file", "blob", oid) for name, oid in blobs.items()}
    version = inspect(files)
    return files, {**version, **identity}


def pull_request(base, head, author):
    return read_submission(submission_identity(base, head, author))


def materialize(files, dest):
    dest.mkdir(parents=True, exist_ok=False)
    dest.chmod(0o755)
    for name, data in files.items():
        path = dest / name
        path.parent.mkdir(parents=True, exist_ok=True)
        parent = path.parent
        while parent != dest:
            parent.chmod(0o755)
            parent = parent.parent
        path.write_bytes(data)
        path.chmod(0o644)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for opt in ("base", "head", "author"):
        parser.add_argument("--" + opt, required=True)
    args = parser.parse_args()
    _, version = pull_request(args.base, args.head, args.author)
    print(json.dumps(version, ensure_ascii=False))


if __name__ == "__main__":
    main()
