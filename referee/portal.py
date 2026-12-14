"""Public season data consumed by the static results portal."""
from datetime import datetime, timezone
import html
import json
import math
import re
from collections import defaultdict

PREVIEW_SEASON = "s1-preview"
LEGACY_PREVIEW_SEASON = "s0-preview"
SEASONS = {PREVIEW_SEASON: "S1 固定卡组榜", "s2-deckbuild": "S2 决斗榜"}
VERSION_FIELDS = ("pr", "commit", "author", "slug", "name", "method", "sha256", "status",
                  "match_id", "reason", "season", "duplicate_of", "updated_at", "track",
                  "written_by", "model", "tool", "based_on", "description", "notes", "lineup", "entrypoint",
                  "strategy_sha256", "stage", "submission_path")
SUBMISSION_TRACKS = ("code", "model")
OPERATION_KINDS = {"withdrawal", "reinstatement", "retest", "appeal", "referee_change"}


def published_season(record):
    """Select a public page without changing the sealed season of a record."""
    season = record.get("season", LEGACY_PREVIEW_SEASON)
    return PREVIEW_SEASON if season == LEGACY_PREVIEW_SEASON else season


def bot_id(bot):
    if bot.get("slug") and bot.get("author"):
        # Match the GitHub username case-insensitively. The project path is case-sensitive.
        slug = bot["slug"][len(bot["author"]) + 2:]
        return f'pr:{bot["author"].lower()}__{slug}'
    if bot.get("event_entrant"):
        return "entrant:" + bot["event_entrant"]
    if bot.get("official"):
        return "official:" + bot["official"]
    return "digest:" + bot["sha256"]


def version_record(job):
    fields = VERSION_FIELDS if "pr" in job else (*VERSION_FIELDS, "event_entrant")
    return {key: job[key] for key in fields if key in job and
            (key != "notes" or isinstance(job[key], str) and len(job[key].encode()) <= 64 * 1024)}


def match_record(receipt, replay):
    spec = receipt["spec"]
    deck_versions = spec.get("deck_versions") or [None, None]
    decks = spec.get("decks", [{}, {}])
    tracks = [bot.get("track") for bot in spec["bots"]]
    track = "legacy"
    if all(value in SUBMISSION_TRACKS for value in tracks):
        track = tracks[0] if tracks[0] == tracks[1] else "cross"
    winner = receipt.get("result", {}).get("winner")
    if receipt["status"] == "bot_fault":
        winner = 1 - receipt["fault"]["seat"]
    return {
        "id": receipt["match_id"],
        "track": track,
        "status": receipt["status"],
        "fault": receipt.get("fault", {}).get("code"),
        "bots": [{**version_record(bot), "id": bot_id(bot)} for bot in spec["bots"]],
        "decks": [
            {"id": deck_id, "version": deck_version,
             "cards": deck.get("card_keys") or [card["d"] for card in deck.get("sp", [])]}
            for deck_id, deck_version, deck in zip(spec["deck_ids"], deck_versions, decks, strict=True)
        ],
        "winner": winner,
        "replay": replay,
        "competition": spec.get("competition"),
    }


def operations(path):
    if not path.is_file():
        return []
    entries = json.loads(path.read_bytes())
    if not isinstance(entries, list):
        raise ValueError(f"expected a list of operations in {path}")
    ids = set()
    for record in entries:
        if (not isinstance(record, dict)
                or set(record) - {"id", "date", "kind", "summary", "matches", "reference"}
                or not all(isinstance(record.get(key), str) and record[key].strip()
                           for key in ("id", "date", "kind", "summary", "reference"))
                or record["kind"] not in OPERATION_KINDS
                or record["id"] in ids):
            raise ValueError(f"invalid public operation in {path}")
        matches = record.get("matches", [])
        if (not isinstance(matches, list)
                or not all(isinstance(mid, str) and re.fullmatch(r"[0-9a-f]{64}", mid)
                           for mid in matches)
                or record["kind"] in {"withdrawal", "reinstatement", "retest"} and not matches):
            raise ValueError(f"invalid public operation targets in {path}")
        ids.add(record["id"])
    return entries


def withdrawn_matches(entries):
    removed = set()
    for record in entries:
        if record["kind"] == "withdrawal":
            removed.update(record["matches"])
        elif record["kind"] == "reinstatement":
            removed.difference_update(record["matches"])
    return removed


def resolve_official_history(matches, official_versions):
    by_digest = defaultdict(set)
    methods = {}
    for version in official_versions:
        sha = version["sha256"]
        by_digest[sha].add(bot_id(version))
        if version.get("method"):
            methods[sha] = version["method"]

    def resolve(bot):
        sha = bot["sha256"]
        ids = by_digest.get(sha, ())
        if bot["id"] != "digest:" + sha or len(ids) != 1:
            return bot
        result = {**bot, "id": next(iter(ids))}
        if not result.get("method") and sha in methods:
            result["method"] = methods[sha]
        return result

    return [{**match, "bots": [resolve(bot) for bot in match["bots"]]} for match in matches]


def official_benchmarks(*, candidate=False):
    """Frozen calibration rows are visual references and never occupy participant ranks."""
    from .anchors import load_anchors
    from .records import ROOT

    seasons = {}
    for key, season in (("s1", PREVIEW_SEASON), ("s2", "s2-deckbuild")):
        rows = []
        config = load_anchors(season)
        anchors = config["anchors"]
        if candidate and key == "s1":
            covered = {row["id"] for row in anchors}
            anchors += [row for row in load_anchors(season, candidate=True)["anchors"] if row["id"] not in covered]
        weak = next((row["rating"] for row in anchors if row["id"] == "weak"), None)
        for anchor in anchors:
            package = anchor["package"]
            path = ROOT / package / "meta.json"
            if anchor["rating"] is None and not path.is_file():
                continue
            meta = json.loads(path.read_bytes())
            low, high = anchor.get("calibration_ci", [None, None])
            value = anchor["rating"]
            rows.append({"id": package.split("/")[-1], "name": meta["name"], "track": meta["track"],
                         "rating": value, "low": low, "high": high,
                         "rating_basis": config["rating_basis"], "candidate": value is None,
                         "overall_rating": value - weak if key == "s1" and None not in (value, weak) else value})
        seasons[key] = rows
    return seasons


def html_data(season, matches, jobs, entries, boards=None):
    data = {
        "season": season, "title": SEASONS[season], "matches": matches, "operations": entries,
        "leaderboard": boards or {}, "benchmarks": official_benchmarks(candidate=True),
        "versions": [
            {**job, "id": bot_id(job) if job.get("slug") or job.get("event_entrant") else None} for job in jobs
        ],
    }
    # An entrypoint or display name may include </script>. Preserve it as JSON text.
    return json.dumps(data, ensure_ascii=False, allow_nan=False).replace("<", r"\u003c")


def _fit_id(bot, s1_strong_sha=None):
    # Distinct submissions and immutable versions stay distinct in the rating graph.
    identity = bot_id(bot)
    if identity == "official:weak":
        return identity
    if (s1_strong_sha is not None and identity in ("official:strong", "digest:" + s1_strong_sha)
            and bot["sha256"] == s1_strong_sha):
        return "official:strong"
    return f"{identity}@{bot['sha256']}"


def _updated(version):
    return version["updated_at"], version["pr"], version["commit"]


def _score_line():
    return [0, 0, 0]


def _score(count, value):
    count[0 if value == 1 else 1 if value == 0 else 2] += 1


def _win_rate(count):
    return count[0] / sum(count) if any(count) else None


def _lineup_profile(version, own_matches):
    if published_season(version) == PREVIEW_SEASON:
        return {}
    from engine.season import load_season

    lineup = version.get("lineup", {})
    pool = load_season()
    archetype_names = pool.get("names", {})
    deck_rows = {}
    for slot, deck in enumerate(lineup.get("decks", [])):
        cards = deck.get("card_keys") or [row["d"] for row in deck.get("sp", [])]
        tower = deck.get("sc", [{}])[0].get("d")
        deck_rows[slot] = {"cards": cards, "tower": tower}
    deck_counts = defaultdict(_score_line)
    gauntlet = defaultdict(_score_line)
    series = {}
    for row, receipt, score in own_matches:
        seat = row["challenger_seat"]
        slot, peer = row["deck_ids"][seat], row["deck_ids"][1 - seat]
        if type(slot) is int:
            slot = 0 if lineup.get("mode") == "one-trick" else slot
            deck = receipt["spec"]["decks"][seat]
            deck_rows.setdefault(slot, {"cards": deck["card_keys"], "tower": deck["sc"][0]["d"]})
            _score(deck_counts[slot], score)
        if row["category"] == "gauntlet":
            _score(gauntlet[peer], score)
        elif row["category"] == "duel":
            opponent = receipt["spec"]["bots"][1 - seat]
            item = series.setdefault(row["series"], {
                "series": row["series"], "opponent": opponent["name"], "games": _score_line(),
            })
            _score(item["games"], score)
    return {
        "lineup_label": lineup.get("label", ""),
        "lineup": [{"slot": slot, **deck_rows[slot], "games": deck_counts[slot],
                    "win_rate": _win_rate(deck_counts[slot])} for slot in sorted(deck_rows)],
        "archetypes": [{"id": key, "name": archetype_names.get(key, ""),
                        "games": gauntlet[key], "win_rate": _win_rate(gauntlet[key])}
                       for key in pool["decks"]],
        "series": sorted(series.values(), key=lambda item: item["series"]),
    }


def _season_board(runtime, season, series, bootstrap):
    from . import rating, records
    from .anchors import S1_BASIS, S2_BASIS, s1_legacy_anchors

    s1 = season == PREVIEW_SEASON
    strong_sha = (next(row["sha256"] for row in s1_legacy_anchors()["anchors"] if row["id"] == "strong")
                  if s1 else None)

    active = {}
    graph = []
    profiles = defaultdict(list)
    excluded = withdrawn_matches(operations(records.ROOT / "seasons" / season / "operations.json"))
    opening_ids = {}
    if s1 and (runtime / "s1-opening").exists():
        from . import s1_opening

        plan, receipts, calibration, updated = s1_opening.read(runtime)
        graph.extend(calibration)
        opening_ids = {(row["id"], row["sha256"]): row["id"] for row in plan["roster"] + plan["anchors"]}
        for row in plan["roster"]:
            identifier = row["id"]
            active[identifier, "code"] = {
                **{key: row[key] for key in ("name", "model", "tool", "track", "sha256")},
                "event_entrant": identifier.removeprefix("entrant:"), "author": "S1 横评",
                "season": season, "updated_at": updated, "stage": "opening", "status": "completed",
            }
        for game in plan["games"]:
            receipt = receipts[game["id"]]
            if receipt["match_id"] in excluded:
                continue
            a, b = game["players"]
            score = rating.seat_score(receipt, 0)
            graph.append((a, b, score))
            for seat, (key, value) in enumerate(((a, score), (b, 1 - score))):
                if (key, "code") not in active:
                    continue
                if not profiles[key]:
                    # Preserve the package profile while giving the frozen roster display priority.
                    active[key, "code"] = {
                        **version_record(receipt["spec"]["bots"][seat]), **active[key, "code"],
                        "match_id": receipt["match_id"],
                    }
                profiles[key].append((game, receipt, value))

    def node(bot):
        # The opening graph uses the original event IDs for these exact frozen versions.
        key = (bot_id(bot), bot["sha256"])
        if bot.get("event_entrant") and key not in opening_ids:
            raise ValueError("ranked opponent missing from the approved S1 opening")
        return opening_ids.get(key) or _fit_id(bot, strong_sha)

    maintainers = set()
    if season != PREVIEW_SEASON:
        path = records.ROOT / "seasons" / season / "maintainers.json"
        if path.is_file():
            maintainers = {name.lower() for name in json.loads(path.read_bytes())}
    for manifest in sorted(series, key=lambda row: _updated(row["version"])):
        version = manifest["version"]
        if published_season(version) != season:
            continue
        author = version["author"].lower()
        slot = (bot_id(version), version["track"])
        if season != PREVIEW_SEASON and author not in maintainers:
            slot = (author, version["track"])
        active[slot] = version

        version_key = (version["pr"], version["commit"])
        for row in manifest["games"]:
            mid = row["match_id"]
            if mid in excluded:
                continue
            receipt = records.read_receipt(runtime / "matches" / mid / "receipt.json")
            seat = row["challenger_seat"]
            score = rating.seat_score(receipt, seat)
            profiles[version_key].append((row, receipt, score))
            a, b = (node(bot) for bot in receipt["spec"]["bots"])
            graph.append((a, b, score if seat == 0 else 1 - score))

    weak_id = "official:weak"
    weak_ratings = {}
    if s1:
        estimates = rating.fit_rating(graph, reference="official:strong", bootstrap=bootstrap, keep_samples=True)
        if weak_id not in estimates:
            # A disconnected legacy component still supports its original weak-based total.
            weak_ratings = rating.fit_rating(graph, reference=weak_id, bootstrap=bootstrap, keep_samples=True)
    else:
        estimates = rating.fit_rating(graph, reference=weak_id, bootstrap=bootstrap, keep_samples=True, seed=1)
    rows = []
    for version in active.values():
        identifier = bot_id(version)
        fit_id = node(version)
        estimate = estimates.get(fit_id)
        scored = profiles[identifier if version.get("event_entrant") else (version["pr"], version["commit"])]
        if not scored or (not s1 and estimate is None):
            continue
        count = _score_line()
        for _, _, score in scored:
            _score(count, score)
        row = {"id": identifier, "version": version, "updated_at": version["updated_at"],
               "wins": count[0], "losses": count[1], "draws": count[2], "win_rate": _win_rate(count),
               "rating_basis": S1_BASIS if s1 else S2_BASIS,
               **_lineup_profile(version, scored)}
        if estimate is None:
            row.update(rating=None, low=None, high=None, calibration_reason="没有连通原版 strong 的有效对局")
        else:
            row.update(estimate)
        if s1:
            if estimate is not None and (weak := estimates.get(weak_id)) is not None:
                row.update(overall_rating=estimate["rating"] - weak["rating"],
                           overall_samples=[point - origin for point, origin in
                                            zip(estimate["samples"], weak["samples"], strict=True)])
            elif (old := weak_ratings.get(fit_id)) is not None:
                row.update(overall_rating=old["rating"], overall_samples=old["samples"],
                           overall_reason="沿用有 weak 连通证据的历史标尺")
            else:
                row["overall_rating"] = None
        rows.append(row)
    return _rank(rows)


def _rank(rows):
    ready = sorted((row for row in rows if row["rating"] is not None),
                   key=lambda row: (-row["rating"], row["id"]))
    pending = sorted((row for row in rows if row["rating"] is None), key=lambda row: row["id"])
    return ([dict(row, rank=index) for index, row in enumerate(ready, start=1)]
            + [dict(row, rank=None) for row in pending])


def _overall(s1, s2):
    lineage = {}
    for rows, key in ((s1, "s1"), (s2, "s2")):
        for row in rows:
            # The same repository submission directory identifies a project across seasons.
            lineage.setdefault((row["id"], row["version"]["track"]), {})[key] = row
    dual, single = [], []
    for scores in lineage.values():
        best = max(scores.values(), key=lambda row: row["updated_at"])
        first, second = scores.get("s1"), scores.get("s2")
        row = {**best, "s1": first, "s2": second, "rank": None,
               "lineup_label": second["lineup_label"] if second else ""}
        if first and second and first["overall_rating"] is not None and second["rating"] is not None:
            row["rating"] = (first["overall_rating"] + second["rating"]) / 2
            row["rating_basis"] = "overall-weak-v1"
            samples = sorted((a + b) / 2 for a, b in
                             zip(first["overall_samples"], second["samples"], strict=True))
            row["low"] = samples[int((len(samples) - 1) * 0.025)] if samples else None
            row["high"] = samples[math.ceil((len(samples) - 1) * 0.975)] if samples else None
            if reason := first.get("overall_reason"):
                row["calibration_reason"] = reason
            else:
                row.pop("calibration_reason", None)
            count = [first[key] + second[key] for key in ("wins", "losses", "draws")]
            row.update(wins=count[0], losses=count[1], draws=count[2], win_rate=_win_rate(count))
            dual.append(row)
        else:
            row.update(rating=None, low=None, high=None)
            if first and second:
                row["calibration_reason"] = "S1 对局缺少可核验的 weak 基准"
            single.append(row)
    return _rank(dual) + sorted(single, key=lambda row: row["id"])


def leaderboard(runtime, *, bootstrap=200):
    """Build both official ladders and overall scores from complete merged stages."""
    from .history import series_for

    stages = list(series_for(runtime, "merged"))
    s1 = _season_board(runtime, PREVIEW_SEASON, stages, bootstrap)
    s2 = _season_board(runtime, "s2-deckbuild", stages, bootstrap)
    overall = _overall(s1, s2)
    for row in (*s1, *s2, *overall):
        row.pop("samples", None)
        row.pop("overall_samples", None)
    return {"s1": s1, "s2": s2, "overall": overall}


def _md(value):
    value = html.escape(str(value), quote=False)
    return value.replace("|", "&#124;").replace("\n", " ").replace("\r", " ").replace("[", "&#91;").replace("]", "&#93;")


def markdown(boards):
    lines = ["# CR Benchmark 排行榜", "", "S1 以 strong = 0 为基准。S2 与总榜保留 weak = 0。"
             "总榜先将 S1 换算为 weak 基准，再与 S2 各占 50%。高 400 分对应 10 倍胜负赔率。", "",
             "逐局回执、单科参照与公开回放见 [结果门户]"
             "(https://sterling-wong.github.io/CR-online-benchmark/)。"]
    for key, title in (("overall", "总榜"), ("s1", "S1 固定卡组榜"), ("s2", "S2 决斗榜")):
        lines.extend(("", f"## {title}", ""))
        rows = [row for row in boards[key] if row["rank"] is not None or row.get("calibration_reason")]
        if not rows:
            lines.append("暂无正式成绩。")
            continue
        lines.extend((
            "| 名次 | 选手 | 作者 | 赛道 | 模型 · 工具 | 阵容 | BT 实力值（95% CI） | 胜率 | 日期（UTC） |",
            "| ---: | --- | --- | --- | --- | --- | ---: | ---: | --- |",
        ))
        for row in rows:
            version = row["version"]
            strength = (f"{row['rating']:+.0f}" if row["rating"] is not None
                        else "未定标 · " + row["calibration_reason"])
            if row["low"] is not None and row["high"] is not None:
                strength += f" ({row['low']:+.0f}, {row['high']:+.0f})"
            if row["rating"] is not None and row.get("calibration_reason"):
                strength += " · " + row["calibration_reason"]
            updated_at = datetime.fromtimestamp(row["updated_at"], timezone.utc).date().isoformat()
            cells = (row["rank"] if row["rank"] is not None else "—", version["name"], version["author"], version["track"],
                     " · ".join(filter(None, (version.get("model"), version.get("tool")))) or "—",
                     row.get("lineup_label") or "—", strength, f"{row['win_rate']:.1%}", updated_at)
            lines.append("| " + " | ".join(map(_md, cells)) + " |")
    return "\n".join(lines) + "\n"
