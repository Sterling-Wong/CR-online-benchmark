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


def publish(runtime, output, season=portal.PREVIEW_SEASON, *, boards=None):
    from .history import series_for
    from .replay import publish_replay, viewer_document

    if season not in portal.SEASONS:
        raise ValueError(f"unknown season: {season}")
    # Build from receipts under a lock so concurrent finishes cannot revert the page.
    with lock(runtime / "publication"):
        jobs = []
        for path in sorted((runtime / "versions").glob("*.json")):
            job = json.loads(path.read_bytes())
            if portal.published_season(job) == season:
                jobs.append(portal.version_record(job))
        # Only complete stages become visible as submission versions.
        known = {(job.get("pr"), job.get("commit")): job for job in jobs}
        public_schedule = set()
        for stage in ("preview", "merged"):
            for manifest in series_for(runtime, stage):
                version = manifest["version"]
                if portal.published_season(version) != season:
                    continue
                public_schedule.update(game["match_id"] for game in manifest["games"])
                first = manifest["games"][0]
                known[version["pr"], version["commit"]] = {
                    **version, "match_id": first["match_id"], "status": "completed", "stage": stage,
                }
        jobs = list(known.values())
        ledgers = [runtime]
        if season == portal.PREVIEW_SEASON and (runtime / "s1-opening").exists():
            if boards is None:
                boards = portal.leaderboard(runtime)
            jobs.extend(row["version"] for row in boards["s1"] if row["version"].get("event_entrant"))
            ledgers.append(runtime / "s1-opening")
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
        for path in sorted(p for ledger in ledgers for p in (ledger / "matches").glob("*/receipt.json")):
            source = path.parents[2]
            receipt = read_receipt(path)
            spec = receipt["spec"]
            if source == runtime and "event_plan" in spec.get("competition", {}) and any(
                    bot.get("event_entrant") for bot in spec["bots"]):
                # Standalone event ledgers have no approval to publish here.
                continue
            # An explicitly attributed version in any season can identify legacy bytes.
            for bot in spec["bots"]:
                if bot.get("official"):
                    official_versions[bot["sha256"], bot["official"]] = bot
            if portal.published_season(spec) != season:
                continue
            mid = receipt["match_id"]
            if spec.get("competition", {}).get("phase") in ("pr", "full") and mid not in public_schedule:
                continue
            replay = publish_replay(source, output, receipt)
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
        for name in ("portal.js", "portal.css"):
            atomic(output / name, (assets / name).read_bytes(), public=True)
        atomic(output / "viewer.html", viewer_document(), public=True)
        template = (assets / "template.html").read_text()
        matches = portal.resolve_official_history(matches, official_versions.values())
        atomic(output / "matches.csv", buf.getvalue().encode(), public=True)
        write(output / "versions.json", jobs, public=True)
        atomic(output / "index.html", template.replace("<!--data-->",
               portal.html_data(season, matches, jobs, entries, boards)).encode(), public=True)


def publish_site(runtime, root, *, leaderboard_path=None):
    from .finals_archive import index as publish_finals_index

    boards = portal.leaderboard(runtime)
    publish(runtime, root, season=portal.PREVIEW_SEASON, boards=boards)
    publish(runtime, root / "s2-deckbuild", season="s2-deckbuild", boards=boards)
    write(root / "leaderboard.json", boards, public=True)
    publish_finals_index(root / "finals")
    markdown = portal.markdown(boards).encode()
    atomic(root / "LEADERBOARD.md", markdown, public=True)
    if leaderboard_path is not None and leaderboard_path.resolve() != (root / "LEADERBOARD.md").resolve():
        atomic(leaderboard_path, markdown, public=True)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--season", choices=portal.SEASONS)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--site", type=Path, help="publish the S1 root and the S2 subdirectory")
    parser.add_argument("--leaderboard", type=Path, help="also write a repository Markdown snapshot")
    args = parser.parse_args()
    if args.site is not None:
        if args.output is not None or args.season is not None:
            parser.error("--site cannot be combined with --season or --output")
        publish_site(RUNTIME, args.site, leaderboard_path=args.leaderboard)
    else:
        if args.leaderboard is not None:
            parser.error("--leaderboard requires --site")
        season = args.season or portal.PREVIEW_SEASON
        root = ROOT / "results" / portal.PREVIEW_SEASON
        default = root if season == portal.PREVIEW_SEASON else root / season
        publish(RUNTIME, args.output or default, season)
