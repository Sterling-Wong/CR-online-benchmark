"""Freeze independent S1 entrants, calibration provenance and seat assignments."""
from datetime import datetime
import hashlib
from itertools import combinations
import json
from pathlib import Path
import re

from engine.runtime import LOCK
from engine.season import load_season

from . import anchors, calibration_audit, packages, records, schedule
from .compiler import SDK, SDK_FILES, compiler_identity
from .deckbuild import S1
from .evaluate import _environment, _version, source_hash
from .prebuild import compiler_fingerprint
from .rating import seat_score
from .runner import official_image

SCHEMA = "cr.s1-event.v1"
ROSTER_SCHEMA = "cr.s1-event-roster.v1"
SCHEDULE = "cr.s1-event-schedule.v1"
FIXTURES = records.ROOT / "tests/fixtures/s1-event"
EVENT_ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9-]{0,63}")
MODES = ("official", "rehearsal", "smoke")
ANCHORS = ("weak", "mid", "strong", "moonlight_ppo_basic_128", "expert", "master")
REFERENCE = "official:strong"
QUALIFYING_GAMES = {"fast": 24, "pr": 144, "full": 600}
SHA = re.compile(r"[a-f0-9]{64}")
ROSTER_FIELDS = {"id", "name", "model", "tool", "package", "timeline", "referee_package_sha256"}


def valid_event_id(value):
    return isinstance(value, str) and EVENT_ID.fullmatch(value) is not None


def _sha(value):
    return isinstance(value, str) and SHA.fullmatch(value) is not None


def _path(root, name):
    if not isinstance(name, str):
        raise ValueError("expected a relative collection path")
    packages.check_name(name)
    cursor = root
    for part in Path(name).parts:
        cursor /= part
        if cursor.is_symlink():
            raise ValueError(f"symlink in collection path: {name}")
    if not cursor.exists():
        raise ValueError(f"missing collection entry: {name}")
    return cursor


def _public_text(text, field, *, optional=False):
    if text is None and optional:
        return None
    if not isinstance(text, str) or not text.strip() or len(text) > 160 or not text.isprintable():
        raise ValueError(f"invalid entrant {field}")
    return text


def _timestamp(value):
    timestamp = datetime.fromisoformat(value)
    if timestamp.utcoffset() is None:
        raise ValueError("封箱时间须包含时区")
    return timestamp.timestamp()


def _sealed(timeline_path, package, sha256):
    from workspace.timer import SCHEMA as TIMER_SCHEMA, _check_participant_materials, _package_info

    timeline = json.loads(timeline_path.read_bytes())
    if (timeline.get("schema") != TIMER_SCHEMA or timeline.get("season") != "s1"
            or timeline.get("track") != "code" or timeline.get("referee_package_sha256") != sha256
            or not _sha(timeline.get("final_package_sha256"))):
        raise ValueError("invalid S1 code seal or referee package SHA-256")
    active, budget = timeline.get("active_seconds"), timeline.get("budget_seconds")
    if (type(active) not in (int, float) or type(budget) is not int
            or not 0 <= active < budget or timeline.get("overtime_seconds") != 0):
        raise ValueError("S1 seal must be completed before the active time budget expires")
    season, _ = packages.check_submission_path(timeline.get("package"))
    if season != S1:
        raise ValueError("sealed package path is outside S1")
    if any(path.is_symlink() for name in ("DEVLOG.md", "POSTMORTEM.md", "highlights")
           for path in (timeline_path.parent / name, *(timeline_path.parent / name).glob("*"))):
        raise ValueError("symlinks are forbidden in seal materials")
    _check_participant_materials(timeline_path.parent, package)
    if _package_info(package)["sha256"] != timeline["final_package_sha256"]:
        raise ValueError("timer snapshot SHA-256 differs from the collected package")

    events = timeline["events"]
    if not events or [event["index"] for event in events] != list(range(1, len(events) + 1)):
        raise ValueError("invalid sealed event sequence")
    start, finish = events[0], events[-1]
    smoke = next((row for row in reversed(events) if row["kind"] == "smoke"), {})
    challenge = next((row for row in reversed(events) if row["kind"].startswith("challenge")), {})
    metrics = challenge.get("metrics", {})
    if (start["kind"] != "start" or finish["kind"] != "finish"
            or finish.get("package_sha256") != timeline["final_package_sha256"]
            or _timestamp(timeline["started_at"]) != _timestamp(start["timestamp"])
            or _timestamp(timeline["finished_at"]) != _timestamp(finish["timestamp"])
            or smoke.get("referee_package_sha256") != sha256
            or smoke.get("metrics", {}).get("passed") is not True
            or challenge.get("referee_package_sha256") != sha256
            or type(metrics.get("faults")) is not int or metrics["faults"] != 0
            or type(metrics.get("matches")) is not int
            or metrics["matches"] != QUALIFYING_GAMES.get(metrics.get("mode"))
            or not smoke["index"] < challenge["index"] < finish["index"]
            or not (_timestamp(timeline["started_at"]) <= smoke["started_epoch"]
                    <= smoke["completed_epoch"] <= challenge["started_epoch"]
                    <= challenge["completed_epoch"] < _timestamp(timeline["finished_at"]) + 1)):
        raise ValueError("seal is missing successful final acceptance in smoke/challenge/finish order")
    return timeline


def _entrant(identifier, name, model, tool, files, seal=None):
    inspected = packages.inspect(files, require_profile=True, season=S1)
    if inspected["track"] != "code":
        raise ValueError(f"{identifier} is outside the S1 code track")
    key = "entrant:" + identifier
    entry = files, {"event_entrant": identifier}
    version = {"id": key, "name": _public_text(name, "name"), "model": _public_text(model, "model", optional=True),
               "tool": _public_text(tool, "tool", optional=True), "track": "code",
               "sha256": inspected["sha256"], "version_sha256": records.digest(_version(entry))}
    if seal:
        commit = seal.get("git_head")
        if commit is not None and (not isinstance(commit, str) or not packages.HEX.fullmatch(commit)):
            raise ValueError(f"{identifier} has an invalid sealed Git revision")
        version.update(seal_sha256=records.digest(seal), commit=commit)
    return version, entry


def collect(roster_path, collection):
    document = json.loads(roster_path.read_bytes())
    rows = document.get("entrants")
    if document.get("schema") != ROSTER_SCHEMA or not isinstance(rows, list) or len(rows) < 2:
        raise ValueError("provide a versioned roster with at least two entrants")
    seen = set()
    paths = set()
    entries = {}
    roster = []
    for row in rows:
        if not isinstance(row, dict) or set(row) != ROSTER_FIELDS:
            raise ValueError("invalid roster entry fields")
        identifier = row["id"]
        if not isinstance(identifier, str) or not packages.BOT_SLUG.fullmatch(identifier):
            raise ValueError("expected unique ASCII entrant IDs")
        if identifier.casefold() in seen:
            raise ValueError(f"duplicate entrant ID: {identifier}")
        seen.add(identifier.casefold())
        package = _path(collection, row["package"])
        timeline = _path(collection, row["timeline"])
        if {package, timeline} & paths:
            raise ValueError("a collected package or seal appears more than once")
        paths.update((package, timeline))
        files = packages.directory(package)
        sha256 = packages.inspect(files, require_profile=True, season=S1)["sha256"]
        if sha256 != row["referee_package_sha256"]:
            raise ValueError(f"{identifier} differs from expected referee package SHA-256")
        seal = _sealed(timeline, package, sha256)
        version, entry = _entrant(identifier, row["name"], row["model"], row["tool"], files, seal)
        roster.append(version)
        entries[version["id"]] = entry
    return sorted(roster, key=lambda row: row["id"]), entries


def fixtures():
    roster = []
    entries = {}
    for identifier in ("cycle", "pressure", "reserve"):
        files = packages.directory(FIXTURES / identifier)
        version, entry = _entrant(identifier, f"S1 rehearsal {identifier}", "Codex", "Codex", files)
        roster.append(version)
        entries[version["id"]] = entry
    return roster, entries


def official_anchors(config):
    if set(row["id"] for row in config["anchors"]) != set(ANCHORS):
        raise ValueError("the independent S1 event requires all six official anchors")
    result = []
    entries = {}
    for row in config["anchors"]:
        entry = anchors.anchor_opponent(row)
        version = _version(entry)
        identifier = "official:" + row["id"]
        result.append({"id": identifier, "name": version["name"], "track": version["track"],
                       "sha256": version["sha256"], "version_sha256": records.digest(version),
                       "frozen_rating": row["rating"], "frozen_ci": row.get("calibration_ci")})
        entries[identifier] = entry
    return result, entries


def calibration(config, report, runtime):
    """Verify source receipts and recalibrate on precisely those results at publication."""
    frozen = config.get("calibration", {})
    if (config.get("reference") != "strong" or frozen.get("failed_checks") != []
            or frozen.get("games") != 9000 or not _sha(frozen.get("receipts_sha256"))
            or any(row["rating"] is None for row in config["anchors"])
            or next(row for row in config["anchors"] if row["id"] == "strong")["rating"] != 0):
        raise ValueError("official S1 event requires six released anchors on the strong = 0 scale")
    _, entries, jobs = anchors.calibration_schedule(S1)
    if len(jobs) != 9000 or report is None or runtime is None:
        raise ValueError("provide the full six-anchor calibration report and ledger")
    frozen_environment = _calibrated_environment(config, receipts=True)
    receipts = calibration_audit.recover_manifest(report, runtime, jobs, entries, S1,
                                                  engine_lock=frozen_environment["crforge_lock"])
    evidence, _ = anchors.summarize(receipts)
    if (evidence["receipts_sha256"] != frozen["receipts_sha256"]
            or any(r["status"] != "completed" for r in receipts) or any(evidence["timeouts"].values())
            or any(r["spec"]["runtime"] != "docker" for r in receipts)):
        raise ValueError("calibration receipts differ from the released evidence")
    if any(any(receipt["spec"].get(key) != value for key, value in frozen_environment.items())
           for receipt in receipts):
        raise ValueError("calibration is inconsistent with the released evaluation environment")
    document = {"status": "audited", "games": len(receipts), "sha256": evidence["receipts_sha256"],
                "environment_sha256": records.digest(frozen_environment)}
    games = [(*(f"official:{bot['official']}" for bot in receipt["spec"]["bots"]), seat_score(receipt, 0))
             for receipt in receipts]
    return document, games



def _calibrated_environment(config, *, receipts=False):
    """Keep the measured source pinned when a schedule amendment changes the event planner."""
    locked = config["calibration"]["environment"]
    keys = ("referee_sha256", "image", "engine_build", "crforge_lock", "runtime", "limits")
    compilers = locked.get("compilers", [])
    if (len(compilers) != 1 or locked.get("runtime") != "docker"
            or not isinstance(locked.get("image"), str)
            or not compilers[0].startswith("docker-compiler:")):
        raise ValueError("official calibration requires Docker with the frozen C++ compiler")
    result = {**{key: locked[key] for key in keys}, "compiler": compilers[0]}
    if amendment := config.get("calibration_amendment"):
        if (locked["referee_sha256"] != amendment["receipt_referee_sha256"]
                or not _sha(amendment["event_referee_sha256"])):
            raise ValueError("invalid S1 calibration amendment source binding")
        if not receipts:
            result["referee_sha256"] = amendment["event_referee_sha256"]
            if "event_compiler" in amendment:
                if not re.fullmatch(r"docker-compiler:[0-9a-f]{64}", amendment["event_compiler"]):
                    raise ValueError("invalid event compiler fingerprint")
                result["compiler"] = amendment["event_compiler"]
            if "event_engine_build" in amendment:
                build = amendment["event_engine_build"]
                if (LOCK != {**locked["crforge_lock"], "patch_sha256": build["patch_sha256"]}
                        or build != {**locked["engine_build"], "patch_sha256": LOCK["patch_sha256"],
                                     "digests": {**locked["engine_build"]["digests"],
                                                 "env/lib": build["digests"]["env/lib"]}}
                        or not _sha(build["digests"]["env/lib"])):
                    raise ValueError("engine amendment may only replace the pinned Java patch and libraries")
                result.update(engine_build=build, crforge_lock=LOCK)
    return result


def games_for(event, mode, roster, anchor_ids, deck_ids):
    """Use a shared anchor exam and a deterministic ID-keyed series per entrant pair."""
    salt = f"{SCHEDULE}/{event}"
    shared = schedule.s1_schedule(deck_ids, anchor_ids, event, salt=salt)
    games = []

    def append(rows, entrant, opponent=None):
        for row in rows:
            other = opponent or row["opponent"]
            seat = row["challenger_seat"]
            pair = f"{entrant}/{other}/{row['schedule_id'].rsplit('-', 1)[0]}"
            games.append({"id": f"{pair}/{seat}", "pair": pair,
                          "players": [entrant, other] if seat == 0 else [other, entrant],
                          "category": row["category"], "deck_ids": row["deck_ids"], "seed": row["seed"],
                          "selected_replay": False})

    rows = shared
    if mode == "smoke":
        mirrors = {anchor: [row for row in shared if row["opponent"] == anchor and row["category"] == "mirror"]
                   for anchor in anchor_ids}
        rows = [row for anchor in anchor_ids for row in mirrors[anchor][:2]]
    for entrant in roster[:1] if mode == "smoke" else roster:
        start = len(games)
        append(rows, entrant)
        if mode == "smoke":
            games[start]["selected_replay"] = True

    for a, b in combinations(roster, 2):
        rows = schedule.s1_schedule(deck_ids, [b], f"{a}/{b}", salt=salt)
        start = len(games)
        append(rows[:2] if mode == "smoke" else rows, a, b)
        games[start]["selected_replay"] = True
        if mode == "smoke":
            break
    return games


def environment():
    return {**_environment(False, official_image()), "compiler": compiler_fingerprint(compiler_identity())}


def _in_round(game, ids):
    return all(key.startswith("official:") or key in ids for key in game["players"])


def game_plan_id(plan, game):
    """A game belongs to the first frozen roster containing both players."""
    for previous in plan.get("previous_rounds", []):
        if _in_round(game, previous["ids"]):
            return previous["plan_id"]
    return plan["plan_id"]


def _verify_rounds(plan):
    """Reconstruct each ancestor byte-for-byte from the expanded schedule."""
    if "previous_rounds" not in plan:
        return
    history = plan["previous_rounds"]
    if plan["mode"] != "official" or not plan["environment"] or not isinstance(history, list) or not history:
        raise ValueError("only bound official events can be extended")
    current = {row["id"] for row in plan["roster"]}
    earlier = set()
    for index, previous in enumerate(history):
        ids = set(previous["ids"])
        if len(ids) < 2 or not earlier < ids < current or sorted(ids) != previous["ids"]:
            raise ValueError("each round must strictly expand the frozen roster")
        ancestor = {k: v for k, v in plan.items() if k not in ("previous_rounds", "plan_id")}
        ancestor["roster"] = [row for row in plan["roster"] if row["id"] in ids]
        ancestor["games"] = [game for game in plan["games"] if _in_round(game, ids)]
        if index:
            ancestor["previous_rounds"] = history[:index]
        if records.digest(ancestor) != previous["plan_id"]:
            raise ValueError("expanded schedule differs from a frozen ancestor")
        earlier = ids


def extend_plan(plan, previous):
    if "recovery" in previous:
        plan["recovery"] = previous["recovery"]
    plan["previous_rounds"] = [*previous.get("previous_rounds", []),
                               {"plan_id": previous["plan_id"], "ids": sorted(r["id"] for r in previous["roster"])}]
    _verify_rounds(plan)


def _verify_recovery(plan):
    """Reconstruct the original draw. Only the evaluator binding may change."""
    if "recovery" not in plan:
        return
    recovery = plan["recovery"]
    if (plan["mode"] != "official" or not plan["environment"]
            or not packages.HEX.fullmatch(recovery["commit"]) or type(recovery["run"]) is not int
            or recovery["run"] <= 0 or not recovery["receipts"]):
        raise ValueError("invalid recovery source")
    original = {k: v for k, v in plan.items() if k not in ("plan_id", "recovery", "previous_rounds")}
    if plan.get("previous_rounds"):
        ids = set(plan["previous_rounds"][0]["ids"])
        original["roster"] = [row for row in plan["roster"] if row["id"] in ids]
        original["games"] = [g for g in plan["games"] if _in_round(g, ids)]
    env = recovery["environment"]
    original.update(environment=env, referee_sha256=env["referee_sha256"], engine_lock=env["crforge_lock"],
                    anchor_config_sha256=recovery["anchor_config_sha256"])
    if (records.digest(original) != recovery["plan_id"]
            or not recovery["receipts"].keys() <= {g["id"] for g in original["games"]}
            or not all(_sha(sha) for sha in recovery["receipts"].values())):
        raise ValueError("recovery differs from the original draw")


def recover_plan(plan, original, receipts, *, run, commit):
    """Pin verified results from an interrupted first round without resealing them."""
    if any(k in p for p in (plan, original) for k in ("previous_rounds", "recovery")):
        raise ValueError("recovery requires two first-round plans")
    source = {k: original[k] for k in ("plan_id", "environment", "anchor_config_sha256")}
    data = {k: v for k, v in plan.items() if k != "plan_id"}
    data["recovery"] = dict(source, run=run, commit=commit, receipts=receipts)
    _verify_recovery(data)
    return {**data, "plan_id": records.digest(data)}


def make_plan(event, mode, *, roster_path=None, collection=None, report=None, calibration_runtime=None,
              bind_environment=False, entrants=None, environment_from=None, calibrated=False, extend=None):
    if not valid_event_id(event) or mode not in MODES:
        raise ValueError("invalid S1 event ID or mode")
    if (calibrated or extend) and mode != "official":
        raise ValueError("calibrated plans and extensions require official mode")
    if mode == "official":
        if roster_path is None or collection is None or ((bind_environment or environment_from or calibrated or extend) and entrants is None):
            raise ValueError("official mode needs --roster and --collection, plus --entrants for evaluation")
        roster, inputs = collect(roster_path, collection)
    else:
        if roster_path is not None or collection is not None or entrants is not None:
            raise ValueError("only repository-owned fixtures may enter smoke or rehearsal mode")
        roster, inputs = fixtures()
    config = anchors.load_anchors(S1, candidate=(mode != "official"))
    anchor_rows, _ = official_anchors(config)
    if mode == "official":
        provenance, _ = calibration(config, report, calibration_runtime)
    else:
        provenance = {"status": "test-only", "games": 0}
    referee = source_hash()
    bound = environment() if bind_environment else None
    if calibrated or extend:
        bound = _calibrated_environment(config)
        if bound["referee_sha256"] != referee:
            raise ValueError("source differs from the released event evaluator")
    if environment_from is not None:
        previous = read_plan(environment_from)
        bound = previous["environment"]
        if bound is None or previous["referee_sha256"] != referee or previous["engine_lock"] != LOCK:
            raise ValueError("source plan has no compatible bound environment")
    if bound is not None and mode == "official" and bound != _calibrated_environment(config):
        raise ValueError("event evaluator differs from the audited calibration environment")
    deck_pool = load_season()
    games = games_for(event, mode, [row["id"] for row in roster], [row["id"] for row in anchor_rows],
                      list(deck_pool["decks"]))
    # Staging contains only files already approved by the S1 package validator.
    if entrants is not None:
        for key, (files, _) in inputs.items():
            target = entrants / key.partition(":")[2]
            if target.exists():
                if packages.directory(target) != files:
                    raise ValueError(f"staged package differs from the frozen roster: {key}")
            else:
                packages.materialize(files, target)
    plan = {"schema": SCHEMA, "schedule": SCHEDULE, "season": S1, "event": event, "mode": mode,
            "reference": REFERENCE, "roster": roster, "anchors": anchor_rows, "calibration": provenance,
            "anchor_config_sha256": records.digest(config), "deck_pool_sha256": records.digest(deck_pool),
            "referee_sha256": referee, "engine_lock": LOCK,
            "sdk_sha256": {name: hashlib.sha256((SDK / name).read_bytes()).hexdigest() for name in SDK_FILES},
            "environment": bound, "games": games}
    if extend:
        extend_plan(plan, read_plan(extend))
    return {**plan, "plan_id": records.digest(plan)}


def read_plan(path):
    data = json.loads(path.read_bytes())
    checksum = data.pop("plan_id", None)
    if (data.get("schema") != SCHEMA or data.get("schedule") != SCHEDULE or data.get("season") != S1
            or data.get("mode") not in MODES
            or not valid_event_id(data.get("event"))
            or data.get("reference") != REFERENCE or records.digest(data) != checksum):
        raise ValueError("invalid independent S1 event plan")
    _verify_rounds(data)
    _verify_recovery(data)
    return {**data, "plan_id": checksum}
