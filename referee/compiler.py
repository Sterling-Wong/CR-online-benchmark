"""Compile the code track and transfer only the executable out of its container."""

import hashlib
import json
import os
import re
import selectors
import shutil
import signal
import subprocess
import tempfile
import time
from pathlib import Path

from .runner import ROOT, docker, image_id, remove_container

SDK = ROOT / "workspace/cpp"
SDK_FILES = ("cr_arena.hpp", "cards.hpp", "cr_main.cpp")
COMPILER_TAG = "cr-benchmark-compiler:s1"
COMPILE_TIMEOUT = 30
MAX_EXECUTABLE = 4 * 1024**2
MAX_DIAGNOSTICS = 256 * 1024

# Positional arguments are set by the referee. Compiler output never becomes a command.
BUILD = r"""
umask 077
"$4" -std=c++20 -O2 -static -fmax-errors=5 -fdiagnostics-color=never -H \
    -I "$1" "$2/bot.cpp" "$1/cr_main.cpp" -o "$3"
exec cat "$3"
"""
INCLUDE_TRACE = re.compile(r"^\.+ (.+)$")
MISSING_INCLUDE = re.compile(rb"fatal error: [^\r\n]+: No such file or directory")


class BuildFault(Exception):
    def __init__(self, code):
        super().__init__(code)
        self.code = code


def _host_compiler():
    cmd = shutil.which("g++")
    if cmd is None:
        raise RuntimeError("local C++20 builds require g++ with static C++ libraries")
    return Path(cmd).resolve()


def compiler_identity(local=False, image=COMPILER_TAG):
    if not local:
        return image_id(image)
    cmd = _host_compiler()
    version = subprocess.check_output([cmd, "--version"], timeout=5)
    executable = hashlib.sha256(cmd.read_bytes()).digest()
    return "local-gcc:" + hashlib.sha256(executable + version).hexdigest()


def _receive(proc, binary, log):
    """Collect the two attached streams with a common deadline and independent caps."""
    deadline = time.monotonic() + COMPILE_TIMEOUT
    with selectors.DefaultSelector() as streams:
        streams.register(proc.stdout, selectors.EVENT_READ, (binary, MAX_EXECUTABLE))
        streams.register(proc.stderr, selectors.EVENT_READ, (log, MAX_DIAGNOSTICS))
        while streams.get_map():
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise BuildFault("compile_timeout")
            for key, _ in streams.select(remaining):
                chunk = os.read(key.fd, 8192)
                if not chunk:
                    streams.unregister(key.fd)
                    continue
                target, limit = key.data
                available = limit - len(target)
                target.extend(chunk[:available])
                if len(chunk) > available:
                    raise BuildFault("compile_output_limit")
    try:
        proc.wait(timeout=max(0, deadline - time.monotonic()))
    except subprocess.TimeoutExpired:
        raise BuildFault("compile_timeout") from None


def _inspect_includes(log, sdk, source, workdir):
    """Check GCC's resolved header trace and retain the actionable diagnostics."""
    allowed = (*map(str, (sdk, source)), "/usr/include", "/usr/lib/gcc",
               "/usr/local/include", "/usr/local/lib/gcc")
    lines = []
    forbidden = []
    for line in log.decode(errors="replace").splitlines():
        match = INCLUDE_TRACE.fullmatch(line)
        if match:
            path = os.path.normpath(workdir / match[1])
            if not any(path.startswith(root + "/") for root in allowed):
                forbidden.append(match[1])
        elif (line != "Multiple include guards may be useful for:" and
              not (line.startswith("/") and ":" not in line)):
            lines.append(line)
    if forbidden:
        lines.append(f"disallowed include location: {forbidden[0]}")
    diagnostics = "".join(line + "\n" for line in lines).encode()
    return bool(forbidden) or bool(MISSING_INCLUDE.search(log)), diagnostics


def compile_bot(source, output, *, compiler, local, name, diagnostics):
    """Write an executable from an already validated package and keep private diagnostics."""
    source, output = source.absolute(), output.absolute()
    stderr, binary = bytearray(), bytearray()
    sdk = SDK
    diagnostic_bytes = None
    created = False
    proc = None
    with tempfile.TemporaryDirectory(prefix="crbench-build-") as scratch:
        workdir = Path(scratch)
        try:
            if local:
                command = ["/bin/sh", "-ec", BUILD, "crbench-compile",
                           str(sdk), str(source), str(workdir / "bot"), str(_host_compiler())]
            else:
                sdk, compilation_source, workdir = Path("/sdk"), Path("/source"), Path("/tmp")
                sdk_mounts = []
                for file in SDK_FILES:
                    sdk_mounts.extend(("--mount", f"type=bind,src={SDK / file},dst={sdk / file},readonly"))
                docker("create", "--name", name, "--network", "none", "--ipc", "none",
                       "--read-only", "--cap-drop", "ALL", "--security-opt", "no-new-privileges",
                       "--user", "65534:65534", "--pids-limit", "32", "--memory", "512m",
                       "--memory-swap", "512m", "--cpus", "1", "--ulimit", "nofile=64:64",
                       "--log-driver", "none", "--tmpfs", "/tmp:rw,noexec,nosuid,nodev,size=64m,mode=1777",
                       "--mount", f"type=bind,src={source},dst=/source,readonly",
                       *sdk_mounts, "--workdir", "/tmp", "--entrypoint", "/bin/sh", compiler, "-ec", BUILD,
                       "crbench-compile", str(sdk), str(compilation_source), "/tmp/bot", "g++")
                created = True
                command = ["docker", "start", "--attach", name]
            # The Docker client's host cwd is distinct from the compiler's in-container /tmp.
            proc = subprocess.Popen(command, cwd=Path(scratch), start_new_session=True,
                                    env={"PATH": os.defpath, "LC_ALL": "C"} if local else None,
                                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            _receive(proc, binary, stderr)
            if local:
                exit_code = proc.returncode
            else:
                state = json.loads(docker("inspect", "--format", "{{json .State}}", name))
                if state["Error"] or not state["StartedAt"].strip("0-:TZ."):
                    raise RuntimeError("C++ compiler container startup failed")
                if state["OOMKilled"]:
                    raise BuildFault("compile_out_of_memory")
                exit_code = state["ExitCode"]

            illegal, diagnostic_bytes = _inspect_includes(stderr, sdk, source if local else compilation_source,
                                                          workdir)
            if illegal:
                raise BuildFault("illegal_include")
            if exit_code:
                raise BuildFault("compile_error")
            if not binary.startswith(b"\x7fELF"):
                raise RuntimeError("compiler did not return an ELF executable")
            output.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as artifact:
                staged = Path(artifact.name)
                try:
                    artifact.write(binary)
                    artifact.flush()
                    staged.chmod(0o755)
                    staged.replace(output)
                finally:
                    staged.unlink(missing_ok=True)
        finally:
            try:
                if created:
                    remove_container(name)
            finally:
                if proc is not None:
                    if proc.poll() is None:
                        os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait()
                    proc.stdout.close()
                    proc.stderr.close()
                if stderr:
                    if diagnostic_bytes is None:
                        _, diagnostic_bytes = _inspect_includes(
                            stderr, sdk, source if local else compilation_source, workdir)
                    if diagnostic_bytes:
                        diagnostics.write_bytes(diagnostic_bytes[:MAX_DIAGNOSTICS])
