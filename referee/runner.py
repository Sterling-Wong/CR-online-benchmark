"""One persistent bot process per seat. Production uses an immutable Docker image ID."""
import json
import os
import re
import selectors
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IMAGE_TAG = "cr-benchmark-bot:s1"
LIMITS = {"memory_mb": 768, "cpus": 1, "pids": 48, "start_s": 30,
          "step_s": 2, "seat_s": 75, "timeout_limit": 15, "match_s": 600,
          "reply_bytes": 8192, "stderr_bytes": 65536}
CODE_LIMITS = {**LIMITS, "memory_mb": 192, "pids": 16, "start_s": 15, "step_s": 0.2, "seat_s": 40}


def limits_for(track):
    return CODE_LIMITS.copy() if track == "code" else LIMITS.copy()


class BotFault(Exception):
    def __init__(self, code, seat):
        super().__init__(code)
        self.code, self.seat = code, seat
        self.request_queued = True


def docker(*args, **kwargs):
    return subprocess.run(["docker", *args], timeout=30, check=True,
                          capture_output=True, **kwargs).stdout


def image_id(tag):
    return docker("image", "inspect", "--format", "{{.Id}}", tag).decode().strip()


def official_image():
    """Resolve the same frozen S1 image in Docker's OCI and classic image stores."""
    season = ROOT / "seasons/s1-preview"
    manifest = (season / "bot-image.txt").read_text().strip()
    config = (season / "bot-image-config.txt").read_text().strip()
    for expected in (manifest, config):
        if not re.fullmatch(r"sha256:[0-9a-f]{64}", expected):
            raise ValueError("expected a frozen Docker image digest")
    try:
        installed = image_id(manifest)
    except subprocess.CalledProcessError:
        installed = image_id(config)
    if installed not in (manifest, config):
        raise ValueError("installed Docker image differs from the S1 lock")
    return installed


def remove_container(name):
    # Removal is idempotent after an interrupted attempt.
    for delay in (0, 0.1, 0.4):
        if delay:
            time.sleep(delay)
        result = subprocess.run(["docker", "rm", "-f", name], timeout=30, capture_output=True)
        if result.returncode == 0 or b"No such container" in result.stderr:
            return
        if b"is already in progress" not in result.stderr:
            break
    detail = result.stderr.decode(errors="replace").strip()
    raise RuntimeError(f"unable to remove seat container: {detail}")


class Seat:
    def __init__(self, seat, package, entrypoint, image, name, *, track=None, limits=None):
        self.seat, self.package, self.entrypoint = seat, package, entrypoint
        self.image, self.name = image, name
        self.track = track
        self.limits = limits if limits is not None else limits_for(track)
        self.diagnostics = bytearray()
        self.proc = self.selector = None
        self.created = False
        self.pending = None
        self.reply = bytearray()

    def __enter__(self):
        env = None
        if self.image:
            bot_command = ["./bot"] if self.track == "code" else ["python3", "-Bu", self.entrypoint]
            docker("create", "--interactive", "--name", self.name, "--network", "none",
                   "--read-only", "--cap-drop", "ALL", "--security-opt", "no-new-privileges",
                   "--user", "65534:65534", "--pids-limit", str(self.limits["pids"]),
                   "--memory", f'{self.limits["memory_mb"]}m', "--memory-swap", f'{self.limits["memory_mb"]}m',
                   "--cpus", str(self.limits["cpus"]), "--log-driver", "none", "--ulimit", "nofile=64:64",
                   "--tmpfs", "/tmp:rw,noexec,nosuid,nodev,size=16m", "--ipc", "none",
                   "--mount", f"type=bind,src={self.package},dst=/bot,readonly",
                   "--workdir", "/bot", self.image, *bot_command)
            self.created = True
            cmd = ["docker", "start", "--attach", "--interactive", self.name]
        else:
            env = {"PATH": os.defpath, "PYTHONPATH": str(ROOT / "workspace/sdk"),
                   "OMP_NUM_THREADS": "1", "OPENBLAS_NUM_THREADS": "1", "LANG": "C.UTF-8"}
            cmd = ["./bot"] if self.track == "code" else [sys.executable, "-Bu", self.entrypoint]
        try:
            self.proc = subprocess.Popen(cmd, cwd=self.package, env=env, stdin=subprocess.PIPE,
                                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
            self.selector = selectors.DefaultSelector()
            for stream in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
                os.set_blocking(stream.fileno(), False)
            self.selector.register(self.proc.stdout, selectors.EVENT_READ, "reply")
            self.selector.register(self.proc.stderr, selectors.EVENT_READ, "log")
        except BaseException:
            self.__exit__(None, None, None)
            raise
        return self

    def exited(self):
        if self.image:
            state = json.loads(docker("inspect", "--format", "{{json .State}}", self.name))
            if state.get("OOMKilled"):
                return BotFault("out_of_memory", self.seat)
            if state.get("Error") or not state.get("StartedAt", "").strip("0-:TZ."):
                raise RuntimeError("container startup failed")
        return BotFault("process_exit", self.seat)

    def exchange(self, request, timeout, timeout_code, *, encoded=None):
        deadline = time.monotonic() + timeout
        # At most one request can be outstanding. Finish sending/draining a timed
        # out request before the next observation to keep JSONL framing aligned.
        if self.pending is not None:
            try:
                self._finish_exchange(deadline, timeout_code)
            except BotFault as exc:
                exc.request_queued = False
                raise
        if encoded is None:
            encoded = json.dumps(request, separators=(",", ":"), allow_nan=False).encode() + b"\n"
        self.pending = memoryview(encoded)
        self.selector.register(self.proc.stdin, selectors.EVENT_WRITE, "send")
        return self._finish_exchange(deadline, timeout_code)

    def _finish_exchange(self, deadline, timeout_code):
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                raise BotFault(timeout_code, self.seat)
            for key, _ in self.selector.select(left):
                if time.monotonic() >= deadline:
                    raise BotFault(timeout_code, self.seat)
                if key.data == "send":
                    try:
                        n = os.write(key.fd, self.pending[:4096])
                    except BrokenPipeError:
                        raise self.exited()
                    except BlockingIOError:
                        continue
                    self.pending = self.pending[n:]
                    if not self.pending:
                        self.selector.unregister(key.fd)
                    continue
                try:
                    chunk = os.read(key.fd, 8192)
                except BlockingIOError:
                    continue
                if key.data == "log":
                    if not chunk:
                        self.selector.unregister(key.fd)
                    self.diagnostics.extend(chunk)
                    if len(self.diagnostics) > self.limits["stderr_bytes"]:
                        raise BotFault("stderr_limit", self.seat)
                    continue
                if not chunk:
                    raise self.exited()
                self.reply.extend(chunk)
                if len(self.reply) > self.limits["reply_bytes"]:
                    raise BotFault("output_limit", self.seat)
                if b"\n" in self.reply:
                    if self.pending or self.reply.find(b"\n") != len(self.reply) - 1:
                        raise BotFault("unsolicited_output", self.seat)
                    try:
                        value = json.loads(self.reply.decode("utf-8"))
                    except (ValueError, RecursionError):
                        raise BotFault("invalid_json", self.seat) from None
                    if not isinstance(value, dict):
                        raise BotFault("invalid_message", self.seat)
                    self.pending = None
                    self.reply.clear()
                    return value

    def __exit__(self, *_):
        try:
            if self.created:
                remove_container(self.name)
        finally:
            if self.proc:
                self.proc.kill()
                self.proc.wait()
                for stream in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
                    stream.close()
            if self.selector:
                self.selector.close()
