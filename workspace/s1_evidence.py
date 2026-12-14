"""Recover one small, checksummed pilot bundle from 'gh run view --log' on stdin."""
import argparse
import base64
import hashlib
from pathlib import Path
import re
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit", action="store_true", help="write a small verified bundle to the run log")
    parser.add_argument("name")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.emit:
        if args.output.stat().st_size > 8 * 1024**2:
            raise ValueError("evidence bundle exceeds 8 MiB, use smaller shards")
        raw = args.output.read_bytes()
        print(f"::group::Compressed evidence {args.name}")
        n = 0
        for offset in range(0, len(raw), 3072):
            print("S1EVIDENCE", args.name, n, base64.b64encode(raw[offset:offset + 3072]).decode())
            n += 1
        print("S1EVIDENCE", args.name, n, "sha256=" + hashlib.sha256(raw).hexdigest())
        print("::endgroup::")
        return
    marker = re.compile(r"\bS1EVIDENCE " + re.escape(args.name) + r" (\d+) (\S+)\s*$")
    parts = []
    checksum = None
    for line in sys.stdin:
        match = marker.search(line)
        if match is None:
            continue
        index, data = match.groups()
        if int(index) != len(parts) or checksum is not None:
            raise ValueError("conflicting evidence sequence")
        if data.startswith("sha256="):
            checksum = data.removeprefix("sha256=")
        else:
            parts.append(base64.b64decode(data, validate=True))
    raw = b"".join(parts)
    if not raw or hashlib.sha256(raw).hexdigest() != checksum:
        raise ValueError("missing, truncated or conflicting pilot evidence")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(raw)


if __name__ == "__main__":
    main()
