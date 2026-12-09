"""Durable match ledger and verified public projection."""
import csv
import fcntl
import hashlib
import io
import json
import os
import tempfile
from pathlib import Path
from contextlib import contextmanager

from . import portal

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = Path(os.environ.get("CR_BENCH_RUNTIME", ROOT / ".runtime")).resolve()


def canonical(obj):
    return json.dumps(obj, ensure_ascii=False, sort_keys=True, separators=(",", ":"),
                      allow_nan=False).encode()


def digest(obj):
    return hashlib.sha256(canonical(obj)).hexdigest()


def atomic(path, data, *, public=False):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        if public:
            os.fchmod(tmp.fileno(), 0o644)
        tmp.write(data)
        tmp.flush()
        os.fsync(tmp.fileno())
    os.replace(tmp.name, path)
    parent = os.open(path.parent, os.O_DIRECTORY)
    try:
        os.fsync(parent)
    finally:
        os.close(parent)


def write(path, obj, *, public=False):
    atomic(path, canonical(obj) + b"\n", public=public)


@contextmanager
def lock(folder):
    folder.mkdir(parents=True, exist_ok=True)
    with (folder / ".lock").open("a") as fd:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield


def seal(spec, outcome):
    payload = {"schema": "cr.match.v1", "match_id": digest(spec), "spec": spec, **outcome}
    validate(payload)
    return {**payload, "sha256": digest(payload)}


def validate(payload):
    if payload["schema"] != "cr.match.v1" or payload["match_id"] != digest(payload["spec"]):
        raise ValueError("match identity mismatch")
    if payload["status"] == "completed":
        r = payload["result"]
        if (r["winner"] not in (None, 0, 1) or type(r["tick"]) is not int or r["tick"] <= 0
                or not r.get("complete", True)):
            raise ValueError("invalid terminal result")
    elif payload["status"] != "bot_fault" or payload["fault"]["seat"] not in (0, 1):
        raise ValueError("invalid receipt")


def read_receipt(path):
    payload = json.loads(path.read_bytes())
    checksum = payload.pop("sha256")
    if checksum != digest(payload) or path.parent.name != payload["match_id"]:
        raise ValueError(f"invalid receipt: {path}")
    validate(payload)
    return {**payload, "sha256": checksum}


def publish(runtime, output, season=portal.PREVIEW_SEASON):
    from .replay import publish_replay

    if season not in portal.SEASONS:
        raise ValueError(f"unknown season: {season}")
    # Build from receipts under a lock so concurrent finishes cannot revert the page.
    with lock(runtime / "publication"):
        jobs = []
        for path in sorted((runtime / "versions").glob("*.json")):
            job = json.loads(path.read_bytes())
            if portal.published_season(job) == season:
                jobs.append(portal.version_record(job))
        entries = portal.operations(ROOT / "seasons" / season / "operations.json")
        withdrawn = portal.withdrawn_matches(entries)
        fields = ("match_id", "status", "a", "a_version", "b", "b_version", "deck_a", "deck_b",
                  "seed", "winner", "tick", "fault", "sha256", "deck_a_version", "deck_b_version",
                  "withdrawn", "track_a", "track_b")
        buf = io.StringIO()
        writer = csv.DictWriter(buf, fieldnames=fields)
        writer.writeheader()
        matches = []
        official_versions = {}
        for path in sorted((runtime / "matches").glob("*/receipt.json")):
            receipt = read_receipt(path)
            spec = receipt["spec"]
            # An explicitly attributed version in any season can identify legacy bytes.
            for bot in spec["bots"]:
                if bot.get("official"):
                    official_versions[bot["sha256"], bot["official"]] = bot
            if portal.published_season(spec) != season:
                continue
            mid = receipt["match_id"]
            replay = publish_replay(runtime, output, receipt)
            match = portal.match_record(receipt, replay)
            match["withdrawn"] = mid in withdrawn
            matches.append(match)
            bots = match["bots"]
            decks = match["decks"]
            record = dict(match_id=mid, status=receipt["status"],
                          a=bots[0]["name"], a_version=bots[0]["sha256"],
                          b=bots[1]["name"], b_version=bots[1]["sha256"],
                          deck_a=decks[0]["id"], deck_b=decks[1]["id"], seed=spec["seed"],
                          winner=match["winner"], tick=receipt.get("result", {}).get("tick"),
                          fault=receipt.get("fault", {}).get("code", ""), sha256=receipt["sha256"],
                          deck_a_version=decks[0]["version"], deck_b_version=decks[1]["version"],
                          withdrawn=match["withdrawn"], track_a=bots[0].get("track", ""),
                          track_b=bots[1].get("track", ""))
            # Neutralize spreadsheet formulas in user-controlled display names.
            for key in ("a", "b"):
                if record[key].lstrip().startswith(("=", "+", "-", "@")):
                    record[key] = "'" + record[key]
            writer.writerow(record)
            write(output / "receipts" / (mid + ".json"), receipt, public=True)

        assets = ROOT / "site"
        for name in ("portal.js", "viewer.html"):
            atomic(output / name, (assets / name).read_bytes(), public=True)
        template = (assets / "template.html").read_text()
        matches = portal.resolve_official_history(matches, official_versions.values())
        atomic(output / "matches.csv", buf.getvalue().encode(), public=True)
        write(output / "versions.json", jobs, public=True)
        atomic(output / "index.html", template.replace("<!--data-->",
               portal.html_data(season, matches, jobs, entries)).encode(), public=True)


def publish_site(runtime, root):
    publish(runtime, root, season=portal.PREVIEW_SEASON)
    publish(runtime, root / "s2-deckbuild", season="s2-deckbuild")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--season", choices=portal.SEASONS)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--site", type=Path, help="publish the S1 root and the S2 subdirectory")
    args = parser.parse_args()
    if args.site is not None:
        if args.output is not None or args.season is not None:
            parser.error("--site cannot be combined with --season or --output")
        publish_site(RUNTIME, args.site)
    else:
        season = args.season or portal.PREVIEW_SEASON
        root = ROOT / "results" / portal.PREVIEW_SEASON
        default = root if season == portal.PREVIEW_SEASON else root / season
        publish(RUNTIME, args.output or default, season)
