"""Transfer a verified stage as one immutable Release asset, including all matrix shards."""
import argparse
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory
from zipfile import ZIP_STORED, ZipFile

from .history import STAGE_LIMIT, restore_stage

NAME = re.compile(r"(pr-([1-9][0-9]*)-([0-9a-f]{40})-(preview|merged))\.zip")


def parts(bundle):
    match = NAME.fullmatch(bundle.name)
    if not match:
        raise ValueError("invalid ranked Release filename")
    count = 4 if match[4] == "preview" else 6
    names = [f"{match[1]}-{i}-of-{count}.zip" for i in range(count)]
    return int(match[2]), match[3], match[4], names


def pack(bundle, shards):
    _, _, _, names = parts(bundle)
    with ZipFile(bundle, "x", compression=ZIP_STORED) as archive:
        for name in names:
            archive.write(shards / name, name)


def restore(bundle, runtime):
    pr, head, stage, names = parts(bundle)
    if bundle.stat().st_size > len(names) * STAGE_LIMIT + 65536:
        raise ValueError("ranked Release exceeds its size limit")
    with TemporaryDirectory() as temporary, ZipFile(bundle) as archive:
        if sorted(archive.namelist()) != names:
            raise ValueError("missing or duplicate Release shard")
        for i, name in enumerate(names):
            info = archive.getinfo(name)
            if info.file_size > STAGE_LIMIT or info.compress_type != ZIP_STORED:
                raise ValueError("invalid Release shard")
            path = Path(temporary) / name
            with archive.open(info) as source, path.open("wb") as dest:
                shutil.copyfileobj(source, dest)
            restore_stage(runtime, path, pr, head, stage=stage, shard=(i, len(names)))
            path.unlink()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for name, directory in (("pack", "shards"), ("restore", "runtime")):
        sub = commands.add_parser(name)
        sub.add_argument("--bundle", required=True, type=Path)
        sub.add_argument("--" + directory, required=True, type=Path)
    args = parser.parse_args()
    if args.command == "pack":
        pack(args.bundle, args.shards)
    else:
        restore(args.bundle, args.runtime)
