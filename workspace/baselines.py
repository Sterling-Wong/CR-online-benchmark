"""Run the official C++ benchmark policies from Python experiment tools."""

from contextlib import contextmanager
from pathlib import Path
from tempfile import TemporaryDirectory
from uuid import uuid4

from referee.anchors import S1_CPP_TIERS
from referee.compiler import BuildFault, compile_bot, compiler_identity
from referee.protocol import PROTOCOL, validate_action
from referee.runner import ROOT, Seat, official_image


@contextmanager
def compiled_baseline(level, *, local=False):
    if level not in S1_CPP_TIERS:
        raise ValueError(f"unknown official baseline: {level}")
    with TemporaryDirectory(prefix=f"crbench-{level}-") as temporary:
        folder = Path(temporary)
        executable_dir = folder / "compiled"
        executable_dir.mkdir()
        executable_dir.chmod(0o755)
        diagnostics = folder / "compile.log"
        try:
            compile_bot(ROOT / "bots" / level, executable_dir / "bot", compiler=compiler_identity(local=local),
                        local=local, name=f"crbench-build-{uuid4().hex}", diagnostics=diagnostics)
        except BuildFault as error:
            detail = diagnostics.read_text(errors="replace") if diagnostics.exists() else ""
            raise RuntimeError(f"{level} baseline failed to compile ({error.code})\n{detail}") from error
        yield executable_dir


@contextmanager
def baseline_policy(executable_dir, owner, *, local=False):
    name = f"crbench-baseline-{uuid4().hex}"
    image = None if local else official_image()
    with Seat(owner, executable_dir, "bot.cpp", image, name, track="code") as seat:
        hello = seat.exchange({"type": "start", "protocol": PROTOCOL, "seat": owner},
                              seat.limits["start_s"], "startup_timeout")
        if hello != {"type": "ready", "protocol": PROTOCOL}:
            raise RuntimeError("official baseline did not accept the start message")

        def decide(observation):
            response = seat.exchange({"type": "observe", "protocol": PROTOCOL, "observation": observation},
                                     seat.limits["step_s"], "decision_timeout")
            if (set(response) != {"type", "protocol", "action"} or response["type"] != "action"
                    or response["protocol"] != PROTOCOL):
                raise RuntimeError("official baseline sent an invalid decision message")
            return validate_action(response.get("action"), observation)

        yield decide
