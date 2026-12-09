"""Transfer one finalized PR version and its public match to the Release ledger."""

import argparse
import gzip
import io
import json
from pathlib import Path
import re
import stat
from tempfile import TemporaryDirectory
from zipfile import ZIP_STORED, ZipFile, ZipInfo

from . import packages, portal, records, replay

VERSION = "version.json"
RECEIPT = "receipt.json"
REPLAY = replay.FILE
MEMBER_LIMITS = {VERSION: 16 * 1024, RECEIPT: 1024 * 1024, REPLAY: 32 * 1024 * 1024}
ARCHIVE_LIMIT = sum(MEMBER_LIMITS.values()) + 4096
REPLAY_JSON_LIMIT = 128 * 1024 * 1024
SHA256 = re.compile(r"[0-9a-f]{64}")
PUBLIC_SPEC = {
    "season", "bots", "settings", "deck_ids", "decks", "deck_versions", "seed", "referee_sha256",
    "crforge_lock", "engine_build", "image", "runtime", "limits", "replay_public", "compiler", "seat_limits",
}
PUBLIC_BOT = {"track", "name", "entrypoint", "method", "sha256", "pr", "commit", "author", "slug", "official"}
ASSET = re.compile(r"pr-([1-9][0-9]*)-([0-9a-f]{40})\.zip")


def _asset_identity(path, pr=None, head=None):
    match = ASSET.fullmatch(path.name)
    if match is None:
        raise ValueError("expected release asset pr-<number>-<head SHA>.zip")
    asset_pr, asset_head = int(match[1]), match[2]
    if (pr is not None and pr != asset_pr) or (head is not None and head != asset_head):
        raise ValueError("archive filename disagrees with the approved PR")
    return asset_pr, asset_head


def _version(blob, pr, head, author):
    value = json.loads(blob)
    if not isinstance(value, dict) or value != portal.version_record(value):
        raise ValueError("expected a public version record")
    login = value.get("author")
    if (type(value.get("pr")) is not int or value["pr"] != pr or value.get("commit") != head
            or not isinstance(login, str) or not packages.GITHUB_LOGIN.fullmatch(login)
            or (author is not None and login != author)
            or portal.published_season(value) not in portal.SEASONS
            or type(value.get("updated_at")) is not int):
        raise ValueError("version identity disagrees with the approved PR")
    if "track" in value and value["track"] not in ("code", "model"):
        raise ValueError("invalid submission track")
    slug = value.get("slug")
    if not isinstance(slug, str):
        raise ValueError("expected a version slug")
    if slug:
        packages.check_submission_slug(slug, login)
    if "match_id" not in value:
        if value.get("status") != "failed" or value.get("reason") != "preflight_failed":
            raise ValueError("no finalized result to archive")
    elif (not isinstance(value["match_id"], str) or not SHA256.fullmatch(value["match_id"])
          or not slug or value.get("status") not in ("completed", "failed")):
        raise ValueError("invalid finalized match reference")
    return value


def _required_members(receipt):
    if receipt and receipt["status"] == "completed" and receipt["spec"].get("replay_public") is True:
        return {VERSION, RECEIPT, REPLAY}
    return {VERSION, RECEIPT} if receipt else {VERSION}


def _receipt(path, version):
    value = records.read_receipt(path)
    required = {"schema", "match_id", "sha256", "spec", "status"}
    public = {"result", "fault", "metrics", "transcript_sha256", "replay"}
    if set(value) - required - public:
        raise ValueError("unexpected receipt fields")
    spec = value["spec"]
    if set(spec) - PUBLIC_SPEC or len(spec["bots"]) != 2 or any(set(bot) - PUBLIC_BOT for bot in spec["bots"]):
        raise ValueError("unexpected match specification fields")
    submitter = spec["bots"][0]
    fields = ("pr", "commit", "author", "slug", "sha256", "name", "method")
    expected = "completed" if version["status"] == "completed" else "bot_fault"
    # Season-free receipts predate S1. Bind their version to the original preview season.
    receipt_season = spec.get("season", portal.LEGACY_PREVIEW_SEASON)
    version_season = version.get("season", portal.LEGACY_PREVIEW_SEASON)
    if (value["match_id"] != version["match_id"] or receipt_season != version_season
            or spec.get("runtime") != "docker" or value["status"] != expected
            or submitter.get("track") != version.get("track")
            or any(key not in version or submitter.get(key) != version[key] for key in fields)):
        raise ValueError("receipt disagrees with the approved version")
    if REPLAY in _required_members(value) and "replay" not in value:
        raise ValueError("published replay is missing from the receipt")
    return value


def _public_replay(path, receipt):
    if path.stat().st_size > MEMBER_LIMITS[REPLAY]:
        raise ValueError("compressed replay exceeds the archive limit")
    with gzip.open(path, "rb") as stream:
        if len(stream.read(REPLAY_JSON_LIMIT + 1)) > REPLAY_JSON_LIMIT:
            raise ValueError("expanded replay exceeds the archive limit")
    return replay.replay_bytes(path, receipt)


def _load_version(path):
    if path.stat().st_size > MEMBER_LIMITS[VERSION]:
        raise ValueError("version record exceeds the archive limit")
    return json.loads(path.read_bytes())


def pack(runtime, output, pr, head, author):
    """Create an archive from the evaluator's finalized public records."""
    _asset_identity(output, pr, head)
    version_file = runtime / "versions" / f"{output.stem}.json"
    version = records.canonical(portal.version_record(_load_version(version_file)))
    version = _version(version, pr, head, author)
    members = {VERSION: records.canonical(version) + b"\n"}

    if mid := version.get("match_id"):
        match_dir = runtime / "matches" / mid
        path = match_dir / RECEIPT
        if path.stat().st_size > MEMBER_LIMITS[RECEIPT]:
            raise ValueError("receipt exceeds the archive limit")
        receipt = _receipt(path, version)
        members[RECEIPT] = records.canonical(receipt) + b"\n"
        if REPLAY in _required_members(receipt):
            members[REPLAY] = _public_replay(match_dir / REPLAY, receipt)

    buffer = io.BytesIO()
    with ZipFile(buffer, "w") as bundle:
        for name, blob in members.items():
            if len(blob) > MEMBER_LIMITS[name]:
                raise ValueError(f"{name} exceeds the archive limit")
            bundle.writestr(ZipInfo(name), blob)
    blob = buffer.getvalue()
    if output.exists():
        if output.read_bytes() != blob:
            raise ValueError(f"archived result conflicts with {output}")
    else:
        records.atomic(output, blob)
    return version


def _read_bundle(path):
    if path.stat().st_size > ARCHIVE_LIMIT:
        raise ValueError("release archive exceeds the size limit")
    with ZipFile(path) as bundle:
        infos = bundle.infolist()
        names = {info.filename for info in infos}
        if VERSION not in names or len(names) != len(infos) or names - MEMBER_LIMITS.keys():
            raise ValueError("unexpected or duplicate release archive member")
        for info in infos:
            mode = stat.S_IFMT(info.external_attr >> 16)
            if (mode not in (0, stat.S_IFREG) or info.compress_type != ZIP_STORED
                    or info.file_size > MEMBER_LIMITS[info.filename]):
                raise ValueError(f"invalid release archive member: {info.filename}")
        return {info.filename: bundle.read(info) for info in infos}


def restore(runtime, bundle, pr=None, head=None, author=None):
    """Validate and import an immutable archive into records.publish_site's ledger."""
    pr, head = _asset_identity(bundle, pr, head)
    members = _read_bundle(bundle)
    version = _version(members[VERSION], pr, head, author)
    entries = {}

    if mid := version.get("match_id"):
        if RECEIPT not in members:
            raise ValueError("release archive is missing its receipt")
        with TemporaryDirectory() as temporary:
            stage = Path(temporary) / mid
            stage.mkdir()
            path = stage / RECEIPT
            path.write_bytes(members[RECEIPT])
            receipt = _receipt(path, version)
            if members.keys() != _required_members(receipt):
                raise ValueError("release archive has unexpected public records")
            if REPLAY in members:
                path = stage / REPLAY
                path.write_bytes(members[REPLAY])
                entries[runtime / "matches" / mid / REPLAY] = _public_replay(path, receipt)
        entries[runtime / "matches" / mid / RECEIPT] = records.canonical(receipt) + b"\n"
    elif members.keys() != {VERSION}:
        raise ValueError("release archive has unexpected public records")
    entries[runtime / "versions" / f"{bundle.stem}.json"] = records.canonical(version) + b"\n"

    with records.lock(runtime / "publication"):
        for path, blob in entries.items():
            if path.exists() and path.read_bytes() != blob:
                raise ValueError(f"archived result conflicts with {path}")
        for path, blob in entries.items():
            if not path.exists():
                records.atomic(path, blob)
    return version


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for command in ("pack", "restore"):
        sub = commands.add_parser(command)
        sub.add_argument("--runtime", required=True, type=Path)
        sub.add_argument("--pr", type=int, required=command == "pack")
        sub.add_argument("--head", required=command == "pack")
        sub.add_argument("--author", required=command == "pack")
    commands.choices["pack"].add_argument("--output", required=True, type=Path)
    commands.choices["restore"].add_argument("--bundle", required=True, type=Path)
    args = parser.parse_args()
    operation = pack if args.command == "pack" else restore
    path = args.output if args.command == "pack" else args.bundle
    result = operation(args.runtime, path, args.pr, args.head, args.author)
    print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()
