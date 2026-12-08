"""Durable match ledger and verified public projection."""
import csv
import fcntl
import hashlib
import html
import io
import json
import os
import re
import tempfile
from pathlib import Path
from contextlib import contextmanager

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


def publish(runtime, output):
    # Build from receipts under a lock so concurrent finishes cannot revert the page.
    with lock(runtime / "publication"):
        receipts = [read_receipt(path) for path in sorted((runtime / "matches").glob("*/receipt.json"))]
        jobs = [json.loads(path.read_bytes()) for path in sorted((runtime / "versions").glob("*.json"))]
        fields = ("match_id", "status", "a", "a_version", "b", "b_version", "deck_a", "deck_b",
                  "seed", "winner", "tick", "fault", "sha256")
        buf = io.StringIO()
        writer = csv.DictWriter(buf, fieldnames=fields)
        writer.writeheader()
        rows = []
        for receipt in receipts:
            spec = receipt["spec"]
            bots = spec["bots"]
            r = receipt.get("result", {})
            record = dict(match_id=receipt["match_id"], status=receipt["status"],
                          a=bots[0]["name"], a_version=bots[0]["sha256"],
                          b=bots[1]["name"], b_version=bots[1]["sha256"],
                          deck_a=spec["deck_ids"][0], deck_b=spec["deck_ids"][1], seed=spec["seed"],
                          winner=r.get("winner"), tick=r.get("tick"),
                          fault=receipt.get("fault", {}).get("code", ""), sha256=receipt["sha256"])
            # Neutralize spreadsheet formulas in user-controlled display names.
            for k in ("a", "b"):
                if record[k].lstrip().startswith(("=", "+", "-", "@")):
                    record[k] = "'" + record[k]
            writer.writerow(record)
            mid = receipt["match_id"]
            write(output / "receipts" / (mid + ".json"), receipt, public=True)
            cells = [html.escape(str(v)) for v in (record["a"], record["b"], record["status"],
                     "平局" if r and r["winner"] is None else {0:"A", 1:"B"}.get(r.get("winner"), "—"))]
            rows.append(f'<tr><td><a href="receipts/{mid}.json">{mid[:12]}</a></td>' +
                        "".join(f"<td>{v}</td>" for v in cells) + "</tr>")
        version_rows = []
        for job in jobs:
            values = (job["pr"], job["slug"], job["commit"], job["status"])
            cells = "".join("<td>" + html.escape(str(v)) + "</td>" for v in values)
            mid = job.get("match_id", "")
            link = f'<a href="receipts/{mid}.json">回执</a>' if any(
                r["match_id"] == mid for r in receipts) else "—"
            version_rows.append(f"<tr>{cells}<td>{link}</td></tr>")
        template = (ROOT / "site/template.html").read_text()
        atomic(output / "matches.csv", buf.getvalue().encode(), public=True)
        write(output / "versions.json", jobs, public=True)
        atomic(output / "index.html", template.replace("<!--versions-->", "".join(version_rows))
               .replace("<!--matches-->", "".join(rows)).encode(), public=True)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT / "results/s0-preview")
    publish(RUNTIME, parser.parse_args().output)
