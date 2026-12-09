"""Run one attempt in a supervised process."""
import ctypes
import hashlib
import json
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


def run(job, folder):
    from engine.match import Game, GameIllegalAction

    spec = job["spec"]
    seat_limits = spec.get("seat_limits", [LIMITS, LIMITS])
    replay = Replay(records.digest(spec))
    transcript = hashlib.sha256()
    seats = []
    states = [SeatProtocol(i) for i in range(2)]
    stats = [dict(steps=0, bytes=0, max_bytes=0, decision_ns=0, max_decision_ns=0,
                  projection_ns=0, json_encode_ns=0) for _ in range(2)]
    try:
        with ExitStack() as stack:
            timings = stack.enter_context((folder / "decisions.jsonl").open("w"))
            for i, version in enumerate(spec["bots"]):
                package = Path(job["packages"][i])
                track = version.get("track")
                if track == "code":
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
                replay.capture(views)
                for i, raw in enumerate(views):
                    started = time.perf_counter_ns()
                    obs = states[i].observation(raw)
                    request = {"protocol": PROTOCOL, "type": "observe", "observation": obs}
                    projected = time.perf_counter_ns()
                    wire = json.dumps(request, separators=(",", ":"), allow_nan=False).encode() + b"\n"
                    transcript.update(wire)
                    nbytes = len(wire)
                    encoded = time.perf_counter_ns()
                    reply = seats[i].exchange(request, seat_limits[i]["step_s"], "decision_timeout", encoded=wire)
                    elapsed = time.perf_counter_ns() - encoded
                    s = stats[i]
                    s["steps"] += 1
                    s["bytes"] += nbytes
                    s["max_bytes"] = max(s["max_bytes"], nbytes)
                    s["decision_ns"] += elapsed
                    if s["decision_ns"] > seat_limits[i]["seat_s"] * 1_000_000_000:
                        raise BotFault("seat_time_limit", i)
                    s["max_decision_ns"] = max(s["max_decision_ns"], elapsed)
                    s["projection_ns"] += projected - started
                    s["json_encode_ns"] += encoded - projected
                    timings.write(json.dumps([i, obs["tick"], nbytes, projected - started,
                                              encoded - projected, elapsed]) + "\n")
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
            result = game.result()
            if not result.get("complete", True):
                raise RuntimeError("engine stopped before a terminal outcome")
            replay.capture(game.final_views(), terminal=True)
        records.write(folder / "engine-result.json", result)
        public_result = {key: result[key] for key in ("complete", "winner", "tick", "crowns", "finish")}
        replay_info = replay.export(folder, public_result, result["command_attempts"])
        return {"status":"completed", "result":public_result, "metrics":stats,
                "transcript_sha256":transcript.hexdigest(), "replay":replay_info}
    except BotFault as exc:
        return {"status":"bot_fault", "fault":{"code":exc.code, "seat":exc.seat}, "metrics":stats}
    finally:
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
