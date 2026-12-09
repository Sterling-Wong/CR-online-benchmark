"""Plan a ranked submission from immutable Git blobs and execute its assigned shard."""
import argparse
from collections import Counter, defaultdict
from datetime import datetime
import html
import json
import os
from pathlib import Path
import subprocess

from . import history, packages, portal, schedule
from .anchors import anchor_opponent, load_anchors
from .deckbuild import S1, S2, submitted_lineup
from .diagnostics import owner_report, public_log_tail
from .evaluate import evaluate_many
from .rating import fixed_rating, seat_score
from .records import ROOT, RUNTIME, read_receipt, write
from .runner import official_image


def opponent_key(version):
    return f"pr/{version['pr']}/{version['commit']}/{version['slug']}"


def anchors(season):
    return {row["id"]: row for row in load_anchors(season)["anchors"]}


def plan(base, head, login, pr, stage, timestamp, runtime=RUNTIME, merged_commit=None):
    original = history.stage_manifest(runtime, pr, head, "preview")
    if stage == "merged":
        if original is None:
            raise ValueError("Complete the approved preview before ranking the merged head")
        approved = original["version"]
        identity = {key: approved[key] for key in ("slug", "author", "commit", "season")}
        if identity["author"] != login or identity["commit"] != head:
            raise ValueError("archived PR identity differs from merge event")
        files, version = packages.read_submission(identity)
        if merged_commit is not None:
            if not packages.HEX.fullmatch(merged_commit):
                raise ValueError("expected a full merge SHA")
            path = "submissions/" + identity["slug"]
            if packages.git("diff", "--name-only", head, merged_commit, "--", path):
                raise ValueError("merged submission differs from the approved head")
            packages.check_quota(merged_commit, version)
    else:
        files, version = packages.pull_request(base, head, login)
    season = version["season"]
    version.update(pr=pr, updated_at=timestamp, status="completed")
    if "NOTES.md" in files:
        version["notes"] = files["NOTES.md"].decode()
    if season == S2:
        version["lineup"] = submitted_lineup(files)
    if original and original["version"]["sha256"] != version["sha256"]:
        raise ValueError("archived qualification package differs from the merged package")
    archived = original if stage == "preview" else history.stage_manifest(runtime, pr, head, "merged")
    if archived:
        return archived
    table = portal.leaderboard(runtime, bootstrap=0)["s1" if season == S1 else "s2"]
    ranked = {opponent_key(r["version"]): r["rating"] for r in table
              if r["version"].get("pr") and r["version"]["slug"].lower() != version["slug"].lower()}
    pool = list(json.loads((ROOT / "seasons" / S1 / "decks.json").read_bytes())["decks"])
    config = load_anchors(season)
    gate_config = anchors(S1)
    gates = list(gate_config)
    options = dict(salt=config["salt"], stage="pr" if stage == "preview" else "full")
    qualification = []
    if original:
        qualification = [dict(row) for row in original["games"]]
    estimate = 0.
    if stage == "merged":
        scored = []
        for row in qualification:
            receipt = read_receipt(runtime / "matches" / row["match_id"] / "receipt.json")
            scored.append((row["opponent"], seat_score(receipt, row["challenger_seat"])))
        estimate = fixed_rating(scored, {**{k: v["rating"] for k,v in gate_config.items()}, **ranked}) or 0.
    if season == S1:
        if len(ranked) >= 10:
            # Retain the zero point when selecting representatives from the thicker graph.
            gates = ["weak", *schedule.gatekeepers(ranked, 5)]
        rows = schedule.s1_schedule(pool, gates, head, neighbors=schedule.s1_neighbors(ranked, estimate),
                                    **options)
    else:
        neighbors = schedule.s2_neighbors(ranked, estimate, head, salt=config["salt"])
        if not neighbors:
            neighbors = [a["id"] for a in config["anchors"] if a.get("lineup")]
        rows = schedule.s2_schedule(pool, gates, head, duel_gates=schedule.gatekeepers(ranked),
                                    neighbors=neighbors, **options)
    for row in rows:
        key = row["opponent"]
        row["opponent_rating"] = ranked.get(key, gate_config.get(key, {}).get("rating"))
        if key.startswith("pr/"):
            _, number, commit, slug = key.split("/", 3)
            row["opponent_version"] = {"pr": int(number), "commit": commit, "slug": slug}
        else:
            row["opponent_version"] = {"official": key}
    if stage == "merged":
        rows = qualification + rows
    return {"games": rows, "version": version}


def _origin(version):
    return {k: version[k] for k in ("pr", "commit", "author", "slug")}


def load_opponent(key, season, *, duel):
    if not key.startswith("pr/"):
        # S2 official duel anchors can have custom lineups. S1 breadth games always use presets.
        group = anchors(season if duel else S1)
        return anchor_opponent(group[key])
    _, number, commit, slug = key.split("/", 3)
    login = slug.split("__", 1)[0]
    packages.check_submission_slug(slug, login)
    if not number.isdecimal() or not packages.HEX.fullmatch(commit):
        raise ValueError("invalid frozen opponent identity")
    if subprocess.run(["git", "cat-file", "-e", commit+"^{commit}"], capture_output=True).returncode:
        subprocess.run(["git", "fetch", "--no-tags", "origin", commit], check=True)
    origin = {"pr": int(number), "commit": commit, "slug": slug, "author": login}
    files, _ = packages.read_submission(origin, require_profile=False)
    return files, origin


def shard_indices(shard, count):
    i, n = map(int, shard.split("/"))
    if n < 1 or not 0 <= i < n:
        raise ValueError("invalid shard")
    return range(i, count, n)


def evaluate_shard(document, shard, workers, runtime=RUNTIME):
    version = document["version"]
    season = version["season"]
    files, actual = packages.read_submission(_origin(version))
    if actual["sha256"] != version["sha256"]:
        raise ValueError("candidate differs from plan")
    entrant = (files, _origin(version))
    opponents, jobs, rows, reused = {}, [], [], []
    for index in shard_indices(shard, len(document["games"])):
        entry = dict(document["games"][index])
        mid = entry.pop("match_id", None)
        if mid:
            receipt = read_receipt(runtime / "matches" / mid / "receipt.json")
            bot = receipt["spec"]["bots"][entry["challenger_seat"]]
            if (bot["sha256"] != actual["sha256"] or bot.get("commit") != version["commit"]
                    or receipt["spec"].get("competition") != entry):
                raise ValueError("restored receipt differs from frozen assignment")
            reused.append((entry, receipt))
            continue
        duel = entry["category"] == "duel"
        key = (entry["opponent"], duel)
        if key not in opponents:
            opponents[key] = load_opponent(key[0], season, duel=duel)
        inputs = [entrant, opponents[key]]
        if entry["challenger_seat"]:
            inputs.reverse()
        rows.append(entry)
        jobs.append((inputs, entry["deck_ids"], entry["seed"],
                     {"competition": entry, "replay_public": index % 24 == 0}))
    played = evaluate_many(jobs, workers=workers, runtime=runtime, image=official_image(), season=season) if jobs else []
    outcomes = reused + list(zip(rows, played, strict=True))
    scores, details = [], []
    lines = [f"### {season} · {shard}", f"New games {len(played)} · reused {len(reused)}", ""]
    for row, receipt in outcomes:
        seat = row["challenger_seat"]
        scores.append((row["opponent"], seat_score(receipt, seat)))
        if receipt["status"] == "bot_fault" and receipt["fault"]["seat"] == seat and len(details) < 2:
            private = owner_report(runtime, receipt["match_id"], version["author"]) if (runtime / "matches" / receipt["match_id"] / "attempt-00001").exists() else None
            logs = private["seats"][seat] if private else {}
            tail = html.escape(public_log_tail(logs.get("compiler_stderr", "") + "\n" + logs.get("stderr", "")))
            details.append(f"{receipt['fault']['code']} · tick {receipt['fault'].get('tick', '—')}\n<pre>{tail}</pre>")
    opponents_ratings = {row["opponent"]: row.get("opponent_rating") for row, _ in outcomes}
    bound = fixed_rating(scores, opponents_ratings)
    lines.append(f"Score {sum(s for _, s in scores):g}/{len(scores)} · shard BT estimate {bound:.1f}" if bound is not None
                 else f"Score {sum(s for _, s in scores):g}/{len(scores)}")
    lines += ["", "| Opponent | Points | Games |", "|---|---:|---:|"]
    for key in sorted({key for key, _ in scores}):
        pts = [s for k,s in scores if k == key]
        lines.append(f"| {key} | {sum(pts):g} | {len(pts)} |")
    # Private fresh-match timing samples are summarized before the ephemeral worker exits.
    from workspace.challenge import report
    if played:
        lines.append(report(played, opponents_ratings, runtime))
    lines.extend(details)
    summary = "\n".join(lines) + "\n"
    if path := os.getenv("GITHUB_STEP_SUMMARY"):
        with open(path, "a", encoding="utf-8") as stream:
            stream.write(summary)
    else:
        print(summary)


def stage_summary(runtime, pr, head, stage):
    manifest = history.stage_manifest(runtime, pr, head, stage)
    if not manifest:
        raise ValueError("stage summary requires all sealed shards")
    totals = defaultdict(Counter)
    archetypes = defaultdict(Counter)
    decks = defaultdict(Counter)
    scores, ratings = [], {}
    for game in manifest["games"]:
        mid, seat = game["match_id"], game["challenger_seat"]
        receipt = read_receipt(runtime / "matches" / mid / "receipt.json")
        key = game["opponent"]
        score = seat_score(receipt, seat)
        totals[key][score] += 1
        scores.append((key, score))
        ratings[key] = game.get("opponent_rating")
        if manifest["version"]["season"] == S2:
            decks[game["deck_ids"][seat] + 1][score] += 1
            if game["category"] == "gauntlet":
                archetypes[game["deck_ids"][1 - seat]][score] += 1
    estimate = fixed_rating(scores, ratings)
    lines = [f"## {manifest['version']['season']} · {stage} · {len(scores)} games",
             f"Fixed-opponent BT estimate {estimate:+.1f}" if estimate is not None else "BT estimate pending calibration"]
    for label, values in (("Opponent", totals), ("Lineup slot", decks), ("S1 archetype", archetypes)):
        if values:
            lines += ["", f"| {label} | Wins | Draws | Losses |", "|---|---:|---:|---:|"]
            for key, counts in sorted(values.items()):
                lines.append(f"| {key} | {counts[1]} | {counts[0.5]} | {counts[0]} |")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    make = sub.add_parser("plan")
    for name in ("base", "head", "author", "date"):
        make.add_argument("--" + name, required=True)
    make.add_argument("--pr", type=int, required=True)
    make.add_argument("--stage", choices=("preview", "merged"), required=True)
    make.add_argument("--merge-commit")
    make.add_argument("--output", type=Path, required=True)
    run = sub.add_parser("evaluate")
    run.add_argument("--plan", type=Path, required=True)
    run.add_argument("--shard", required=True)
    run.add_argument("--workers", type=int, default=2)
    summary = sub.add_parser("summary")
    summary.add_argument("--pr", type=int, required=True)
    summary.add_argument("--head", required=True)
    summary.add_argument("--stage", choices=("preview", "merged"), required=True)
    args = parser.parse_args()
    if args.cmd == "plan":
        timestamp = int(datetime.fromisoformat(args.date).timestamp())
        write(args.output, plan(args.base, args.head, args.author, args.pr, args.stage, timestamp, merged_commit=args.merge_commit))
    elif args.cmd == "summary":
        print(stage_summary(RUNTIME, args.pr, args.head, args.stage))
    else:
        evaluate_shard(json.loads(args.plan.read_bytes()), args.shard, args.workers)


if __name__ == "__main__":
    main()
