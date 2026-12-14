"""Run a frozen season-final round robin and publish its separate replay matrix."""
import argparse
from html import escape
from itertools import combinations
import json
from pathlib import Path
import re

from engine.season import load_decks

from . import competition, packages, portal, records, replay, schedule
from .deckbuild import S1, S2, require_open_season
from .evaluate import evaluate_many
from .rating import seat_score
from .runner import official_image

ROSTER_SIZE = {S1: 8, S2: 12}
SCHEMA = "cr.finals.v1"


def make_plan(runtime, season, event):
    require_open_season(season)
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}", event):
        raise ValueError("event must be a date or an ASCII identifier")
    board = portal.leaderboard(runtime, bootstrap=0)
    size = ROSTER_SIZE[season]
    standings = [row for row in board["s1" if season == S1 else "s2"] if row.get("rank", True) is not None]
    versioned = []
    for entry in standings[:size]:
        version = entry["version"]
        identity = competition.opponent_origin(version)
        versioned.append({**identity, **{key: version[key] for key in ("author", "sha256", "name", "track")}})
    plan = {"schema": SCHEMA, "season": season, "event": event, "roster": versioned, "games": []}
    if len(versioned) < size:
        plan.update(status="skipped", reason=f"{len(versioned)} ranked entrants; {size} required")
    else:
        plan.update(status="scheduled", games=_schedule(season, event, versioned))
    return {**plan, "plan_id": records.digest(plan)}


def _schedule(season, event, roster):
    pool = list(load_decks())
    salt = f"cr-finals-{event}"
    games = []
    for a, b in combinations(range(len(roster)), 2):
        one, two = roster[a], roster[b]
        opponent = competition.opponent_key(two)
        identity = f"{_draw_identity(one)}/{_draw_identity(two)}"
        if season == S1:
            rows = schedule.s1_schedule(pool, [opponent], identity, salt=salt)
        else:
            # The first full-stage round is one complete five-deck duel against this opponent.
            rows = schedule.s2_schedule(pool, [opponent], identity, salt=salt, neighbors=[opponent],
                                        stage="full")[:10]
        for i, row in enumerate(rows):
            seat = row["challenger_seat"]
            games.append({**row, "phase": "finals", "schedule_id": f"{a}-{b}-{row['schedule_id']}",
                          "series": f"{a}-{b}", "players": [a, b] if seat == 0 else [b, a],
                          "selected_replay": i < 2})
    return games


def _draw_identity(version):
    if "event_entrant" in version:
        return f"{competition.opponent_key(version)}@{version['sha256']}"
    return version["commit"]


def _read_plan(path):
    data = json.loads(path.read_bytes())
    checksum = data.pop("plan_id")
    if data.get("schema") != SCHEMA or records.digest(data) != checksum:
        raise ValueError("invalid finals plan identity")
    return {**data, "plan_id": checksum}


def _completed(plan, runtime):
    planned = {game["schedule_id"]: game for game in plan["games"]}
    receipts = {}
    for path in sorted((runtime / "matches").glob("*/receipt.json")):
        receipt = records.read_receipt(path)
        spec = receipt["spec"]
        game = spec.get("competition", {})
        if game.get("event_plan") != plan["plan_id"]:
            continue
        schedule_id = game["schedule_id"]
        expected = planned.get(schedule_id)
        # Every finals receipt binds the frozen assignment and the two actual BOT versions.
        if (expected is None or {**expected, "event_plan": plan["plan_id"]} != game
                or spec["season"] != plan["season"] or spec["seed"] != game["seed"]
                or spec["replay_public"] != game["selected_replay"]):
            raise ValueError("finals receipt differs from the frozen assignment")
        fields = ("pr", "commit", "slug", "sha256", "submission_path", "event_entrant")
        if any(any(bot.get(key) != expected.get(key) for key in fields)
               for bot, expected in zip(spec["bots"], (plan["roster"][i] for i in game["players"]), strict=True)):
            raise ValueError("finals receipt differs from the frozen entrant version")
        if schedule_id in receipts:
            raise ValueError(f"duplicate finalized result for {schedule_id}")
        receipts[schedule_id] = receipt
    return receipts


def run(plan, runtime, *, workers=2, shard="0/1", local=False):
    if plan["status"] == "skipped":
        return {"status": "skipped", "reason": plan["reason"]}
    require_open_season(plan["season"])
    indices = competition.shard_indices(shard, len(plan["games"]))
    complete = _completed(plan, runtime)
    selected = [plan["games"][i] for i in indices]
    missing = [game for game in selected if game["schedule_id"] not in complete]
    season = plan["season"]
    entrants = {}
    jobs = []
    for game in missing:
        for seat in game["players"]:
            if seat in entrants:
                continue
            version = plan["roster"][seat]
            files, origin = competition.load_opponent(competition.opponent_key(version), season,
                                                      duel=(season == S2), frozen=version)
            if packages.inspect(files)["sha256"] != version["sha256"]:
                raise ValueError("entrant package differs from the frozen finals roster")
            entrants[seat] = files, origin
        inputs = [entrants[seat] for seat in game["players"]]
        jobs.append((inputs, game["deck_ids"], game["seed"], {
            "competition": {**game, "event_plan": plan["plan_id"]}, "replay_public": game["selected_replay"],
        }))
    if jobs:
        image = None if local else official_image()
        evaluate_many(jobs, workers=workers, season=season, runtime=runtime, image=image, local=local)
    return {"status": "completed", "played": len(jobs), "reused": len(selected) - len(jobs)}


def _render(plan, matrix, links):
    title = escape(f"{portal.SEASONS[plan['season']]} · {plan['event']} 循环决赛")
    style = (
        ":root{color-scheme:dark;font:15px/1.6 'Noto Sans SC',system-ui,sans-serif;color:#f3f7ff;background:#091326;font-variant-numeric:tabular-nums}"
        "body{margin:0;padding:28px 16px;background:radial-gradient(ellipse 80% 50% at 50% -10%,rgba(39,106,228,.28),transparent 65%),#091326}"
        ".wrap{max-width:1160px;margin:auto;padding:26px;border-radius:20px;border:1px solid #2a477c;background:linear-gradient(180deg,#16294e,#112140);box-shadow:0 12px 32px rgba(3,9,24,.5)}"
        "h1{margin:12px 0 8px;color:#fff2a6;text-shadow:0 3px 0 #071329}h2{margin:24px 0 10px;color:#fff}"
        "p{color:#84a2d0}.table{overflow:auto;border-radius:12px;border:1px solid #2a477c;background:#0d1931}"
        "table{width:100%;border-spacing:0;text-align:left}th,td{padding:10px 12px;border-bottom:1px solid rgba(42,71,124,.55);white-space:nowrap}"
        "thead th{background:#182e59;color:#84a2d0;font-size:12px}a{color:#80c2ff;text-decoration:none;font-weight:700}a:hover{color:#fff2a6}"
        "ul{list-style:none;padding:0;display:grid;gap:8px}li{padding:10px 14px;border-radius:10px;background:#0d1931;border:1px solid #2a477c}"
    )
    document = ['<!doctype html><html lang="zh-CN"><meta charset="utf-8">', f"<title>{title}</title>",
                '<meta name="viewport" content="width=device-width, initial-scale=1">',
                f"<style>{style}</style><main class=\"wrap\"><a href=\"../../index.html\">← 返回决赛列表</a><h1>🏆 {title}</h1>"]
    if plan["status"] == "skipped":
        document.append(f"<p>赛事未排期。{escape(plan['reason'])}。</p></main>")
        return "\n".join(document) + "\n"
    names = [escape(bot["name"]) for bot in plan["roster"]]
    document.append("<p>每格按行选手视角显示胜／负／平。</p>")
    document.append('<div class="table"><table><thead><tr><th>选手</th>' + "".join(f"<th>{name}</th>" for name in names) +
                    "</tr></thead><tbody>")
    for i, row in enumerate(matrix):
        document.append(f"<tr><th>{names[i]}</th>")
        for entry in row:
            document.append("<td>" + (" ／ ".join(map(str, entry)) if entry else "—") + "</td>")
        document.append("</tr>")
    document.append("</tbody></table></div><h2>精选回放</h2><ul>")
    for a, b, href, mid in links:
        document.append(f'<li><a href="{href}">▶ {names[a]} 对 {names[b]}</a> · '
                        f'<a href="receipts/{mid}.json">{mid[:12]}</a></li>')
    return "\n".join(document + ["</ul></main>"]) + "\n"


def publish(plan, runtime, output):
    """Render a completed finals event separately from regular-season results."""
    receipts = _completed(plan, runtime)
    if len(receipts) != len(plan["games"]):
        raise ValueError(f"missing {len(plan['games']) - len(receipts)} finals receipts")
    size = len(plan["roster"])
    matrix = [[[0, 0, 0] if i != j else None for j in range(size)] for i in range(size)]
    links = []
    for game in plan["games"]:
        receipt = receipts[game["schedule_id"]]
        a, b = game["players"]
        score = seat_score(receipt, 0)
        matrix[a][b][0 if score == 1 else 1 if score == 0 else 2] += 1
        matrix[b][a][1 if score == 1 else 0 if score == 0 else 2] += 1
        mid = receipt["match_id"]
        records.write(output / "receipts" / f"{mid}.json", receipt, public=True)
        if url := replay.publish_replay(runtime, output, receipt):
            links.append((a, b, f"viewer.html?replay={url}", mid))
    if links:
        records.atomic(output / "viewer.html", replay.viewer_document(), public=True)
    records.write(output / "matrix.json", {"plan": plan, "matrix": matrix, "replays": links}, public=True)
    records.atomic(output / "index.html", _render(plan, matrix, links).encode(), public=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    planner = commands.add_parser("plan")
    planner.add_argument("--season", choices=(S1, S2), required=True)
    planner.add_argument("--event", required=True)
    planner.add_argument("--output", type=Path, required=True)
    for command in ("evaluate", "publish"):
        sub = commands.add_parser(command)
        sub.add_argument("--plan", type=Path, required=True)
        sub.add_argument("--runtime", type=Path, required=True)
    evaluator = commands.choices["evaluate"]
    evaluator.add_argument("--local", action="store_true", help="evaluate trusted BOT packages on the host")
    evaluator.add_argument("--workers", type=int, default=2)
    evaluator.add_argument("--shard", default="0/1")
    commands.choices["publish"].add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "plan":
        plan = make_plan(records.RUNTIME, args.season, args.event)
        if args.output.exists() and json.loads(args.output.read_bytes()) != plan:
            raise ValueError("existing finals plan differs; keep the frozen roster or select a new event ID")
        records.write(args.output, plan)
        print(f"{plan['status']} · {plan.get('reason') or str(len(plan['games'])) + ' games'}")
    elif args.command == "evaluate":
        report = run(_read_plan(args.plan), args.runtime, workers=args.workers, shard=args.shard, local=args.local)
        print(json.dumps(report))
    else:
        publish(_read_plan(args.plan), args.runtime, args.output)


if __name__ == "__main__":
    main()
