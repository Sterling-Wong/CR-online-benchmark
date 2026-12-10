"""Run one attempt in a supervised process."""
import ctypes
import hashlib
import json
import math
import os
import signal
import sys
import time
from contextlib import ExitStack
from pathlib import Path

from . import records
from .compiler import BuildFault, compile_bot
from .protocol import PROTOCOL, ProtocolError, SeatProtocol, validate_action
from .replay import Replay
from .runner import BotFault, LIMITS, Seat


def decision_percentiles(samples):
    """Nearest-rank P50/P95 and maximum in nanoseconds."""
    samples = sorted(samples)
    return {key: samples[math.ceil(len(samples) * p) - 1] if samples else 0
            for key, p in (("p50", 0.50), ("p95", 0.95), ("max", 1.0))}


def run(job, folder):
    from engine.match import Game, GameIllegalAction

    spec = job["spec"]
    seat_limits = spec.get("seat_limits", [LIMITS, LIMITS])
    replay = Replay(records.digest(spec), spec["bots"]) if spec.get("replay_public", True) else None
    transcript = hashlib.sha256()
    seats = []
    states = [SeatProtocol(i) for i in range(2)]
    stats = [dict(steps=0, bytes=0, max_bytes=0, decision_ns=0, max_decision_ns=0,
                  projection_ns=0, json_encode_ns=0, timeouts=0) for _ in range(2)]
    samples = [[], []]
    competition = spec.get("competition", {})
    practice_seat = competition["challenger_seat"] if competition.get("practice_diagnostics") else None
    if practice_seat is not None:
        practice = dict(decisions=0, at_elixir_cap=0, unused_ability_steps=0)
        stats[practice_seat]["practice"] = practice
    fault_tick = 0
    try:
        with ExitStack() as stack:
            timings = stack.enter_context((folder / "decisions.jsonl").open("w"))
            for i, version in enumerate(spec["bots"]):
                package = Path(job["packages"][i])
                track = version.get("track")
                if str(i) in job.get("compile_faults", {}):
                    raise BotFault(job["compile_faults"][str(i)], i)
                if track == "code" and str(i) not in job.get("prepared", {}):
                    output_dir = folder / f"compiled-{i}"
                    output_dir.mkdir()
                    output_dir.chmod(0o755)  # Container UID must traverse even under a private host umask.
                    try:
                        compile_bot(package, output_dir / "bot", compiler=spec["compiler"],
                                    local=job["image"] is None, name=job["build_containers"][str(i)],
                                    diagnostics=folder / f"compile-{i}.log")
                    except BuildFault as exc:
                        raise BotFault(exc.code, i) from exc
                    package = output_dir
                bot = Seat(i, package, version["entrypoint"], job["image"],
                           job["containers"][i], track=track, limits=seat_limits[i])
                seats.append(stack.enter_context(bot))
                hello = bot.exchange({"type":"start", "seat":i, "protocol":PROTOCOL},
                                     seat_limits[i]["start_s"], "startup_timeout")
                if hello != {"type":"ready", "protocol":PROTOCOL}:
                    raise BotFault("invalid_handshake", i)
            game = stack.enter_context(Game(*spec["decks"], seed=spec["seed"], settings=spec["settings"]))
            while game.result() is None:
                actions = []
                views = game.views()
                if replay is not None:
                    replay.capture(views)
                fault_tick = views[0]["tick"]
                for i, raw in enumerate(views):
                    started = time.perf_counter_ns()
                    obs = states[i].observation(raw)
                    request = {"protocol": PROTOCOL, "type": "observe", "observation": obs}
                    projected = time.perf_counter_ns()
                    wire = json.dumps(request, separators=(",", ":"), allow_nan=False).encode() + b"\n"
                    transcript.update(wire)
                    nbytes = len(wire)
                    encoded = time.perf_counter_ns()
                    fault = None
                    try:
                        reply = seats[i].exchange(request, seat_limits[i]["step_s"],
                                                  "decision_timeout", encoded=wire)
                    except BotFault as exc:
                        fault = exc
                    timed_out = fault is not None and fault.code == "decision_timeout"
                    elapsed = time.perf_counter_ns() - encoded
                    s = stats[i]
                    s["steps"] += 1
                    samples[i].append(elapsed)
                    s["timeouts"] += timed_out
                    s["bytes"] += nbytes
                    s["max_bytes"] = max(s["max_bytes"], nbytes)
                    s["decision_ns"] += elapsed
                    s["max_decision_ns"] = max(s["max_decision_ns"], elapsed)
                    s["projection_ns"] += projected - started
                    s["json_encode_ns"] += encoded - projected
                    timings.write(json.dumps([i, obs["tick"], nbytes, projected - started,
                                              encoded - projected, elapsed, timed_out]) + "\n")
                    if fault is not None and not timed_out:
                        raise fault
                    if s["timeouts"] >= seat_limits[i].get("timeout_limit", 15):
                        raise BotFault("timeout_limit", i)
                    if s["decision_ns"] > seat_limits[i]["seat_s"] * 1_000_000_000:
                        raise BotFault("seat_time_limit", i)
                    if timed_out:
                        if not fault.request_queued:
                            states[i].defer_events(obs)
                        actions.append({"kind": "wait"})
                        continue
                    if (set(reply) != {"type", "protocol", "action"} or
                            reply.get("type") != "action" or reply.get("protocol") != PROTOCOL):
                        raise BotFault("invalid_message", i)
                    try:
                        actions.append(validate_action(reply.get("action"), obs))
                    except ProtocolError as exc:
                        raise BotFault(exc.code, i) from exc
                try:
                    receipts = game.step(*actions)
                    transcript.update(records.canonical([actions, receipts]) + b"\n")
                except GameIllegalAction as exc:
                    raise BotFault("illegal_action", exc.owner) from exc
                if practice_seat is not None:
                    view = views[practice_seat]
                    own = view["players"][practice_seat]
                    practice["decisions"] += 1
                    practice["at_elixir_cap"] += own["elixir_exact"] >= 10
                    practice["unused_ability_steps"] += (bool(view["action_mask"]["ability_sources"])
                                                         and actions[practice_seat]["kind"] != "activate_ability")
            result = game.result()
            if not result.get("complete", True):
                raise RuntimeError("engine stopped before a terminal outcome")
            if replay is not None:
                replay.capture(game.final_views(), terminal=True)
        records.write(folder / "engine-result.json", result)
        public_result = {key: result[key] for key in ("complete", "winner", "tick", "crowns", "finish")}
        outcome = {"status":"completed", "result":public_result, "metrics":stats,
                   "transcript_sha256":transcript.hexdigest()}
        if replay is not None:
            outcome["replay"] = replay.export(folder, public_result, result["command_attempts"])
        return outcome
    except BotFault as exc:
        return {"status":"bot_fault", "fault":{"code":exc.code, "seat":exc.seat, "tick":fault_tick}, "metrics":stats}
    finally:
        for s, elapsed in zip(stats, samples, strict=True):
            s["decision_percentiles_ns"] = decision_percentiles(elapsed)
        for bot in seats:
            if bot.diagnostics:
                (folder / f"seat-{bot.seat}.log").write_bytes(bot.diagnostics[:LIMITS["stderr_bytes"]])


def main():
    folder = Path(sys.argv[1])
    parent = int(sys.argv[2])
    # If the supervisor dies, stop the JVM worker; the next owner removes stale containers.
    if ctypes.CDLL(None, use_errno=True).prctl(1, signal.SIGTERM, 0, 0, 0) != 0:
        raise OSError(ctypes.get_errno(), "cannot subscribe to parent death")
    if os.getppid() != parent:
        raise RuntimeError("supervisor exited before startup")
    signal.alarm(LIMITS["match_s"] + 30)
    job = json.loads((folder / "job.json").read_bytes())
    records.write(folder / "outcome.json", run(job, folder))


if __name__ == "__main__":
    main()
