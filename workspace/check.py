"""Validate a submission package and optionally play four symmetric test games."""
import argparse
from collections import Counter
import json
import sys
from pathlib import Path
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.season import load_decks
from referee.anchors import anchor_opponent, load_anchors
from referee.deckbuild import S1
from referee.evaluate import evaluate_many
from referee.packages import check_submission_path, directory, inspect
from referee.rating import seat_score
from referee.records import RUNTIME
from referee.replay import FILE as REPLAY_FILE
from referee.schedule import smoke_schedule
from workspace.challenge import fault_diagnostics, match_jobs
from workspace.timer import record_hook, warn_if_participant_paused


def submission_files(path, author=None):
    root = ROOT / "submissions"
    parent = path.parent
    if root.is_symlink() or parent.is_symlink() or parent.parent.resolve() != root:
        raise ValueError("submission must be under this checkout's submissions/<season>/ directory")
    relative = f"submissions/{parent.name}/{path.name}"
    season, _ = check_submission_path(relative, author)
    files = directory(path)
    return files, {**inspect(files, require_profile=True, season=season), "season": season}


def _smoke_line(receipt):
    base = f"{receipt['match_id']} {receipt['status']}"
    spec = receipt.get("spec")
    result = receipt.get("result")
    if receipt["status"] != "completed" or not isinstance(spec, dict) or not isinstance(result, dict):
        return base, None
    comp = spec.get("competition") or {}
    seat = comp.get("challenger_seat")
    if seat not in (0, 1):
        return base, None
    score = seat_score(receipt, seat)
    label = {1.0: "胜", 0.5: "平", 0.0: "负"}[score]
    crowns = result.get("crowns", [0, 0])
    parts = [base, f"{label}（席 {seat}，皇冠 {crowns[seat]}–{crowns[1 - seat]}，tick {result.get('tick', '?')}）"]
    metrics = (receipt.get("metrics") or [])
    if len(metrics) == 2:
        own = metrics[seat]
        p95 = (own.get("decision_percentiles_ns") or {}).get("p95")
        if p95 is not None:
            parts.append(f"P95 {p95 / 1e6:.2f}ms")
        parts.append(f"超时 {own.get('timeouts', 0)}")
    if receipt.get("replay"):
        replay_path = RUNTIME / "matches" / receipt["match_id"] / REPLAY_FILE
        try:
            display = replay_path.relative_to(ROOT).as_posix()
        except ValueError:
            display = str(replay_path)
        parts.append(f"回放 {display}")
    return " | ".join(parts), score


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="submissions/s1/<GitHub login>__<bot slug> (s2 is for local practice only)")
    parser.add_argument("--author", help="check the submission against this GitHub login")
    parser.add_argument("--smoke", action="store_true", help="play four symmetric matches against mid")
    parser.add_argument("--local", action="store_true", help="run --smoke with host Python or g++ for trusted bots")
    args = parser.parse_args(argv)

    if args.local and not args.smoke:
        parser.error("--local requires --smoke")
    started_epoch = time.time()
    try:
        files, metadata = submission_files(args.package, args.author)
    except ValueError as error:
        parser.error(str(error))

    if metadata["season"] != S1:
        print("S2 暂未开放。本次检查仅供本地练习。", file=sys.stderr)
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
    failed = len(receipts) != len(rows) or any(r["status"] != "completed" for r in receipts)
    if len(receipts) != len(rows):
        print(f"体检回执不完整：需要 {len(rows)} 局，收到 {len(receipts)} 局，请重跑 smoke。", file=sys.stderr)
    tallies = Counter()
    for receipt in receipts:
        line, score = _smoke_line(receipt)
        print(line)
        if score is not None:
            tallies[score] += 1
        if receipt["status"] == "bot_fault":
            for line in fault_diagnostics(receipt, RUNTIME):
                print(line, file=sys.stderr)
    if tallies:
        print(f"四局体检汇总：胜 {tallies[1.0]} / 平 {tallies[0.5]} / 负 {tallies[0.0]}（对 mid）")
    notice = record_hook(
        args.package,
        "smoke",
        note=f"{len(receipts)} 局对称体检" + ("存在故障" if failed else "通过"),
        metrics={"passed": not failed, "matches": len(receipts)},
        referee_package_sha256=metadata["sha256"], started_epoch=started_epoch,
        root=ROOT,
    )
    if notice:
        print(notice, file=sys.stderr)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
