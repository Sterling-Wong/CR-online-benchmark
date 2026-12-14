"""Prepare and restore the single, explicitly approved S1 opening event."""
import argparse
from datetime import date, datetime, timezone
import hashlib
import json
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from engine.season import load_season
from . import anchors, packages, records, replay, s1_event, s1_event_plan
from .deckbuild import S1

OPENING = records.ROOT / "seasons" / S1 / "opening"
MEMBER = re.compile(r"matches/[0-9a-f]{64}/(receipt\.json|replay\.json\.gz)")


def load_entrant(identifier, sha256):
    """Ranked and finals shards only need the frozen source tree in the trusted checkout."""
    if not packages.BOT_SLUG.fullmatch(identifier):
        raise ValueError("invalid S1 opening entrant")
    files = packages.directory(OPENING / "entrants" / identifier)
    version = packages.inspect(files, require_profile=True, season=S1)
    if version["track"] != "code" or version["sha256"] != sha256:
        raise ValueError("S1 opening package differs from the frozen version")
    return files, {"event_entrant": identifier}


def _check_plan(plan):
    ids = [row["id"] for row in plan["roster"]]
    gates = [row["id"] for row in plan["anchors"]]
    if (plan["mode"] != "official" or not plan["environment"]
            or plan["environment"].get("runtime") != "docker"
            or plan["calibration"].get("status") != "audited" or plan["calibration"]["games"] != 9000
            or len(ids) < 2 or len(set(key.casefold() for key in ids)) != len(ids)
            or any(row.get("track") != "code" or not s1_event_plan._sha(row.get("seal_sha256"))
                   for row in plan["roster"])
            or len(gates) != 6 or set(gates) != {"official:" + name for name in s1_event_plan.ANCHORS}):
        raise ValueError("only a sealed official six-anchor S1 event can open the ladder")
    expected = s1_event_plan.games_for(plan["event"], "official", ids, gates, list(load_season()["decks"]))
    if expected != plan["games"]:
        raise ValueError("incomplete or modified S1 opening schedule")


def _receipts(plan, runtime):
    receipts = s1_event.completed(plan, runtime)
    if len(receipts) != len(plan["games"]):
        raise ValueError("missing official S1 opening receipts")
    return receipts


def _evidence_digest(calibration, receipts):
    return records.digest([calibration, sorted(receipt["sha256"] for receipt in receipts.values())])


def _write(bundle, name, data):
    # Use a fixed ZIP timestamp so repacking the same approved results keeps the asset name.
    bundle.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED)


def pack(plan_path, runtime, entrants, report, calibration_runtime, day, output):
    """Stage public packages for Git and evidence for the existing history Release."""
    plan = s1_event_plan.read_plan(plan_path)
    _check_plan(plan)
    entries = s1_event._inputs(plan, entrants)
    for row in plan["roster"] + plan["anchors"]:
        if s1_event._version(entries[row["id"]])["sha256"] != row["sha256"]:
            raise ValueError("opening package differs from its advertised digest")
    config = anchors.load_anchors(S1)
    evidence, calibration = s1_event_plan.calibration(config, report, calibration_runtime)
    if (plan["calibration"] != evidence or plan["environment"] != s1_event_plan._calibrated_environment(config)
            or plan["referee_sha256"] != plan["environment"]["referee_sha256"]):
        raise ValueError("opening event differs from the audited calibration")
    receipts = _receipts(plan, runtime)
    if output.exists():
        raise FileExistsError(f"choose a new output directory: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "stage"
        public = stage / "opening"
        for row in plan["roster"]:
            files, origin = entries[row["id"]]
            packages.materialize(files, public / "entrants" / origin["event_entrant"])
        archive = stage / "opening.zip"
        with ZipFile(archive, "w") as bundle:
            _write(bundle, "plan.json", records.canonical(plan))
            _write(bundle, "calibration.json", records.canonical(calibration))
            for game in plan["games"]:
                receipt = receipts[game["id"]]
                folder = "matches/" + receipt["match_id"]
                _write(bundle, folder + "/receipt.json", records.canonical(receipt))
                if "replay" in receipt:
                    raw = replay.replay_bytes(runtime / folder / replay.FILE, receipt)
                    _write(bundle, folder + "/" + replay.FILE, raw)
        with archive.open("rb") as stream:
            sha = hashlib.file_digest(stream, "sha256").hexdigest()
        filename = f"s1-opening-{sha}.zip"
        archive.rename(stage / filename)
        index = {"event": plan["event"], "plan_id": plan["plan_id"], "bundle_sha256": sha,
                 "evidence_sha256": _evidence_digest(calibration, receipts),
                 "updated_at": int(datetime.combine(day, datetime.min.time(), timezone.utc).timestamp())}
        records.write(public / "index.json", index)
        stage.rename(output)
    return output / filename


def _verified(folder, index):
    plan = s1_event_plan.read_plan(folder / "plan.json")
    if (plan["plan_id"], plan["event"]) != (index["plan_id"], index["event"]):
        raise ValueError("unexpected S1 opening plan")
    _check_plan(plan)
    for row in plan["roster"]:
        key = row["id"].removeprefix("entrant:")
        entry = load_entrant(key, row["sha256"])
        if row["id"] != "entrant:" + key or records.digest(s1_event._version(entry)) != row["version_sha256"]:
            raise ValueError("S1 opening entrant differs from its receipt identity")
    calibration = json.loads((folder / "calibration.json").read_bytes())
    if len(calibration) != plan["calibration"]["games"]:
        raise ValueError("missing S1 calibration results")
    receipts = _receipts(plan, folder)
    if _evidence_digest(calibration, receipts) != index["evidence_sha256"]:
        raise ValueError("S1 opening evidence differs from the approved results")
    return plan, receipts, calibration, index["updated_at"]


def restore(runtime, archive):
    """Install one complete history atomically. Never mix two opening events."""
    index = json.loads((OPENING / "index.json").read_bytes())
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != index["bundle_sha256"]:
            raise ValueError("S1 opening archive checksum mismatch")
        stream.seek(0)
        dest = runtime / "s1-opening"
        with records.lock(runtime / "publication"):
            if dest.exists():
                if json.loads((dest / "index.json").read_bytes()) != index:
                    raise ValueError("conflicting S1 opening archive")
                _verified(dest, index)
                return
            with TemporaryDirectory(dir=runtime) as tmp, ZipFile(stream) as bundle:
                stage = Path(tmp) / "opening"
                for item in bundle.infolist():
                    name = item.filename
                    if name not in ("plan.json", "calibration.json") and not MEMBER.fullmatch(name):
                        raise ValueError("unexpected S1 opening archive member")
                    target = stage / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with target.open("xb") as out:
                        out.write(bundle.read(item))
                _verified(stage, index)
                records.write(stage / "index.json", index)
                stage.rename(dest)


def read(runtime):
    folder = runtime / "s1-opening"
    if not folder.exists():
        return None
    index = json.loads((OPENING / "index.json").read_bytes())
    if json.loads((folder / "index.json").read_bytes()) != index:
        raise ValueError("S1 opening history differs from checkout")
    return _verified(folder, index)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("pack")
    for name in ("plan", "runtime", "entrants", "calibration", "calibration-runtime", "output"):
        build.add_argument("--" + name, type=Path, required=True)
    build.add_argument("--date", type=date.fromisoformat, required=True, help="UTC publication date YYYY-MM-DD")
    install = commands.add_parser("restore")
    install.add_argument("--runtime", type=Path, required=True)
    install.add_argument("--bundle", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "pack":
        print(pack(args.plan, args.runtime, args.entrants, args.calibration, args.calibration_runtime,
                   args.date, args.output))
    else:
        restore(args.runtime, args.bundle)


if __name__ == "__main__":
    main()
