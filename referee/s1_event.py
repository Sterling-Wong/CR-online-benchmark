"""Plan, evaluate, audit and publish an independent S1 C++ round robin."""
import argparse
from collections import Counter, defaultdict
from html import escape
import json
from pathlib import Path
from threading import Lock

from engine.season import load_season

from . import anchors, competition, packages, records, replay
from .deckbuild import S1
from .evaluate import _version, evaluate_many, source_hash
from .rating import fit_rating, seat_score
from .runner import limits_for, official_image
from .s1_event_plan import (
    MODES,
    calibration,
    environment,
    fixtures,
    game_plan_id,
    make_plan,
    official_anchors,
    read_plan,
)


def _versions(plan):
    return {row["id"]: row for row in (*plan["roster"], *plan["anchors"])}


def _rows(plan):
    return {game["id"]: game for game in plan["games"]}


def _spec(plan, game, versions, pool):
    source = plan.get("recovery", {})
    inherited = game["id"] in source.get("receipts", {})
    env = source["environment"] if inherited else plan["environment"]
    origin = source["plan_id"] if inherited else game_plan_id(plan, game)
    return {**env, "season": S1, "deck_ids": game["deck_ids"],
            "decks": [pool["decks"][choice] for choice in game["deck_ids"]], "settings": pool["settings"],
            "bots": versions, "seed": game["seed"], "replay_public": game["selected_replay"],
            "seat_limits": [limits_for(version["track"]) for version in versions],
            "competition": {**game, "event_plan": origin}}


def _deck_pool(plan):
    pool = load_season()
    if records.digest(pool) != plan["deck_pool_sha256"]:
        raise ValueError("deck pool differs from the frozen S1 plan")
    return pool


def _receipt(plan, planned, versions, pool, path):
    if plan["environment"] is None:
        raise ValueError("an unbound preview plan cannot have receipts")
    receipt = records.read_receipt(path)
    spec = receipt["spec"]
    competition_data = spec.get("competition", {})
    game = planned.get(competition_data.get("id"))
    if (game is None
            or len(spec["bots"]) != 2
            or any(records.digest(bot) != versions[key]["version_sha256"]
                   for bot, key in zip(spec["bots"], game["players"], strict=True))
            or spec != _spec(plan, game, spec["bots"], pool)):
        raise ValueError(f"receipt differs from the frozen S1 assignment: {receipt['match_id']}")
    expected = plan.get("recovery", {}).get("receipts", {}).get(game["id"])
    if expected is not None and receipt["sha256"] != expected:
        raise ValueError(f"original receipt changed: {game['id']}")
    if (len(receipt.get("metrics", ())) != 2
            or any(type(seat.get("timeouts")) is not int or seat["timeouts"] < 0 for seat in receipt["metrics"])):
        raise ValueError(f"receipt is missing per-seat timeout counts: {receipt['match_id']}")
    expects_replay = game["selected_replay"] and receipt["status"] == "completed"
    if expects_replay != ("replay" in receipt):
        raise ValueError(f"unexpected replay metadata: {receipt['match_id']}")
    if expects_replay:
        replay.replay_bytes(path.parent / replay.FILE, receipt)
    return game["id"], receipt


def completed(plan, runtime):
    planned = _rows(plan)
    versions = _versions(plan)
    pool = _deck_pool(plan)
    receipts = {}
    for path in sorted((runtime / "matches").glob("*/receipt.json")):
        game, receipt = _receipt(plan, planned, versions, pool, path)
        if game in receipts:
            raise ValueError(f"duplicate receipt for {game}")
        receipts[game] = receipt
    return receipts


def _round_games(plan):
    if not plan.get("previous_rounds"):
        return plan["games"]
    return [g for g in plan["games"] if game_plan_id(plan, g) == plan["plan_id"]]


def shard_games(plan, shard):
    games = _round_games(plan)
    pairs = list(dict.fromkeys(game["pair"] for game in games))
    assigned = {pairs[i] for i in competition.shard_indices(shard, len(pairs))}
    return [game for game in games if game["pair"] in assigned]


def status(plan, receipts, shards=1):
    if not 1 <= shards <= 256:
        raise ValueError("shards must be between 1 and 256")
    games = _round_games(plan)
    pairs = list(dict.fromkeys(game["pair"] for game in games))
    assignments = {pair: i % shards for i, pair in enumerate(pairs)}
    missing = Counter(assignments[g["pair"]] for g in games if g["id"] not in receipts)
    return {"event": plan["event"], "plan_id": plan["plan_id"], "mode": plan["mode"],
            "planned": len(plan["games"]), "completed": len(receipts),
            "bot_faults": sum(r["status"] == "bot_fault" for r in receipts.values()),
            "missing": len(plan["games"]) - len(receipts),
            "round_games": len(games), "missing_previous": len(plan["games"]) - len(receipts) - sum(missing.values()),
            "missing_shards": sorted(missing), "remaining_by_shard": dict(sorted(missing.items()))}


def _inputs(plan, entrants):
    if plan["mode"] == "official":
        if entrants is None:
            raise ValueError("official evaluation requires the staged --entrants directory")
        entries = {}
        for row in plan["roster"]:
            namespace, _, identifier = row["id"].partition(":")
            if namespace != "entrant" or not packages.BOT_SLUG.fullmatch(identifier):
                raise ValueError("invalid staged entrant ID")
            package = packages.directory(entrants / identifier)
            entries[row["id"]] = package, {"event_entrant": identifier}
    else:
        if entrants is not None:
            raise ValueError("test modes use repository-owned fixtures")
        _, entries = fixtures()
    config = anchors.load_anchors(S1, candidate=(plan["mode"] != "official"))
    if records.digest(config) != plan["anchor_config_sha256"]:
        raise ValueError("anchor configuration differs from the frozen S1 plan")
    _, official = official_anchors(config)
    entries.update(official)
    versions = _versions(plan)
    if set(entries) != set(versions) or any(records.digest(_version(entry)) != versions[key]["version_sha256"]
                                            for key, entry in entries.items()):
        raise ValueError("package versions differ from the frozen S1 plan")
    return entries


def evaluate(plan, runtime, *, shard="0/1", workers=2, entrants=None, limit=None):
    if not 1 <= workers <= 4 or (limit is not None and limit < 0):
        raise ValueError("use 1–4 workers and a nonnegative game limit")
    selected = shard_games(plan, shard)
    prior = completed(plan, runtime)
    missing = [g for g in selected if g["id"] not in prior]
    inherited = plan.get("recovery", {}).get("receipts", {})
    if any(g["id"] in inherited for g in missing):
        raise ValueError("restore the original shard before resuming sealed games")
    if not missing:
        return {"selected": len(selected), "already_complete": len(selected), "played": 0, "missing": 0}
    if plan["environment"] is None or source_hash() != plan["referee_sha256"] or environment() != plan["environment"]:
        raise ValueError("evaluator environment differs from the frozen S1 plan")
    entries = _inputs(plan, entrants)
    pending = missing if limit is None else missing[:limit]
    jobs = [([entries[key] for key in game["players"]], game["deck_ids"], game["seed"],
             {"competition": {**game, "event_plan": plan["plan_id"]}, "replay_public": game["selected_replay"]})
            for game in pending]
    progress = 0
    progress_lock = Lock()

    def on_start(match_id):
        nonlocal progress
        with progress_lock:
            progress += 1
            print(f"{plan['event']} shard {shard}: started {progress}/{len(jobs)} {match_id[:12]}", flush=True)

    results = evaluate_many(jobs, workers=workers, season=S1, runtime=runtime, image=official_image(),
                            stable_compiler=True, on_start=on_start)
    verified = completed(plan, runtime)
    return {"selected": len(selected), "already_complete": len(selected) - len(missing),
            "played": len(results), "missing": sum(g["id"] not in verified for g in selected)}


def copy_ledger(plan, source, target):
    """Import or export only sealed event receipts and their selected replays."""
    if source.resolve() == target.resolve():
        raise ValueError("source and target ledgers must be distinct")
    incoming = completed(plan, source)
    with records.lock(target):
        existing = completed(plan, target)
        conflicts = [key for key in incoming.keys() & existing.keys() if incoming[key] != existing[key]]
        if conflicts:
            raise ValueError(f"conflicting receipt for {min(conflicts)}")
        for key in sorted(incoming.keys() - existing.keys()):
            receipt = incoming[key]
            match_id = receipt["match_id"]
            original = source / "matches" / match_id
            dest = target / "matches" / match_id
            # Never replace an outcome written by a concurrent evaluator.
            with records.lock(dest):
                if (dest / "receipt.json").exists():
                    if records.read_receipt(dest / "receipt.json") != receipt:
                        raise ValueError(f"conflicting receipt for {key}")
                    continue
                if "replay" in receipt:
                    records.atomic(dest / replay.FILE, replay.replay_bytes(original / replay.FILE, receipt))
                records.write(dest / "receipt.json", receipt)
    return status(plan, completed(plan, target))


def _stats():
    return {"win": 0, "draw": 0, "loss": 0, "games": 0, "timeouts": 0, "faults": 0}


def _score(row, score, timeouts, fault):
    row["win" if score == 1 else "draw" if score == .5 else "loss"] += 1
    row["games"] += 1
    row["timeouts"] += timeouts
    row["faults"] += fault


def summarize(plan, receipts, calibration_games):
    by_opponent = defaultdict(lambda: defaultdict(_stats))
    by_deck = defaultdict(lambda: defaultdict(lambda: defaultdict(_stats)))
    totals = defaultdict(_stats)
    games = list(calibration_games)
    for game in plan["games"]:
        receipt = receipts[game["id"]]
        a, b = game["players"]
        score = seat_score(receipt, 0)
        games.append((a, b, score))
        for seat, (own, peer, value) in enumerate(((a, b, score), (b, a, 1 - score))):
            timeouts = receipt["metrics"][seat]["timeouts"]
            fault = receipt["status"] == "bot_fault" and receipt["fault"]["seat"] == seat
            _score(totals[own], value, timeouts, fault)
            _score(by_opponent[own][peer], value, timeouts, fault)
            _score(by_deck[own][peer][game["deck_ids"][seat]], value, timeouts, fault)
    fitted = fit_rating(games, reference=plan["reference"], bootstrap=200)
    ranking = [{**row, "joint_bt": fitted.get(row["id"]), "results": totals[row["id"]]}
               for row in plan["roster"]]
    ranking.sort(key=lambda row: (-(row["joint_bt"]["rating"] if row["joint_bt"] else float("-inf")), row["id"]))
    roster_ids = [row["id"] for row in ranking]
    matrix = {"order": roster_ids, "perspective": "row", "fields": ["win", "draw", "loss", "games"],
              "cells": [[None if a == b else by_opponent[a][b] for b in roster_ids] for a in roster_ids]}
    results = {"plan_id": plan["plan_id"], "mode": plan["mode"], "reference": plan["reference"],
               "bootstrap_samples": 200, "calibration": plan["calibration"], "fitted_games": len(games),
               "event_games": len(receipts), "receipts_sha256": records.digest(sorted(r["sha256"] for r in receipts.values())),
               "ranking": ranking, "opponents": by_opponent, "decks": by_deck,
               "anchors": [{**row, "joint_bt": fitted.get(row["id"]), "results": totals[row["id"]]}
                           for row in plan["anchors"]]}
    return results, matrix


def _render(plan, report, matrix, replays):
    labels = {"official": "正式", "smoke": "冒烟测试", "rehearsal": "彩排"}
    title = f"S1 C++ 独立横评 · {escape(plan['event'])} · {labels[plan['mode']]}"
    page = ['<!doctype html><html lang="zh-CN"><meta charset="utf-8">', f"<title>{title}</title>",
            '<meta name="viewport" content="width=device-width, initial-scale=1">',
            '<style>body{font:16px/1.6 system-ui;max-width:75rem;margin:2rem auto;padding:0 1rem}'
            'div{overflow:auto}table{border-collapse:collapse}th,td{padding:.4rem .65rem;text-align:left;'
            'border-bottom:1px solid #dedede}a{color:#075e68}</style>', f"<h1>{title}</h1>",
            f"<p>{report['event_games']} 局新对战 · {plan['calibration']['games']} 局校准 · strong = 0</p>",
            '<p><a href="plan.json">冻结计划</a> · <a href="ranking.json">完整战绩</a> · '
            '<a href="matrix.json">互克矩阵数据</a></p>']

    def display_bt(bt):
        if bt is None:
            return "未定标"
        return f"{bt['rating']:+.1f} [{bt['low']:+.1f}, {bt['high']:+.1f}]"

    def table(title, columns, rows):
        page.append(f"<h2>{title}</h2><div><table><thead><tr>"
                    + "".join(f"<th>{c}</th>" for c in columns) + "</tr></thead><tbody>")
        for row in rows:
            page.append("<tr>" + "".join(f"<td>{cell}</td>" for cell in row) + "</tr>")
        page.append("</tbody></table></div>")

    names = {row["id"]: escape(row["name"]) for row in (*plan["roster"], *plan["anchors"])}
    table("参赛排名", ("作品", "联合 BT 与 95% 区间", "局数", "故障", "超时"),
          ((names[row["id"]], display_bt(row["joint_bt"]), row["results"]["games"],
            row["results"]["faults"], row["results"]["timeouts"]) for row in report["ranking"]))
    table("官方锚点", ("锚点", "本场联合 BT 与 95% 区间", "冻结定标 BT"),
          ((names[row["id"]], display_bt(row["joint_bt"]),
            "未定标" if row["frozen_rating"] is None else f"{row['frozen_rating']:+.1f}")
           for row in report["anchors"]))
    page.append("<p>互克矩阵每格按行选手视角显示胜／平／负及样本数。</p>")

    def cell(count):
        return "—" if count is None else f"{count['win']}／{count['draw']}／{count['loss']}（{count['games']}）"

    table("互克矩阵", ("选手", *(names[key] for key in matrix["order"])),
          ((names[key], *(cell(count) for count in row))
           for key, row in zip(matrix["order"], matrix["cells"], strict=True)))
    page.append("<h2>精选回放</h2><ul>")
    for item in replays:
        a, b = item["players"]
        page.append(f'<li><a href="{item["viewer"]}">{names[a]} 对 {names[b]}</a></li>')
    return "\n".join(page + ["</ul>"]) + "\n"


def publish(plan, runtime, output, *, report=None, calibration_runtime=None):
    receipts = completed(plan, runtime)
    missing = len(plan["games"]) - len(receipts)
    if missing:
        raise ValueError(f"missing {missing} event receipts")
    calibration_games = []
    if plan["mode"] == "official":
        config = anchors.load_anchors(S1)
        if records.digest(config) != plan["anchor_config_sha256"]:
            raise ValueError("anchor configuration differs from the frozen S1 plan")
        provenance, calibration_games = calibration(config, report, calibration_runtime)
        if provenance != plan["calibration"]:
            raise ValueError("calibration source differs from the frozen S1 plan")
    report, matrix = summarize(plan, receipts, calibration_games)
    event = output / plan["event"]
    with records.lock(event):
        previous = event / "plan.json"
        if previous.exists() and read_plan(previous) != plan:
            raise ValueError("event directory already belongs to a different S1 plan")
        records.write(previous, plan, public=True)
        links = []
        for game in plan["games"]:
            receipt = receipts[game["id"]]
            if relative := replay.publish_replay(runtime, event, receipt):
                links.append({"match_id": receipt["match_id"], "players": game["players"],
                              "viewer": f"viewer.html?replay={relative}"})
        if links:
            records.atomic(event / "viewer.html", replay.viewer_document(), public=True)
        for name, data in (("ranking", report), ("matrix", matrix), ("replays", links)):
            records.write(event / f"{name}.json", data, public=True)
        records.atomic(event / "index.html", _render(plan, report, matrix, links).encode(), public=True)
    return event


def main(argv=None):
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="command", required=True)
    planner = commands.add_parser("plan")
    planner.add_argument("--mode", required=True, choices=MODES)
    planner.add_argument("--event", required=True)
    planner.add_argument("--output", required=True, type=Path)
    planner.add_argument("--roster", type=Path)
    planner.add_argument("--collection", type=Path)
    planner.add_argument("--entrants", type=Path, help="stage validated packages here for official evaluation")
    binding = planner.add_mutually_exclusive_group()
    binding.add_argument("--bind-environment", action="store_true", help="freeze the prepared Docker environment")
    binding.add_argument("--environment-from", type=Path, help="reuse the verified environment in a hosted S1 plan")
    binding.add_argument("--calibrated", action="store_true", help="pin the audited hosted environment for S1")
    binding.add_argument("--extend", type=Path, help="freeze an expanded roster and schedule only new pairings")
    planner.add_argument("--shards", type=int, default=1)
    for command in ("evaluate", "validate", "publish", "export", "import"):
        sub = commands.add_parser(command)
        sub.add_argument("--plan", required=True, type=Path)
        sub.add_argument("--runtime", required=True, type=Path)
    evaluator = commands.choices["evaluate"]
    evaluator.add_argument("--shard", default="0/1")
    evaluator.add_argument("--workers", type=int, default=2)
    evaluator.add_argument("--entrants", type=Path)
    evaluator.add_argument("--limit", type=int, help="stop after at most this many pending games")
    commands.choices["validate"].add_argument("--shards", type=int, default=1)
    for command in ("publish", "export"):
        commands.choices[command].add_argument("--output", required=True, type=Path)
    commands.choices["import"].add_argument("--source", required=True, type=Path)
    for sub in (planner, commands.choices["publish"]):
        sub.add_argument("--calibration", type=Path)
        sub.add_argument("--calibration-runtime", type=Path)
    args = cli.parse_args(argv)

    if args.command == "plan":
        plan = make_plan(args.event, args.mode, roster_path=args.roster, collection=args.collection,
                         report=args.calibration, calibration_runtime=args.calibration_runtime,
                         bind_environment=args.bind_environment, entrants=args.entrants,
                         environment_from=args.environment_from, calibrated=args.calibrated, extend=args.extend)
        if args.output.exists() and read_plan(args.output) != plan:
            raise ValueError("existing plan differs; retain the frozen plan or choose a new event ID")
        result = status(plan, {}, args.shards)
        records.write(args.output, plan)
    else:
        plan = read_plan(args.plan)
        if args.command == "evaluate":
            result = evaluate(plan, args.runtime, shard=args.shard, workers=args.workers,
                              entrants=args.entrants, limit=args.limit)
        elif args.command == "validate":
            result = status(plan, completed(plan, args.runtime), args.shards)
        elif args.command == "export":
            result = copy_ledger(plan, args.runtime, args.output)
        elif args.command == "import":
            result = copy_ledger(plan, args.source, args.runtime)
        else:
            path = publish(plan, args.runtime, args.output, report=args.calibration,
                           calibration_runtime=args.calibration_runtime)
            result = {"event": plan["event"], "plan_id": plan["plan_id"], "published": str(path)}
    print(json.dumps(result, ensure_ascii=False, sort_keys=True))


if __name__ == "__main__":
    main()
