"""Export only the requesting author's seat diagnostics from a trusted evaluator."""
import argparse
import json
import re
from pathlib import Path

from .records import RUNTIME, digest, lock, write


def public_log_tail(text):
    text = re.sub(r"\x1b\[[0-9;]*[a-zA-Z]", "", text)
    text = re.sub(r"(?i)(bearer\s+|(?:token|password|secret|api_key)\s*[:=]\s*)\S+", r"\1[redacted]", text)
    text = re.sub(r"(?:github_pat_|gh[pousr]_)[A-Za-z0-9_]+", "[redacted]", text)
    text = re.sub(r"(?<!\w)/(?:[^\s/:]+/)+[^\s:]*", "[path]", text)
    return "".join(c for c in text if c.isprintable() or c == "\n")[-1600:]


def ranked_metrics(outcome, attempt, seat):
    """Keep the candidate's timing distribution and redacted fault beside the sealed result."""
    metric = outcome["metrics"][seat]
    timings = attempt / "decisions.jsonl"
    if timings.is_file():
        with timings.open() as stream:
            # Sorting removes turn order. The archive can recover exact pooled percentiles.
            metric["ranked_decision_ns"] = sorted(row[5] for line in stream
                                                  if (row := json.loads(line))[0] == seat)
    if outcome.get("fault", {}).get("seat") == seat:
        parts = []
        for filename in (f"compile-{seat}.log", f"seat-{seat}.log"):
            path = attempt / filename
            if path.is_file():
                parts.append(public_log_tail(path.read_text(errors="replace")))
        metric["public_fault_tail"] = "\n".join(filter(None, parts))


def owner_report(runtime, match_id, owner, attempt=None):
    if not re.fullmatch(r"[0-9a-f]{64}", match_id):
        raise ValueError("expected a full match ID")
    if not re.fullmatch(r"[A-Za-z0-9-]{1,39}", owner):
        raise ValueError("expected a verified GitHub login")
    folder = runtime / "matches" / match_id
    if not folder.is_dir():
        raise ValueError("unknown match")
    if attempt is not None and attempt < 1:
        raise ValueError("attempt must be positive")

    with lock(folder):
        if attempt is None:
            # Choose the most recent initialized attempt, including environment failures.
            attempts = sorted(path.parent for path in folder.glob("attempt-*/job.json"))
            if not attempts:
                raise ValueError("match has no initialized attempts")
            attempt_dir = attempts[-1]
        else:
            attempt_dir = folder / f"attempt-{attempt:05d}"

        job = json.loads((attempt_dir / "job.json").read_bytes())
        spec = job["spec"]
        if digest(spec) != match_id:
            raise ValueError("attempt identity mismatch")
        owned_seats = [i for i, bot in enumerate(spec["bots"])
                       if bot.get("author", "").lower() == owner.lower()]
        if not owned_seats:
            raise ValueError("no seats belong to this author")

        status_path = attempt_dir / "status.json"
        status = json.loads(status_path.read_bytes()) if status_path.is_file() else {}
        seats = {}
        for seat in owned_seats:
            stderr = attempt_dir / f"seat-{seat}.log"
            seats[seat] = {
                "stderr": stderr.read_text(errors="replace") if stderr.is_file() else "",
                "decisions": [],
            }
            compiler = attempt_dir / f"compile-{seat}.log"
            if compiler.is_file():
                seats[seat]["compiler_stderr"] = compiler.read_text(errors="replace")
        timings = attempt_dir / "decisions.jsonl"
        if timings.is_file():
            for line in timings.read_bytes().splitlines():
                try:
                    row = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if row[0] in seats:
                    seats[row[0]]["decisions"].append(row[1:])
        return {"match_id": match_id, "attempt": attempt_dir.name, "status": status.get("status"),
                "seats": seats}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--match", required=True)
    parser.add_argument("--owner", required=True, help="GitHub login verified by a trusted operator")
    parser.add_argument("--attempt", type=int)
    parser.add_argument("--output", required=True, type=Path, help="private destination")
    args = parser.parse_args()
    report = owner_report(RUNTIME, args.match, args.owner, args.attempt)
    write(args.output, report)


if __name__ == "__main__":
    main()
