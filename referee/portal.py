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
    if bot.get("official"):
        return "official:" + bot["official"]
    return "digest:" + bot["sha256"]


def version_record(job):
    return {key: job[key] for key in VERSION_FIELDS if key in job and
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


def official_benchmarks():
    """Frozen calibration rows are visual references and never occupy participant ranks."""
    from .anchors import load_anchors
    from .records import ROOT

    seasons = {}
    for key, season in (("s1", PREVIEW_SEASON), ("s2", "s2-deckbuild")):
        rows = []
        for anchor in load_anchors(season)["anchors"]:
            package = anchor["package"]
            meta = json.loads((ROOT / package / "meta.json").read_bytes())
            low, high = anchor.get("calibration_ci", [None, None])
            rows.append({"id": package.split("/")[-1], "name": meta["name"], "track": meta["track"],
                         "rating": anchor["rating"], "low": low, "high": high})
        seasons[key] = rows
    return seasons


def html_data(season, matches, jobs, entries, boards=None):
    data = {
        "season": season, "title": SEASONS[season], "matches": matches, "operations": entries,
        "leaderboard": boards or {}, "benchmarks": official_benchmarks(),
        "versions": [
            {**job, "id": bot_id(job) if job.get("slug") else None} for job in jobs
        ],
    }
    # An entrypoint or display name may include </script>. Preserve it as JSON text.
    return json.dumps(data, ensure_ascii=False, allow_nan=False).replace("<", r"\u003c")


def _fit_id(bot):
    # Distinct submissions and immutable versions stay distinct in the rating graph.
    identity = bot_id(bot)
    if identity == "official:weak":
        return identity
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

    active = {}
    graph = []
    profiles = defaultdict(list)
    excluded = withdrawn_matches(operations(records.ROOT / "seasons" / season / "operations.json"))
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
            a, b = map(_fit_id, receipt["spec"]["bots"])
            graph.append((a, b, score if seat == 0 else 1 - score))

    estimates = rating.fit_rating(graph, reference="official:weak", bootstrap=bootstrap,
                                  keep_samples=True, seed=int(season != PREVIEW_SEASON))
    rows = []
    for version in active.values():
        identifier = bot_id(version)
        estimate = estimates.get(_fit_id(version))
        scored = profiles[version["pr"], version["commit"]]
        if estimate is None or not scored:
            continue
        count = _score_line()
        for _, _, score in scored:
            _score(count, score)
        rows.append({"id": identifier, "version": version, **estimate, "updated_at": version["updated_at"],
                     "wins": count[0], "losses": count[1], "draws": count[2], "win_rate": _win_rate(count),
                     **_lineup_profile(version, scored)})
    return _rank(rows)


def _rank(rows):
    return [dict(row, rank=index) for index, row in enumerate(
        sorted(rows, key=lambda row: (-row["rating"], row["id"])), start=1
    )]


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
        if first and second:
            row["rating"] = (first["rating"] + second["rating"]) / 2
            samples = sorted((a + b) / 2 for a, b in zip(first.get("samples", []), second.get("samples", [])))
            row["low"] = samples[int((len(samples) - 1) * 0.025)] if samples else None
            row["high"] = samples[math.ceil((len(samples) - 1) * 0.975)] if samples else None
            count = [first[key] + second[key] for key in ("wins", "losses", "draws")]
            row.update(wins=count[0], losses=count[1], draws=count[2], win_rate=_win_rate(count))
            dual.append(row)
        else:
            row["rating"] = None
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
    return {"s1": s1, "s2": s2, "overall": overall}


def _md(value):
    value = html.escape(str(value), quote=False)
    return value.replace("|", "&#124;").replace("\n", " ").replace("\r", " ").replace("[", "&#91;").replace("]", "&#93;")


def markdown(boards):
    lines = ["# CR Benchmark 排行榜", "", "总榜按 S1 与 S2 各占 50% 计算。两季同以 weak = 0 为基准，"
             "高 400 分对应 10 倍胜负赔率。", "",
             "逐局回执、单科参照与公开回放见 [结果门户]"
             "(https://sterling-wong.github.io/CR-online-benchmark/)。"]
    for key, title in (("overall", "总榜"), ("s1", "S1 固定卡组榜"), ("s2", "S2 决斗榜")):
        lines.extend(("", f"## {title}", ""))
        rows = [row for row in boards[key] if row["rank"] is not None]
        if not rows:
            lines.append("暂无正式成绩。")
            continue
        lines.extend((
            "| 名次 | 选手 | 作者 | 赛道 | 模型 · 工具 | 阵容 | BT 实力值（95% CI） | 胜率 | 日期（UTC） |",
            "| ---: | --- | --- | --- | --- | --- | ---: | ---: | --- |",
        ))
        for row in rows:
            version = row["version"]
            strength = f"{row['rating']:+.0f}"
            if row["low"] is not None and row["high"] is not None:
                strength += f" ({row['low']:+.0f}, {row['high']:+.0f})"
            updated_at = datetime.fromtimestamp(row["updated_at"], timezone.utc).date().isoformat()
            cells = (row["rank"], version["name"], version["author"], version["track"],
                     " · ".join(filter(None, (version.get("model"), version.get("tool")))) or "—",
                     row.get("lineup_label") or "—", strength, f"{row['win_rate']:.1%}", updated_at)
            lines.append("| " + " | ".join(map(_md, cells)) + " |")
    return "\n".join(lines) + "\n"
