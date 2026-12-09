"""Public season data consumed by the static results portal."""
import json
import re
from collections import defaultdict

PREVIEW_SEASON = "s1-preview"
LEGACY_PREVIEW_SEASON = "s0-preview"
SEASONS = {PREVIEW_SEASON: "S1 公开试跑", "s2-deckbuild": "S2 自组卡组"}
VERSION_FIELDS = ("pr", "commit", "author", "slug", "name", "method", "sha256", "status",
                  "match_id", "reason", "season", "duplicate_of", "updated_at", "track")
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
    return {key: job[key] for key in VERSION_FIELDS if key in job}


def match_record(receipt, replay):
    spec = receipt["spec"]
    deck_versions = spec.get("deck_versions") or [None, None]
    decks = spec.get("decks", [{}, {}])
    tracks = [bot.get("track") for bot in spec["bots"]]
    track = "legacy"
    if all(value in SUBMISSION_TRACKS for value in tracks):
        track = tracks[0] if tracks[0] == tracks[1] else "cross"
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
        "winner": receipt.get("result", {}).get("winner"),
        "replay": replay,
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


def html_data(season, matches, jobs, entries):
    data = {
        "season": season, "title": SEASONS[season], "matches": matches, "operations": entries,
        "versions": [
            {**job, "id": bot_id(job) if job.get("slug") else None} for job in jobs
        ],
    }
    # An entrypoint or display name may include </script>. Preserve it as JSON text.
    return json.dumps(data, ensure_ascii=False, allow_nan=False).replace("<", r"\u003c")
