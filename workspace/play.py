"""Run or resume a single preview match."""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee.compiler import COMPILER_TAG
from referee.deckbuild import LINEUP_FILES, S1, S2, SUBMISSION_SEASONS
from referee.evaluate import evaluate
from referee.packages import check_submission_path, directory, inspect
from referee.records import RUNTIME, publish_site
from referee.replay import FILE as REPLAY_FILE


def deck_choice(value):
    """Choose a fixed preset ID or an S2 lineup slot (0–4)."""
    return int(value) if value in {"0", "1", "2", "3", "4"} else value


def format_summary(receipt, runtime):
    match_id = receipt["match_id"]
    status = receipt["status"]
    if status == "bot_fault":
        fault = receipt["fault"]
        headline = f"对局 {match_id} | bot_fault | {'AB'[fault['seat']]} 判负（{fault['code']}，tick {fault.get('tick', '?')}）"
    else:
        res = receipt["result"]
        winner = res["winner"]
        outcome = "平局" if winner is None else f"{'AB'[winner]} 胜"
        crowns = res["crowns"]
        headline = f"对局 {match_id} | completed | {outcome}（皇冠 A {crowns[0]}–{crowns[1]} B，tick {res['tick']}）"
    lines = [headline]
    metrics = receipt.get("metrics") or []
    if len(metrics) == 2:
        parts = []
        for seat, metric in enumerate(metrics):
            p95 = (metric.get("decision_percentiles_ns") or {}).get("p95", 0) / 1e6
            parts.append(f"{'AB'[seat]} P95 {p95:.2f}ms（超时 {metric.get('timeouts', 0)}）")
        lines.append("耗时：" + " | ".join(parts))
    match_dir = runtime / "matches" / match_id
    if receipt.get("replay"):
        lines.append(f"回放：{match_dir / REPLAY_FILE}")
    lines.append(f"回执：{match_dir / 'receipt.json'}")
    return "\n".join(lines)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bot-a", type=Path, default=ROOT / "bots/weak")
    p.add_argument("--bot-b", type=Path, default=ROOT / "bots/mid")
    p.add_argument("--deck-a", type=deck_choice, default="p01")
    p.add_argument("--deck-b", type=deck_choice, default="p02")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--image", help="override the frozen BOT image for local Docker experiments")
    p.add_argument("--compiler-image", default=COMPILER_TAG)
    p.add_argument("--local", action="store_true", help="use host Python or g++ for trusted bots")
    p.add_argument("--season", type=lambda value: {**SUBMISSION_SEASONS, "s0-preview": S1}.get(value, value),
                   choices=(S1, S2), help="defaults to the submission directory's season")
    p.add_argument("--output", type=Path, help="isolated ledger directory (defaults to .runtime and skips site publish)")
    p.add_argument("--no-publish", action="store_true", help="skip rebuilding local results/s1-preview site")
    p.add_argument("--summary", action="store_true", help="print concise result and replay path instead of full JSON")
    args = p.parse_args(argv)
    inputs, seasons = [], set()
    for path in (args.bot_a, args.bot_b):
        path = path.resolve()
        origin = {"official": path.name} if path.parent == ROOT / "bots" else {}
        files = directory(path)
        if path.parent.parent == ROOT / "submissions":
            try:
                selected, _ = check_submission_path(path.relative_to(ROOT).as_posix())
                inspect(files, season=selected)
            except ValueError as error:
                p.error(str(error))
            seasons.add(selected)
        inputs.append((files, origin))
    if not args.season and len(seasons) > 1:
        p.error("choose --season for packages from different seasons")
    season = args.season or next(iter(seasons), None)
    if season is None:
        season = S2 if any(LINEUP_FILES.intersection(files) for files, _ in inputs) else S1
    runtime = args.output or RUNTIME
    receipt = evaluate(inputs,
                       [args.deck_a, args.deck_b], args.seed, local=args.local, image=args.image,
                       compiler_image=args.compiler_image, season=season, runtime=runtime)
    if not args.no_publish and args.output is None:
        publish_site(RUNTIME, ROOT / "results" / S1)
    if args.summary:
        print(format_summary(receipt, runtime))
    else:
        print(json.dumps(receipt, ensure_ascii=False, indent=2))
    return int(receipt["status"] != "completed")


if __name__ == "__main__":
    sys.exit(main())
