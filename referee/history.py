"""Transfer immutable PR results and formal match shards to the Release ledger."""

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
    "competition", "lineups",
}
PUBLIC_BOT = {"track", "name", "entrypoint", "method", "sha256", "pr", "commit", "author", "slug", "official", "submission_path",
              "event_entrant", *packages.PROFILE_FIELDS}
ASSET = re.compile(r"pr-([1-9][0-9]*)-([0-9a-f]{40})\.zip")


def _asset_identity(path, pr=None, head=None):
    match = ASSET.fullmatch(path.name)
    if match is None:
        raise ValueError("expected release asset pr-<number>-<head SHA>.zip")
    asset_pr, asset_head = int(match[1]), match[2]
    if (pr is not None and pr != asset_pr) or (head is not None and head != asset_head):
        raise ValueError("archive filename disagrees with the approved PR")
    return asset_pr, asset_head


def _version(blob, pr, head, author, *, series=False):
    value = json.loads(blob)
    if not isinstance(value, dict) or value != portal.version_record(value):
        raise ValueError("expected a public version record")
    login = value.get("author")
    if ("event_entrant" in value or type(value.get("pr")) is not int or value["pr"] != pr or value.get("commit") != head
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
    if slug or "submission_path" in value:
        packages.submission_source(value)
    if series:
        if (not slug or "track" not in value or not SHA256.fullmatch(value.get("sha256", ""))
                or any(not isinstance(value.get(field), str) or not value[field]
                       for field in ("name", "method"))):
            raise ValueError("invalid finalized series identity")
        return value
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


def opening_opponent_matches(bot, game, season):
    """Bind an opening entrant to the frozen S1 opponent assignment in a PR game."""
    key = (game or {}).get("opponent", "")
    frozen = (game or {}).get("opponent_version")
    if "event_entrant" not in bot and not (isinstance(key, str) and key.startswith("entrant:")):
        return not isinstance(frozen, dict) or "event_entrant" not in frozen
    if season != portal.PREVIEW_SEASON or not isinstance(frozen, dict) or set(frozen) != {"event_entrant", "sha256"}:
        return False
    identifier, sha256 = frozen["event_entrant"], frozen["sha256"]
    return (isinstance(identifier, str) and packages.BOT_SLUG.fullmatch(identifier) is not None
            and key == "entrant:" + identifier
            and isinstance(sha256, str) and SHA256.fullmatch(sha256) is not None
            and bot.get("track") == "code"
            and not any(field in bot for field in ("pr", "commit", "author", "slug", "submission_path", "official"))
            and all(bot.get(field) == expected for field, expected in frozen.items()))


def _receipt(path, version, *, game=None):
    value = records.read_receipt(path)
    required = {"schema", "match_id", "sha256", "spec", "status"}
    public = {"result", "fault", "metrics", "transcript_sha256", "replay"}
    if set(value) - required - public:
        raise ValueError("unexpected receipt fields")
    spec = value["spec"]
    if set(spec) - PUBLIC_SPEC or len(spec["bots"]) != 2 or any(set(bot) - PUBLIC_BOT for bot in spec["bots"]):
        raise ValueError("unexpected match specification fields")
    seat = 0 if game is None else game["challenger_seat"]
    submitter = spec["bots"][seat]
    opponent_bot = spec["bots"][1 - seat]
    if "event_entrant" in submitter:
        raise ValueError("a PR submission cannot claim an S1 opening entrant identity")
    if not opening_opponent_matches(opponent_bot, game, spec.get("season")):
        raise ValueError("S1 opening opponent differs from the frozen assignment")
    fields = ("pr", "commit", "author", "slug", "sha256", "name", "method")
    expected = "completed" if version["status"] == "completed" else "bot_fault"
    # Season-free receipts predate S1. Bind their version to the original preview season.
    receipt_season = spec.get("season", portal.LEGACY_PREVIEW_SEASON)
    version_season = version.get("season", portal.LEGACY_PREVIEW_SEASON)
    if game is None:
        aligned = value["match_id"] == version["match_id"] and value["status"] == expected
    else:
        aligned = (spec.get("competition") == game and spec.get("seed") == game["seed"]
                   and _decks_match(spec, version, game)
                   and all(submitter.get(key) == version.get(key) for key in packages.PROFILE_FIELDS))
        opponent = game.get("opponent_version")
        if isinstance(opponent, dict):
            aligned = aligned and all(spec["bots"][1 - seat].get(key) == content
                                      for key, content in opponent.items()
                                      if key in ("sha256", "official", "commit", "pr", "slug", "author", "submission_path"))
    if (not aligned or receipt_season != version_season
            or spec.get("runtime") != "docker"
            or submitter.get("submission_path") != version.get("submission_path")
            or submitter.get("track") != version.get("track")
            or any(key not in version or submitter.get(key) != version[key] for key in fields)):
        raise ValueError("receipt disagrees with the approved version")
    if REPLAY in _required_members(value) and "replay" not in value:
        raise ValueError("published replay is missing from the receipt")
    return value



def _decks_match(spec, version, game):
    for seat, choice in enumerate(game["deck_ids"]):
        if isinstance(choice, str):
            if spec["deck_ids"][seat] != choice:
                return False
            continue
        if type(choice) is not int or not 0 <= choice < 5:
            return False
        deck = spec["decks"][seat]
        fingerprint = records.digest(deck)
        if spec["deck_ids"][seat] != "custom-" + fingerprint or spec["deck_versions"][seat] != fingerprint:
            return False
        if seat == game["challenger_seat"]:
            own_decks = version.get("lineup", {}).get("decks", [])
            if len(own_decks) not in (1, 5) or own_decks[choice % len(own_decks)] != deck:
                return False
    return True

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

    _import_entries(runtime, entries)
    return version


def _import_entries(runtime, entries, *, manifest_path=None, manifest=None):
    with records.lock(runtime / "publication"):
        if manifest_path is not None:
            for existing in manifest_path.parent.glob("*.json"):
                saved = json.loads(existing.read_bytes())
                if any(saved[key] != manifest[key] for key in ("plan_hash", "version", "shards")):
                    raise ValueError("mixed stage plans for the same approved head")
        for path, blob in entries.items():
            if path.exists() and path.read_bytes() != blob:
                raise ValueError(f"archived result conflicts with {path}")
        for path, blob in entries.items():
            if not path.exists():
                records.atomic(path, blob)


STAGE_ASSET = re.compile(r"pr-([1-9][0-9]*)-([0-9a-f]{40})-(preview|merged)-([0-5])-of-([2-6])\.zip")
STAGE_MEMBER = re.compile(r"matches/([0-9a-f]{64})/(receipt\.json|replay\.json\.gz)")
MANIFEST = "manifest.json"
STAGE_LIMIT = 128 * 1024**2
MANIFEST_LIMIT = 2 * 1024**2
STAGE_COUNTS = {"s1-preview": (144, 600), "s2-deckbuild": (120, 300)}


def _stage_identity(path, pr, head, stage, shard):
    match = STAGE_ASSET.fullmatch(path.name)
    if not match:
        raise ValueError("expected pr-<number>-<head SHA>-<stage>-<shard>-of-<shards>.zip")
    actual = (int(match[1]), match[2], match[3], (int(match[4]), int(match[5])))
    if any(requested is not None and requested != found for requested, found in
           zip((pr, head, stage, shard), actual, strict=True)):
        raise ValueError("archive filename disagrees with the approved stage")
    index, count = actual[-1]
    allowed = (2, 3, 4) if actual[2] == "preview" else (6,)
    if count not in allowed or not 0 <= index < count:
        raise ValueError("invalid shard for this stage")
    return actual


def _validate_game(game, expected_phase):
    if (not isinstance(game, dict) or game.get("phase") != expected_phase
            or not isinstance(game.get("schedule_id"), str) or not game["schedule_id"]
            or type(game.get("challenger_seat")) is not int or game["challenger_seat"] not in (0, 1)
            or type(game.get("seed")) is not int or not 61001 <= game["seed"] < 2**31
            or not isinstance(game.get("deck_ids"), list) or len(game["deck_ids"]) != 2):
        raise ValueError("invalid formal schedule row")


def _plan(plan, pr, head, author, stage):
    version = portal.version_record(plan["version"])
    version = _version(records.canonical(version), pr, head, author, series=True)
    preview, total = STAGE_COUNTS[portal.published_season(version)]
    expected_count = preview if stage == "preview" else total
    if len(plan["games"]) != expected_count:
        raise ValueError(f"{stage} requires {expected_count} games")
    games = []
    unique = set()
    for i, row in enumerate(plan["games"]):
        game = {key: item for key, item in row.items() if key != "match_id"}
        _validate_game(game, "pr" if i < preview else "full")
        if game["schedule_id"] in unique:
            raise ValueError("duplicate schedule ID")
        unique.add(game["schedule_id"])
        mid = row.get("match_id")
        if mid is not None and (not isinstance(mid, str) or not SHA256.fullmatch(mid)):
            raise ValueError("invalid planned match ID")
        games.append({"index": i, "competition": game, **({"match_id": mid} if mid else {})})
    # Match IDs for reused PR games are verified separately. The scheduled rows are immutable.
    plan_hash = records.digest([row["competition"] for row in games])
    return version, games, plan_hash


def _shard(shard):
    index, total = shard
    return {"shard": index, "shards": total}


def _stage_path(runtime, pr, head, stage):
    return runtime / "stages" / f"pr-{pr}-{head}" / stage


def _validate_shard(manifest, pr, head, author, stage, shard, plan):
    if (not isinstance(manifest, dict) or set(manifest) != {
            "plan_hash", "shard", "shards", "version", "games", "stage"} or manifest["stage"] != stage
            or any(manifest[key] != val for key, val in _shard(shard).items())
            or not SHA256.fullmatch(manifest["plan_hash"])):
        raise ValueError("invalid shard manifest")
    version = _version(records.canonical(manifest["version"]), pr, head, author, series=True)
    preview, total = STAGE_COUNTS[portal.published_season(version)]
    index, count = shard
    indices = list(range(index, preview if stage == "preview" else total, count))
    games = manifest["games"]
    if [row["index"] for row in games] != indices:
        raise ValueError("archive is missing scheduled games")
    ids, slots = set(), set()
    for row in games:
        if (set(row) != {"index", "match_id", "competition"} or
                not SHA256.fullmatch(row["match_id"]) or row["match_id"] in ids):
            raise ValueError("invalid or repeated match reference")
        _validate_game(row["competition"], "pr" if row["index"] < preview else "full")
        slot = row["competition"]["schedule_id"]
        if slot in slots:
            raise ValueError("repeated schedule ID")
        ids.add(row["match_id"])
        slots.add(slot)
    if plan is not None:
        planned_version, planned_games, plan_hash = _plan(plan, pr, head, author, stage)
        if version != planned_version or manifest["plan_hash"] != plan_hash:
            raise ValueError("archive does not match the trusted stage plan")
        for row, planned in zip(games, planned_games[index::count], strict=True):
            if any(row.get(key) != val for key, val in planned.items()):
                raise ValueError("receipt was not scheduled in the trusted stage plan")
    return version


def _stage_receipts(runtime, version):
    for path in sorted((runtime / "matches").glob("*/receipt.json")):
        if path.stat().st_size > MEMBER_LIMITS[RECEIPT]:
            raise ValueError("receipt exceeds the archive limit")
        receipt = records.read_receipt(path)
        spec = receipt["spec"]
        game = spec.get("competition")
        if game and "schedule_id" in game:
            bot = spec["bots"][game["challenger_seat"]]
            if bot.get("commit") == version["commit"] and bot.get("pr") == version["pr"]:
                yield game["schedule_id"], path, game


def pack_stage(runtime, output, pr, head, author, *, stage, plan, shard):
    """Seal one shard from the trusted plan and finalized per-game receipts."""
    _stage_identity(output, pr, head, stage, shard)
    version, games, plan_hash = _plan(plan, pr, head, author, stage)
    paths = {}
    index, count = shard
    expected = {row["competition"]["schedule_id"]: row for row in games[index::count]}
    for key, path, game in _stage_receipts(runtime, version):
        row = expected.get(key)
        if row and row["competition"] == game and row.get("match_id", path.parent.name) == path.parent.name:
            if key in paths:
                raise ValueError(f"multiple finalized receipts for {key}")
            paths[key] = path
    if paths.keys() != expected.keys():
        raise ValueError(f"missing {len(expected) - len(paths)} finalized shard receipts")

    manifest = {
        "plan_hash": plan_hash, **_shard(shard), "version": version, "stage": stage,
        "games": [{**row, "match_id": paths[key].parent.name} for key, row in expected.items()],
    }
    _validate_shard(manifest, pr, head, author, stage, shard, plan)
    buffer = io.BytesIO()
    uncompressed = 0
    with ZipFile(buffer, "w") as archive:
        manifest_blob = records.canonical(manifest) + b"\n"
        if len(manifest_blob) > MANIFEST_LIMIT:
            raise ValueError("manifest exceeds archive limit")
        archive.writestr(ZipInfo(MANIFEST), manifest_blob)
        for key, row in expected.items():
            path = paths[key]
            receipt = _receipt(path, version, game=row["competition"])
            members = {RECEIPT: records.canonical(receipt) + b"\n"}
            if REPLAY in _required_members(receipt):
                members[REPLAY] = _public_replay(path.parent / REPLAY, receipt)
            for name, blob in members.items():
                uncompressed += len(blob)
                if uncompressed > STAGE_LIMIT:
                    raise ValueError("shard exceeds archive limit")
                archive.writestr(ZipInfo(f"matches/{receipt['match_id']}/{name}"), blob)
    blob = buffer.getvalue()
    if len(blob) > STAGE_LIMIT:
        raise ValueError("shard exceeds archive limit")
    if output.exists():
        if output.read_bytes() != blob:
            raise ValueError(f"archived result conflicts with {output}")
    else:
        records.atomic(output, blob)
    return manifest


def restore_stage(runtime, bundle, pr=None, head=None, author=None, *, stage=None, plan=None, shard=None):
    """Import only bounded, verified public records, then expose the shard manifest."""
    pr, head, stage, shard = _stage_identity(bundle, pr, head, stage, shard)
    if bundle.stat().st_size > STAGE_LIMIT:
        raise ValueError("shard exceeds archive limit")
    entries = {}
    with ZipFile(bundle) as archive:
        infos = archive.infolist()
        names = {info.filename for info in infos}
        if MANIFEST not in names or len(infos) != len(names) or len(infos) > 601:
            raise ValueError("invalid or duplicate shard member")
        size = 0
        for info in infos:
            match = STAGE_MEMBER.fullmatch(info.filename)
            limit = MANIFEST_LIMIT if info.filename == MANIFEST else MEMBER_LIMITS[match[2]] if match else 0
            mode = stat.S_IFMT(info.external_attr >> 16)
            size += info.file_size
            if (not limit or info.file_size > limit or size > STAGE_LIMIT or
                    mode not in (0, stat.S_IFREG) or info.compress_type != ZIP_STORED):
                raise ValueError(f"invalid release archive member: {info.filename}")
        manifest = json.loads(archive.read(MANIFEST))
        version = _validate_shard(manifest, pr, head, author, stage, shard, plan)
        names.remove(MANIFEST)
        with TemporaryDirectory() as temporary:
            for row in manifest["games"]:
                mid = row["match_id"]
                folder = Path(temporary) / mid
                folder.mkdir()
                path = folder / RECEIPT
                member = f"matches/{mid}/{RECEIPT}"
                if member not in names:
                    raise ValueError("archive is missing a scheduled receipt")
                names.remove(member)
                path.write_bytes(archive.read(member))
                receipt = _receipt(path, version, game=row["competition"])
                target = runtime / "matches" / mid
                if REPLAY in _required_members(receipt):
                    member = f"matches/{mid}/{REPLAY}"
                    if member not in names:
                        raise ValueError("archive is missing a published replay")
                    names.remove(member)
                    path = folder / REPLAY
                    path.write_bytes(archive.read(member))
                    entries[target / REPLAY] = _public_replay(path, receipt)
                entries[target / RECEIPT] = records.canonical(receipt) + b"\n"
        if names:
            raise ValueError("shard has additional public records")
    target = _stage_path(runtime, pr, head, stage) / f"{shard[0]}-of-{shard[1]}.json"
    entries[target] = records.canonical(manifest) + b"\n"
    _import_entries(runtime, entries, manifest_path=target, manifest=manifest)
    return manifest


def stage_manifest(runtime, pr, head, stage):
    """Read a fully imported stage in the original trusted plan order."""
    paths = sorted(_stage_path(runtime, pr, head, stage).glob("*.json"))
    if not paths:
        return None
    manifests = [json.loads(path.read_bytes()) for path in paths]
    first = manifests[0]
    count = first["shards"]
    if any((entry["plan_hash"], entry["version"], entry["shards"]) !=
           (first["plan_hash"], first["version"], count) for entry in manifests):
        raise ValueError("mixed stage plans for the same approved head")
    if {entry["shard"] for entry in manifests} != set(range(count)):
        return None
    rows = sorted((row for entry in manifests for row in entry["games"]), key=lambda row: row["index"])
    if (len({row["competition"]["schedule_id"] for row in rows}) != len(rows) or
            len({row["match_id"] for row in rows}) != len(rows) or
            records.digest([row["competition"] for row in rows]) != first["plan_hash"]):
        raise ValueError("complete stage differs from its trusted plan")
    manifest = {"version": first["version"], "games": [
        {**row["competition"], "match_id": row["match_id"]} for row in rows
    ]}
    if stage == "merged":
        preview = stage_manifest(runtime, pr, head, "preview")
        if preview is None:
            return None
        if manifest["games"][:len(preview["games"])] != preview["games"]:
            raise ValueError("merged results do not reuse the approved receipts")
        fields = ("author", "season", "slug", "track", "sha256", "submission_path")
        if any(manifest["version"].get(key) != preview["version"].get(key) for key in fields):
            raise ValueError("preview and merged stages have different versions")
    return manifest



def series_for(runtime, stage):
    for path in sorted((runtime / "stages").glob(f"pr-*/{stage}")):
        _, pr, head = path.parent.name.split("-", 2)
        manifest = stage_manifest(runtime, int(pr), head, stage)
        if manifest is not None:
            yield manifest

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for command in ("pack", "restore", "pack-stage", "restore-stage"):
        pack_command = command.startswith("pack")
        sub = commands.add_parser(command)
        sub.add_argument("--runtime", required=True, type=Path)
        sub.add_argument("--pr", type=int, required=pack_command)
        sub.add_argument("--head", required=pack_command)
        sub.add_argument("--author", required=pack_command)
        sub.add_argument("--output" if pack_command else "--bundle", required=True, type=Path)
        if command.endswith("-stage"):
            sub.add_argument("--stage", choices=("preview", "merged"), required=pack_command)
            sub.add_argument("--plan", type=Path, required=pack_command)
            sub.add_argument("--shard", required=pack_command)
    args = parser.parse_args()
    operations = {"pack": pack, "restore": restore, "pack-stage": pack_stage,
                  "restore-stage": restore_stage}
    kwargs = {}
    if args.command.endswith("-stage"):
        shard = tuple(map(int, args.shard.split("/"))) if args.shard else None
        kwargs = {"plan": json.loads(args.plan.read_bytes()) if args.plan else None,
                  "stage": args.stage, "shard": shard}
    path = args.output if args.command.startswith("pack") else args.bundle
    result = operations[args.command](args.runtime, path, args.pr, args.head, args.author, **kwargs)
    print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()
