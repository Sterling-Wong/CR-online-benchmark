"""Lightweight official timer and milestone recorder for timed benchmark runs."""
import argparse
from contextlib import contextmanager
from datetime import datetime, timezone
import hashlib
import json
from math import ceil, isfinite
from pathlib import Path
import re
import shlex
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from referee import packages, replay
from referee.records import RUNTIME, atomic, lock, write

SCHEMA = "cr.timer.v1"
DEFAULT_BUDGET_MINUTES = {"code": 180, "model": 480}
CODE_EARLY_FINISH_SECONDS = 120 * 60
SNAPSHOT_MAX_BYTES = packages.CODE_MAX_BYTES
SNAPSHOT_EXTENSIONS = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
    ".py", ".json", ".md", ".txt", ".toml", ".yaml", ".yml",
}
SKIP_DIRS = {".git", "__pycache__", ".venv", ".runtime"}


def _utc_iso(epoch):
    return datetime.fromtimestamp(epoch, tz=timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _format_duration(seconds):
    total = max(0, int(round(seconds)))
    hours, rem = divmod(total, 3600)
    minutes, secs = divmod(rem, 60)
    return f"{hours:02d}:{minutes:02d}:{secs:02d}"


def _git_head(root):
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "HEAD"], cwd=root, stderr=subprocess.DEVNULL
        )
        return out.decode().strip() or None
    except (OSError, subprocess.SubprocessError):
        return None


def _normalize_package(package, root):
    path = Path(package)
    resolved_root = root.resolve()
    resolved = path.resolve() if path.is_absolute() else (resolved_root / path).resolve()
    try:
        rel = resolved.relative_to(resolved_root).as_posix()
    except ValueError:
        rel = resolved.as_posix()
    return rel, resolved


def _session_id(package_rel):
    parts = Path(package_rel).parts
    if len(parts) >= 3 and parts[0] == "submissions" and parts[1] in ("s1", "s2"):
        raw = f"{parts[1]}__{parts[2]}"
    else:
        raw = package_rel
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "_", raw).strip("_")
    return cleaned or "session"


def _timer_root(runtime=None):
    return (runtime or RUNTIME) / "timer"


def _state_path(session_dir):
    return session_dir / "state.json"


def _current_path(runtime=None):
    return _timer_root(runtime) / "current.json"


def _read_json(path):
    return json.loads(path.read_bytes())


def _infer_season(package_rel):
    parts = Path(package_rel).parts
    if len(parts) >= 3 and parts[0] == "submissions" and parts[1] in ("s1", "s2"):
        return parts[1]
    return None


def _package_info(package_path):
    if not package_path.is_dir():
        return {"exists": False, "sha256": None, "files": 0, "entry": None, "entry_lines": None, "meta": {}}
    hasher = hashlib.sha256()
    file_count = 0
    meta = {}
    for item in sorted(package_path.rglob("*")):
        if not item.is_file():
            continue
        rel_parts = item.relative_to(package_path).parts
        if any(part in SKIP_DIRS for part in rel_parts):
            continue
        rel = item.relative_to(package_path).as_posix()
        data = item.read_bytes()
        hasher.update(rel.encode() + b"\0" + str(len(data)).encode() + b"\0" + data + b"\0")
        file_count += 1
        if rel == "meta.json":
            try:
                loaded = json.loads(data)
                if isinstance(loaded, dict):
                    meta = loaded
            except (UnicodeDecodeError, ValueError):
                pass
    entry_name = meta.get("entrypoint") if isinstance(meta.get("entrypoint"), str) else None
    if not entry_name:
        for candidate in ("bot.cpp", "bot.py"):
            if (package_path / candidate).is_file():
                entry_name = candidate
                break
    entry_lines = None
    if entry_name and (package_path / entry_name).is_file():
        try:
            entry_lines = len((package_path / entry_name).read_text(encoding="utf-8", errors="replace").splitlines())
        except OSError:
            entry_lines = None
    return {
        "exists": True,
        "sha256": hasher.hexdigest() if file_count else None,
        "files": file_count,
        "entry": entry_name,
        "entry_lines": entry_lines,
        "meta": meta,
    }


def _save_snapshot(session_dir, package_path, step_index, previous_sha):
    info = _package_info(package_path)
    if not info["exists"] or not info["sha256"] or info["sha256"] == previous_sha:
        return None
    target = session_dir / "snapshots" / f"step-{step_index:03d}"
    copied = 0
    for item in sorted(package_path.rglob("*")):
        if not item.is_file():
            continue
        rel_parts = item.relative_to(package_path).parts
        if any(part in SKIP_DIRS for part in rel_parts):
            continue
        if item.suffix.lower() not in SNAPSHOT_EXTENSIONS and item.name not in {"LICENSE", "NOTICE"}:
            continue
        data = item.read_bytes()
        rel = item.relative_to(package_path)
        if len(data) > SNAPSHOT_MAX_BYTES:
            print(f"[timer] 跳过快照文件 {rel}（{len(data):,} 字节，"
                  f"单文件上限 {SNAPSHOT_MAX_BYTES:,} 字节）", file=sys.stderr)
            continue
        dest = target / rel
        atomic(dest, data)
        copied += 1
    return f"snapshots/step-{step_index:03d}" if copied else None


def _active_seconds(state, current):
    active = float(state["active_seconds"])
    if state["status"] == "running" and state.get("segment_started_epoch") is not None:
        active += max(0.0, current - float(state["segment_started_epoch"]))
    return active


def compute_timing(state, now=None):
    current = time.time() if now is None else float(now)
    active = _active_seconds(state, current)
    end_epoch = state["finished_epoch"] if state.get("finished_epoch") is not None else current
    wall = max(0.0, float(end_epoch) - float(state["started_epoch"]))
    paused = max(0.0, wall - active)
    budget = float(state["budget_seconds"])
    remaining = max(0.0, budget - active)
    overtime = max(0.0, active - budget)
    # A seal just before the deadline must not round up to the budget.
    return {
        "active_seconds": active if state.get("participant") else round(active, 1),
        "wall_seconds": round(wall, 1),
        "paused_seconds": round(paused, 1),
        "budget_seconds": int(budget),
        "remaining_seconds": remaining if state.get("participant") else round(remaining, 1),
        "overtime_seconds": round(overtime, 1),
    }


DEADLINE_MESSAGE = "横评有效时间已耗尽，立即停止全部工作，不得补测或补封箱。"


def _expired(state, current):
    return state.get("participant") and _active_seconds(state, current) >= state["budget_seconds"]


def _require_time(state, current):
    if _expired(state, current):
        raise ValueError(DEADLINE_MESSAGE)


def phase_hint(state, timing):
    if state["status"] == "finished":
        return "本次计时已结束。"
    if timing["remaining_seconds"] <= 0:
        return DEADLINE_MESSAGE if state.get("participant") else "已达到自定预算。"
    return "计时已暂停。" if state["status"] == "paused" else "计时中。"


def _session_location(package=None, *, root=None, runtime=None):
    base_root = root or ROOT
    troot = _timer_root(runtime)
    if package is not None:
        rel, _ = _normalize_package(package, base_root)
        sid = _session_id(rel)
        sdir = troot / sid
        if not _state_path(sdir).is_file():
            raise FileNotFoundError(f"未找到 {rel} 的计时会话，请先运行: python workspace/timer.py start {rel}")
        return sid, sdir
    pointer = _current_path(runtime)
    if not pointer.is_file():
        raise FileNotFoundError("当前没有活跃计时会话，请先运行: python workspace/timer.py start <作品目录>")
    sid = _read_json(pointer)["session_id"]
    sdir = troot / sid
    if not _state_path(sdir).is_file():
        raise FileNotFoundError(f"计时会话文件缺失: {_state_path(sdir)}")
    return sid, sdir


def _resolve_session(package=None, *, root=None, runtime=None):
    sid, sdir = _session_location(package, root=root, runtime=runtime)
    return sid, sdir, _read_json(_state_path(sdir))


@contextmanager
def _edit_session(package, *, root, runtime):
    _, sdir = _session_location(package, root=root, runtime=runtime)
    with lock(sdir):
        yield sdir, _read_json(_state_path(sdir))


def check_practice_time(package, *, root=None, runtime=None):
    try:
        _, _, state = _resolve_session(package, root=root, runtime=runtime)
    except (OSError, ValueError):
        return
    if not isinstance(state, dict) or not state.get("participant"):
        return
    _require_time(state, time.time())
    if state.get("status") == "paused":
        print("[timer] 横评计时已暂停，暂停期间的测强不会计时或自动记入时间线。"
              f"请先运行 python workspace/timer.py resume {shlex.quote(str(package))}。",
              file=sys.stderr, flush=True)


def _last_snapshot_sha(state):
    for event in reversed(state.get("events", [])):
        if event.get("snapshot") and event.get("package_sha256"):
            return event["package_sha256"]
    return None


def _append_event(state, session_dir, kind, *, root, now, note="", metrics=None, snapshot=False):
    timing = compute_timing(state, now)
    _, pkg_path = _normalize_package(state["package"], root)
    info = _package_info(pkg_path)
    step_index = len(state["events"]) + 1
    snap_rel = _save_snapshot(session_dir, pkg_path, step_index, _last_snapshot_sha(state)) if snapshot else None
    event = {
        "index": step_index,
        "kind": kind,
        "timestamp": _utc_iso(now),
        "elapsed_seconds": timing["active_seconds"],
        "wall_seconds": timing["wall_seconds"],
        "note": note,
        "package_sha256": info["sha256"],
        "entry_lines": info["entry_lines"],
    }
    if snap_rel:
        event["snapshot"] = snap_rel
    if metrics:
        event["metrics"] = metrics
    state["events"].append(event)
    if info["meta"].get("track") in ("code", "model") and not state.get("track_locked"):
        state["track"] = info["meta"]["track"]
    return event, timing


def start_session(package, *, budget_minutes=None, track=None, force=False, participant=False, min_finish_minutes=None,
                  root=None, runtime=None, now=None):
    base_root = root or ROOT
    rel, pkg_path = _normalize_package(package, base_root)
    info = _package_info(pkg_path)
    inferred_track = track or info["meta"].get("track") or "code"
    if inferred_track not in DEFAULT_BUDGET_MINUTES:
        raise ValueError(f"unsupported track: {inferred_track}")
    minutes = DEFAULT_BUDGET_MINUTES[inferred_track] if budget_minutes is None else budget_minutes
    if not isfinite(minutes * 60) or round(minutes * 60) <= 0:
        raise ValueError("--budget must be positive")
    if min_finish_minutes is not None and (
        not participant or not 0 <= min_finish_minutes < minutes
        or round(min_finish_minutes * 60) >= round(minutes * 60)
    ):
        raise ValueError("--min-finish 仅用于 --participant，须非负且按秒取整后严格小于 --budget")
    sid = _session_id(rel)
    sdir = _timer_root(runtime) / sid
    spath = _state_path(sdir)
    with lock(sdir):
        current = time.time() if now is None else float(now)
        if spath.is_file() and not force:
            existing = _read_json(spath)
            if existing.get("status") != "finished":
                raise ValueError(f"{rel} 已有进行中的计时会话（状态：{existing['status']}）；如需重新计时请加 --force")
            raise ValueError(f"{rel} 已有已结束的计时记录；如需覆盖重开请加 --force")
        state = {
            "schema": SCHEMA,
            "session_id": sid,
            "package": rel,
            "season": _infer_season(rel),
            "track": inferred_track,
            "track_locked": track is not None,
            "budget_minutes": minutes,
            "budget_seconds": int(round(minutes * 60)),
            "git_head": _git_head(base_root),
            "started_at": _utc_iso(current),
            "started_epoch": current,
            "finished_at": None,
            "finished_epoch": None,
            "status": "running",
            "active_seconds": 0.0,
            "segment_started_epoch": current,
            "active_pause": None,
            "pauses": [],
            "events": [],
        }
        if participant:
            state["participant"] = True
        if min_finish_minutes is not None:
            state["min_finish_seconds"] = round(min_finish_minutes * 60)
        _append_event(state, sdir, "start", root=base_root, now=current, note=f"开始标准限时评测（预算 {minutes:g} 分钟）",
                      snapshot=info["exists"])
        write(spath, state)
        write(_current_path(runtime), {"session_id": sid, "package": rel})
    return state, sdir


def status_session(package=None, *, log_check=True, root=None, runtime=None, now=None):
    base_root = root or ROOT
    if log_check:
        with _edit_session(package, root=base_root, runtime=runtime) as (sdir, state):
            current = time.time() if now is None else float(now)
            if state["status"] == "running" and not _expired(state, current):
                _append_event(state, sdir, "check", root=base_root, now=current, note="查询剩余时间")
                write(_state_path(sdir), state)
    else:
        _, sdir, state = _resolve_session(package, root=base_root, runtime=runtime)
        current = time.time() if now is None else float(now)
    timing = compute_timing(state, current)
    return state, sdir, timing, phase_hint(state, timing)


def pause_session(package=None, *, reason="", root=None, runtime=None, now=None):
    base_root = root or ROOT
    with _edit_session(package, root=base_root, runtime=runtime) as (sdir, state):
        current = time.time() if now is None else float(now)
        _require_time(state, current)
        if state["status"] != "running":
            raise ValueError(f"当前会话状态为 {state['status']}，无法暂停")
        state["active_seconds"] = _active_seconds(state, current)
        state["segment_started_epoch"] = None
        state["status"] = "paused"
        state["active_pause"] = {"started_at": _utc_iso(current), "started_epoch": current, "reason": reason.strip()}
        _append_event(state, sdir, "pause", root=base_root, now=current, note=reason.strip() or "暂停计时")
        write(_state_path(sdir), state)
    return state, sdir, compute_timing(state, current)


def resume_session(package=None, *, root=None, runtime=None, now=None):
    base_root = root or ROOT
    with _edit_session(package, root=base_root, runtime=runtime) as (sdir, state):
        current = time.time() if now is None else float(now)
        _require_time(state, current)
        if state["status"] != "paused":
            raise ValueError(f"当前会话状态为 {state['status']}，无需恢复")
        pause_info = state.get("active_pause") or {}
        duration = max(0.0, current - float(pause_info.get("started_epoch", current)))
        state["pauses"].append({
            "started_at": pause_info.get("started_at"),
            "ended_at": _utc_iso(current),
            "duration_seconds": round(duration, 1),
            "reason": pause_info.get("reason", ""),
        })
        state["active_pause"] = None
        state["status"] = "running"
        state["segment_started_epoch"] = current
        _append_event(state, sdir, "resume", root=base_root, now=current,
                      note=f"恢复计时（暂停 {_format_duration(duration)}）")
        write(_state_path(sdir), state)
    return state, sdir, compute_timing(state, current)


def mark_session(note, *, package=None, snapshot=True, root=None, runtime=None, now=None):
    base_root = root or ROOT
    with _edit_session(package, root=base_root, runtime=runtime) as (sdir, state):
        current = time.time() if now is None else float(now)
        _require_time(state, current)
        if state["status"] == "finished":
            raise ValueError("当前计时会话已结束，无法继续打点")
        event, timing = _append_event(state, sdir, "mark", root=base_root, now=current, note=note.strip(), snapshot=snapshot)
        write(_state_path(sdir), state)
    return state, sdir, event, timing


def _latest_challenge(state):
    for event in reversed(state.get("events", [])):
        if event["kind"].startswith("challenge"):
            return event
    return None


def _render_conditions_draft(state, timing, pkg_info):
    meta = pkg_info.get("meta") or {}
    latest = _latest_challenge(state)
    latest_bt = "待填写"
    if latest and latest.get("metrics", {}).get("bt_estimate") is not None:
        metrics = latest["metrics"]
        basis = "strong" if metrics.get("rating_basis") == "s1-strong-v2" else "weak"
        latest_bt = f"{metrics['bt_estimate']:+.1f}（本地 {metrics.get('mode', '')} 估分，{basis} = 0）"
    model_tool = " / ".join(filter(None, [meta.get("method"), meta.get("model"), meta.get("tool")])) or "待填写"
    pause_text = (
        "无" if not state["pauses"] else
        f"共 {len(state['pauses'])} 次，累计 {_format_duration(timing['paused_seconds'])}（"
        + "；".join(f"{p.get('reason') or '未注明'} {_format_duration(p['duration_seconds'])}" for p in state["pauses"])
        + "）"
    )
    lines = [
        "# 横评条件记录草稿（自动生成）",
        "",
        "可直接补全后合并到 `docs/participant/CONDITIONS.md` 记录表中。",
        "",
        "| 条目 | 记录 |",
        "| --- | --- |",
        f"| 作品、赛季及赛道 | `{state['package']}` / `{state.get('season') or '未指定'}` / `{state['track']}` |",
        f"| Git commit、提交包 SHA-256 | `{state.get('git_head') or '未知'}` / `{pkg_info.get('sha256') or '未知'}` |",
    ]
    if referee_sha := pkg_info.get("referee_package_sha256"):
        lines.append(f"| 裁判口径的投稿包 SHA-256 | {referee_sha} |")
    lines += [
        f"| 人工、AI 或人机协作，模型版本与工具 | {model_tool} |",
        f"| 预算时限与实际耗时 | 预算 `{state['budget_minutes']:g} min`，有效 `{_format_duration(timing['active_seconds'])}`，墙钟 `{_format_duration(timing['wall_seconds'])}`，超时 `{_format_duration(timing['overtime_seconds'])}` |",
        f"| 暂停与异常说明 | {pause_text} |",
        f"| 人工介入内容、次数和原因 | 待如实补填 |",
        f"| 最新本地测强估分 | {latest_bt} |",
        f"| 源码及权重许可 | `{meta.get('license') or '待填写'}` |",
        "",
        "## 开发时间线摘要",
        "",
        "| 有效耗时 | 事件 | 说明 | 代码行数 | 指标 / 快照 |",
        "| --- | --- | --- | ---: | --- |",
    ]
    for event in state["events"]:
        if event["kind"] == "check":
            continue
        extras = []
        metrics = event.get("metrics") or {}
        if metrics.get("bt_estimate") is not None:
            basis = "strong" if metrics.get("rating_basis") == "s1-strong-v2" else "weak"
            extras.append(f"BT {metrics['bt_estimate']:+.1f}（{basis} = 0）")
        if "passed" in metrics:
            extras.append("通过" if metrics["passed"] else "存在故障")
        if event.get("snapshot"):
            extras.append(f"`{event['snapshot']}`")
        lines.append(
            f"| {_format_duration(event['elapsed_seconds'])} | `{event['kind']}` | "
            f"{event.get('note', '').replace('|', '/')} | "
            f"{event.get('entry_lines') if event.get('entry_lines') is not None else '-'} | "
            f"{' · '.join(extras) or '-'} |"
        )
    return "\n".join(lines) + "\n"


def _check_participant_materials(session_dir, package_path):
    material_names = ("DEVLOG.md", "POSTMORTEM.md")
    issues = []

    def nonempty(path):
        return path.is_file() and path.stat().st_size > 0

    for name in material_names:
        if not nonempty(session_dir / name):
            issues.append(f"记录目录里缺少非空 {name}")
    replays = sorted((session_dir / "highlights").glob("*.json.gz"))
    if not 2 <= len(replays) <= 3:
        issues.append(f"highlights/ 需要 2–3 个 .json.gz 回放，当前 {len(replays)} 个")
    seen = set()
    for path in replays:
        try:
            if not path.is_file():
                raise ValueError("需要回放文件")
            match_id = replay.read_public_replay(path)["match_id"]
        except (OSError, ValueError) as exc:
            issues.append(f"highlights/{path.name} 无效（{exc}），请重新复制原始回放")
            continue
        if match_id in seen:
            issues.append(f"highlights/{path.name} 与另一份回放属于同一局，请换一局")
        seen.add(match_id)
    reserved = (*material_names, "highlights")
    misplaced = sorted(path.relative_to(package_path).as_posix()
                       for path in package_path.rglob("*") if path.name in reserved)
    if misplaced:
        issues.append("作品包内有横评素材，请移至记录目录：" + "、".join(misplaced))
    if issues:
        raise ValueError("横评素材检查未通过：" + "；".join(issues))


def _check_participant_acceptance(state, pkg_path, current):
    try:
        season, _ = packages.check_submission_path(state["package"])
        meta = packages.inspect(packages.directory(pkg_path), require_profile=True, season=season)
    except (OSError, ValueError) as exc:
        raise ValueError(f"作品包预检失败，请修正后重跑最终 smoke 和 challenge：{exc}") from exc
    minimum = state.get("min_finish_seconds")
    if minimum is None and meta["track"] == "code" and state["budget_seconds"] > CODE_EARLY_FINISH_SECONDS:
        minimum = CODE_EARLY_FINISH_SECONDS
    if minimum is not None and (remaining := minimum - _active_seconds(state, current)) > 0:
        raise ValueError(f"有效用时未满 {minimum / 60:g} 分钟，还需 {ceil(remaining)} 秒；"
                         "请用 timer.py status 查表，暂停时先运行 timer.py resume")

    sha = meta["sha256"]
    smoke = next((event for event in reversed(state["events"]) if event["kind"] == "smoke"), {})
    if (smoke.get("referee_package_sha256") != sha or smoke.get("metrics", {}).get("passed") is not True):
        raise ValueError("当前封箱版本缺少通过的最终 smoke。请冻结作品包并运行 "
                         "python workspace/check.py <作品目录> --smoke，再运行 challenge.py")
    challenge = _latest_challenge(state) or {}
    metrics = challenge.get("metrics", {})
    if (challenge.get("referee_package_sha256") != sha or metrics.get("faults") != 0
            or not metrics.get("matches") or challenge["index"] <= smoke["index"]
            or challenge.get("started_epoch", 0) < smoke.get("completed_epoch", current)):
        raise ValueError("当前封箱版本缺少在通过 smoke 之后完成的无本方故障 challenge。"
                         "请保持作品包不变并运行 python workspace/challenge.py <作品目录>")
    return sha


def finish_session(package=None, *, note="", root=None, runtime=None, now=None):
    base_root = root or ROOT
    with _edit_session(package, root=base_root, runtime=runtime) as (sdir, state):
        current = time.time() if now is None else float(now)
        return _finish(sdir, state, note, base_root, current)


def _finish(sdir, state, note, base_root, current):
    if state["status"] == "finished":
        raise ValueError("当前计时会话已经结束")
    _, pkg_path = _normalize_package(state["package"], base_root)
    referee_sha = None
    if state.get("participant"):
        _require_time(state, current)
        if state["status"] == "paused":
            raise ValueError("横评计时已暂停，无法封箱")
        _check_participant_materials(sdir, pkg_path)
        referee_sha = _check_participant_acceptance(state, pkg_path, current)
    if state["status"] == "paused" and state.get("active_pause"):
        pause_info = state["active_pause"]
        duration = max(0.0, current - float(pause_info.get("started_epoch", current)))
        state["pauses"].append({
            "started_at": pause_info.get("started_at"),
            "ended_at": _utc_iso(current),
            "duration_seconds": round(duration, 1),
            "reason": pause_info.get("reason", ""),
        })
        state["active_pause"] = None
    state["active_seconds"] = _active_seconds(state, current)
    state["segment_started_epoch"] = None
    state["status"] = "finished"
    state["finished_at"] = _utc_iso(current)
    state["finished_epoch"] = current
    _append_event(state, sdir, "finish", root=base_root, now=current, note=note.strip() or "结束本次计时评测", snapshot=True)
    final_timing = compute_timing(state, current)
    pkg_info = _package_info(pkg_path)
    if referee_sha is not None:
        pkg_info["referee_package_sha256"] = referee_sha
    timeline = {
        "schema": SCHEMA,
        "session_id": state["session_id"],
        "package": state["package"],
        "season": state["season"],
        "track": state["track"],
        "git_head": state["git_head"],
        "started_at": state["started_at"],
        "finished_at": state["finished_at"],
        "final_package_sha256": pkg_info["sha256"],
        **final_timing,
        "pauses": state["pauses"],
        "events": state["events"],
    }
    if referee_sha is not None:
        timeline["referee_package_sha256"] = referee_sha
    timeline_path = sdir / "timeline.json"
    conditions_path = sdir / "conditions-draft.md"
    write(timeline_path, timeline)
    atomic(conditions_path, _render_conditions_draft(state, final_timing, pkg_info).encode("utf-8"))
    write(_state_path(sdir), state)
    return state, sdir, final_timing, timeline_path, conditions_path


def record_hook(package, kind, *, note="", metrics=None, snapshot=True, root=None, runtime=None, now=None,
                referee_package_sha256=None, started_epoch=None):
    """Append an automatic checkpoint if a running timer session exists for package."""
    base_root = root or ROOT
    current = time.time() if now is None else float(now)
    try:
        rel, _ = _normalize_package(package, base_root)
        sid = _session_id(rel)
        sdir = _timer_root(runtime) / sid
        spath = _state_path(sdir)
        if not spath.is_file():
            return None
        with lock(sdir):
            state = _read_json(spath)
            if state.get("status") != "running":
                return None
            if _expired(state, current):
                return f"[timer] {DEADLINE_MESSAGE}"
            if (state.get("participant") and started_epoch is not None
                    and started_epoch < state["segment_started_epoch"]):
                return None
            event, timing = _append_event(
                state, sdir, kind, root=base_root, now=current, note=note, metrics=metrics, snapshot=snapshot
            )
            if referee_package_sha256 is not None and started_epoch is not None:
                event.update(referee_package_sha256=referee_package_sha256,
                             started_epoch=started_epoch, completed_epoch=current)
            write(spath, state)
    except (OSError, ValueError, KeyError):
        return None
    suffix = f"，快照 {event['snapshot']}" if event.get("snapshot") else ""
    if timing["overtime_seconds"] > 0:
        remain = f"已超时 {_format_duration(timing['overtime_seconds'])}"
    else:
        remain = f"剩余 {_format_duration(ceil(timing['remaining_seconds']))}"
    return f"[timer] 已用 {_format_duration(timing['active_seconds'])} / {remain}（已自动记录 {kind}{suffix}）"


def _print_status(state, timing, hint):
    mode = "正式横评" if state.get("participant") else "社区计时"
    print(f"会话：{state['package']}（{mode}，赛道：{state['track']}，状态：{state['status']}）")
    print(
        f"有效用时：{_format_duration(timing['active_seconds'])} / "
        f"预算 {_format_duration(timing['budget_seconds'])} | "
        f"剩余：{_format_duration(ceil(timing['remaining_seconds']))}"
        + (f"（超时 {_format_duration(timing['overtime_seconds'])}）" if timing["overtime_seconds"] > 0 else "")
    )
    print(f"墙钟总计：{_format_duration(timing['wall_seconds'])} | 累计暂停：{_format_duration(timing['paused_seconds'])}")
    print(f"提示：{hint}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_start = sub.add_parser("start", help="开始标准限时评测计时")
    p_start.add_argument("package", type=Path, help="投稿目录，如 submissions/s1/alice__first")
    p_start.add_argument("--budget", type=float, help="评测时长预算（分钟；默认 code=180，model=480）")
    p_start.add_argument("--track", choices=("code", "model"), help="显式指定赛道（默认读取 meta.json 或按 code）")
    p_start.add_argument("--participant", action="store_true", help="启用专用横评告警与封箱校验")
    p_start.add_argument("--min-finish", type=float, metavar="分钟", help="仅横评：主办方指定的提前交卷最低有效用时")
    p_start.add_argument("--force", action="store_true", help="覆盖已有同名计时会话")

    for name in ("status", "check"):
        p_status = sub.add_parser(name, help="查看已用有效时间、剩余时间与计时状态")
        p_status.add_argument("package", nargs="?", type=Path, help="可选，默认读取当前活跃会话")
        p_status.add_argument("--json", action="store_true", help="以 JSON 格式输出")
        p_status.add_argument("--no-log", action="store_true", help="只查询不写入 check 事件")

    p_pause = sub.add_parser("pause", help="遇到限流或临时离开时暂停计时")
    p_pause.add_argument("package", nargs="?", type=Path)
    p_pause.add_argument("--reason", default="", help="暂停原因，例如 api_rate_limit")

    p_resume = sub.add_parser("resume", help="恢复已暂停的计时会话")
    p_resume.add_argument("package", nargs="?", type=Path)

    p_mark = sub.add_parser("mark", help="手动记录一个开发里程碑并保存代码快照")
    p_mark.add_argument("note", help="里程碑说明，例如：第一版通过 smoke 体检")
    p_mark.add_argument("--package", type=Path, help="可选，默认读取当前活跃会话")
    p_mark.add_argument("--no-snapshot", action="store_true", help="仅打点不备份代码快照")

    p_finish = sub.add_parser("finish", help="结束计时并导出 timeline.json 与 conditions-draft.md")
    p_finish.add_argument("package", nargs="?", type=Path)
    p_finish.add_argument("--note", default="", help="收尾备注")
    p_finish.add_argument("--json", action="store_true", help="以 JSON 格式输出")

    args = parser.parse_args(argv)
    try:
        if args.command == "start":
            if args.participant:
                from workspace.doctor import participant_ready

                if not participant_ready():
                    raise ValueError("横评临时目录未隔离，无法开表。请通过 workspace/participant.sh 启动客户端并重新自检。")
            state, sdir = start_session(args.package, budget_minutes=args.budget, track=args.track,
                                        force=args.force, participant=args.participant,
                                        min_finish_minutes=args.min_finish)
            timing = compute_timing(state)
            _print_status(state, timing, phase_hint(state, timing))
            print(f"记录目录：{sdir}")
            return 0
        if args.command in ("status", "check"):
            state, _, timing, hint = status_session(args.package, log_check=not args.no_log)
            if args.json:
                print(json.dumps({
                    "session_id": state["session_id"],
                    "package": state["package"],
                    "track": state["track"],
                    "status": state["status"],
                    **timing,
                    "hint": hint,
                }, ensure_ascii=False))
            else:
                _print_status(state, timing, hint)
            return 0
        if args.command == "pause":
            state, _, timing = pause_session(args.package, reason=args.reason)
            _print_status(state, timing, phase_hint(state, timing))
            return 0
        if args.command == "resume":
            state, _, timing = resume_session(args.package)
            _print_status(state, timing, phase_hint(state, timing))
            return 0
        if args.command == "mark":
            state, _, event, timing = mark_session(args.note, package=args.package, snapshot=not args.no_snapshot)
            snap = f"（快照：{event['snapshot']}）" if event.get("snapshot") else ""
            print(f"已记录里程碑 #{event['index']} [{_format_duration(timing['active_seconds'])}]：{event['note']}{snap}")
            return 0
        if args.command == "finish":
            state, _, timing, timeline_path, conditions_path = finish_session(args.package, note=args.note)
            if args.json:
                print(json.dumps({
                    "session_id": state["session_id"],
                    "package": state["package"],
                    "status": state["status"],
                    **timing,
                    "timeline": str(timeline_path),
                    "conditions_draft": str(conditions_path),
                }, ensure_ascii=False))
            else:
                _print_status(state, timing, phase_hint(state, timing))
                print(f"时间线文件：{timeline_path}")
                print(f"条件表草稿：{conditions_path}")
            return 0
    except (FileNotFoundError, ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
