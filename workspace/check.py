"""Validate a submission package and optionally play four symmetric test games."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.season import load_decks
from referee.anchors import anchor_opponent, load_anchors
from referee.deckbuild import S1
from referee.evaluate import evaluate_many
from referee.packages import check_submission_path, directory, inspect
from referee.records import RUNTIME
from referee.schedule import smoke_schedule
from workspace.challenge import fault_diagnostics, match_jobs
from workspace.timer import record_hook, warn_if_participant_paused


def submission_files(path, author=None):
    root = ROOT / "submissions"
    parent = path.parent
    if root.is_symlink() or parent.is_symlink() or parent.parent.resolve() != root:
        raise ValueError("submission must be under this checkout's submissions/<open season>/ directory")
    relative = f"submissions/{parent.name}/{path.name}"
    season, _ = check_submission_path(relative, author)
    files = directory(path)
    return files, {**inspect(files, require_profile=True, season=season), "season": season}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="submissions/<s1 or s2>/<GitHub login>__<bot slug>")
    parser.add_argument("--author", help="check the submission against this GitHub login")
    parser.add_argument("--smoke", action="store_true", help="play four symmetric matches against mid")
    parser.add_argument("--local", action="store_true", help="run --smoke with host Python or g++ for trusted bots")
    args = parser.parse_args(argv)

    if args.local and not args.smoke:
        parser.error("--local requires --smoke")
    try:
        files, metadata = submission_files(args.package, args.author)
    except ValueError as error:
        parser.error(str(error))

    print(json.dumps(metadata, ensure_ascii=False))
    if not args.smoke:
        return 0
    warn_if_participant_paused(args.package, root=ROOT)
    season = metadata["season"]
    try:
        mid = next(entry for entry in load_anchors(S1)["anchors"] if entry["id"] == "mid")
        opponent = anchor_opponent(mid)
        rows = smoke_schedule(list(load_decks()), "mid", season=season)
        jobs = match_jobs(rows, (files, {}), {"mid": opponent}, replay_public=True)
        receipts = evaluate_many(jobs, local=args.local, season=season)
    except (ValueError, OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
    failed = False
    for receipt in receipts:
        print(receipt["match_id"], receipt["status"])
        if receipt["status"] == "bot_fault":
            failed = True
            for line in fault_diagnostics(receipt, RUNTIME):
                print(line, file=sys.stderr)
    notice = record_hook(
        args.package,
        "smoke",
        note=f"{len(receipts)} 局对称体检" + ("存在故障" if failed else "通过"),
        metrics={"passed": not failed, "matches": len(receipts)},
        root=ROOT,
    )
    if notice:
        print(notice, file=sys.stderr)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
