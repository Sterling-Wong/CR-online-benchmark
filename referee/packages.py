"""Read-only package preflight. PR inputs are read as Git blobs, never checked out."""
import argparse
import hashlib
import json
import re
import stat
import subprocess
from pathlib import Path, PurePosixPath

MAX_BYTES = 100 * 1024**2
MAX_FILES = 256
CODE_MAX_BYTES = 1024**2
CODE_MAX_FILES = 32
CODE_SUFFIXES = {".cpp", ".h", ".hpp", ".md", ".txt"}
MODEL_SUFFIXES = {".py", ".json", ".txt", ".md", ".onnx", ".pt", ".npz", ".npy"}
FIELDS = ("name", "entrypoint", "method", "code_source", "license")
PROFILE_FIELDS = ("written_by", "model", "tool", "description", "based_on")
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


def check_files(entries, track=None):
    suffixes = {None: CODE_SUFFIXES | MODEL_SUFFIXES, "code": CODE_SUFFIXES}.get(track, MODEL_SUFFIXES)
    total = 0
    if not 1 <= len(entries) <= MAX_FILES:
        raise ValueError("file count exceeds package limits")
    for name, size in entries.items():
        check_name(name)
        path = PurePosixPath(name)
        if (path.suffix not in suffixes and name not in {"meta.json", "deck.json", "decks.json"} and
                path.name not in {"LICENSE", "NOTICE"}):
            raise ValueError(f"unsupported file type: {name}")
        if track == "code" and path.suffix == ".cpp" and name != "bot.cpp":
            raise ValueError("code track supports one bot.cpp and optional headers")
        if path.name in {"requirements.txt", "setup.py"}:
            raise ValueError("the runtime provides all dependencies")
        total += size
    if entries.get("NOTES.md", 0) > 64 * 1024:
        raise ValueError("NOTES.md exceeds 64 KiB")
    if entries.get("meta.json", 0) > 16 * 1024:
        raise ValueError("meta.json exceeds 16 KiB")
    if track == "code" and (len(entries) > CODE_MAX_FILES or total > CODE_MAX_BYTES):
        raise ValueError("code package exceeds 1 MiB or 32 files")
    if total > MAX_BYTES:
        raise ValueError("package exceeds 100 MiB")


def inspect(files, *, allow_legacy=False, require_profile=False):
    sizes = {k: len(v) for k, v in files.items()}
    check_files(sizes)
    meta = json.loads(files.get("meta.json", b"null"))
    if not isinstance(meta, dict) or not all(
        isinstance(meta.get(k), str) and 0 < len(meta[k].strip()) <= 2048 for k in FIELDS
    ):
        raise ValueError("incomplete meta.json")
    track = meta.get("track")
    if track not in ("code", "model") and not (allow_legacy and "track" not in meta):
        raise ValueError("meta.json track must be code or model")
    check_files(sizes, track or "legacy")
    if track == "code":
        if meta["entrypoint"] != "bot.cpp" or "bot.cpp" not in files:
            raise ValueError("code entrypoint must be bot.cpp")
        if meta.get("weights_source") is not None:
            raise ValueError("code track forbids weights")
    elif meta["entrypoint"] not in files or not meta["entrypoint"].endswith(".py"):
        raise ValueError("entrypoint must name a packaged Python file")
    if track == "model" and not any(name.endswith(".onnx") for name in files):
        raise ValueError("model track requires a packaged ONNX model")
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
        if track == "code":
            try:
                data.decode("utf-8")
            except UnicodeDecodeError as exc:
                raise ValueError(f"code track expects UTF-8 text: {name}") from exc
            if b"\x00" in data:
                raise ValueError(f"binary content in code package: {name}")
        if data.startswith(b"version https://git-lfs.github.com/spec/v1"):
            raise ValueError(f"LFS pointer without asset: {name}")
        digest.update(name.encode() + b"\0" + hashlib.sha256(data).digest())
    if "deck.json" in files or "decks.json" in files:
        from .deckbuild import submitted_lineup
        submitted_lineup(files)
    profile = {key: meta[key] for key in PROFILE_FIELDS if key in meta}
    if require_profile or profile:
        if profile.get("written_by") not in ("human", "ai", "human+ai"):
            raise ValueError("written_by must be human, ai or human+ai")
        for key in PROFILE_FIELDS[1:]:
            value = profile.get(key)
            if key in profile and value is None and key in ("based_on", "tool", "model"):
                if key != "model" or profile["written_by"] == "human":
                    continue
            if not isinstance(value, str) or not 0 < len(value.strip()) <= 512:
                raise ValueError(f"invalid or missing meta.json field: {key}")
    if "NOTES.md" in files:
        files["NOTES.md"].decode("utf-8")
    return {"name": meta["name"], "entrypoint": meta["entrypoint"], "method": meta["method"],
            **profile, **({"track": track} if track else {}), "sha256": digest.hexdigest()}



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
    deck_paths = [f"submissions/{slug}/{f}" for f in ("deck.json", "decks.json")]
    from .deckbuild import S1, S2
    season = S2 if git("ls-tree", "-z", head, "--", *deck_paths) else S1
    identity = {"slug": slug, "author": author, "commit": head, "season": season}
    # Even a rejected submission can be shown on its declared track.
    manifest = git("ls-tree", "-l", "-z", head, "--", f"submissions/{slug}/meta.json")
    if manifest:
        mode, kind, oid, size = manifest.split(b"\t", 1)[0].split()
        if mode in (b"100644", b"100755") and kind == b"blob" and int(size) <= 16 * 1024:
            try:
                meta = json.loads(git("cat-file", "blob", oid.decode()))
            except (ValueError, RecursionError):
                meta = None
            if isinstance(meta, dict) and meta.get("track") in ("code", "model"):
                identity["track"] = meta["track"]
    return identity


def read_submission(identity, *, require_profile=True):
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
    meta = git("cat-file", "blob", blobs["meta.json"]) if "meta.json" in blobs else b"null"
    manifest = json.loads(meta)
    if not isinstance(manifest, dict) or manifest.get("track") not in ("code", "model"):
        raise ValueError("meta.json track must be code or model")
    check_files(sizes, manifest["track"])
    files = {name: meta if name == "meta.json" else git("cat-file", "blob", oid)
             for name, oid in blobs.items()}
    version = inspect(files, require_profile=require_profile)
    return files, {**version, **identity}


def pull_request(base, head, author):
    files, version = read_submission(submission_identity(base, head, author))
    check_quota(base, version)
    return files, version


def check_quota(base, version):
    """The trusted base tree identifies the active author's S2 slot, including concurrent merges."""
    from .deckbuild import S2
    if version["season"] != S2:
        return
    exemptions = json.loads((Path(__file__).resolve().parents[1] / "seasons" / S2 /
                             "maintainers.json").read_bytes())
    author = version["author"].lower()
    if author in {login.lower() for login in exemptions}:
        return
    for entry in git("ls-tree", "--name-only", "-z", base, "submissions/").split(b"\0"):
        path = entry.decode()
        slug = path.rsplit("/", 1)[-1]
        if slug == version["slug"] or slug.partition("__")[0].lower() != author:
            continue
        if not git("ls-tree", base, "--", path + "/deck.json", path + "/decks.json"):
            continue
        manifest = json.loads(git("show", base + ":" + path + "/meta.json"))
        if manifest.get("track") == version["track"]:
            raise ValueError(f"S2 {version['track']} slot already belongs to {slug}; update that directory")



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
