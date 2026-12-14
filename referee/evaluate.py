"""Freeze inputs, serialize retries per match, and finalize verified receipts."""
import hashlib
from importlib import metadata
import json
import os
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Lock
from uuid import uuid4

from . import packages, prebuild
from .compiler import COMPILER_TAG, BuildFault, compile_bot, compiler_identity
from .deckbuild import S1, match_decks
from .records import ROOT, RUNTIME, digest, lock, read_receipt, seal, write
from .replay import finalize_replay
from .runner import LIMITS, image_id, limits_for, official_image, remove_container


def source_hash(root=ROOT):
    files = {}
    for dirname in ("engine", "referee", "workspace/sdk", "workspace/cpp"):
        for p in sorted((root / dirname).rglob("*")):
            if p.is_file() and not any(x.startswith(".") or x == "__pycache__"
                                       for x in p.relative_to(root).parts):
                files[str(p.relative_to(root))] = hashlib.sha256(p.read_bytes()).hexdigest()
    return digest(files)


def run_worker(attempt):
    with (attempt / "referee.log").open("wb") as log:
        child = subprocess.Popen([sys.executable, "-B", "-m", "referee.battle", str(attempt), str(os.getpid())],
                                 cwd=ROOT, start_new_session=True, stdout=log, stderr=log)
        try:
            child.wait(timeout=LIMITS["match_s"])
        except subprocess.TimeoutExpired:
            raise RuntimeError("match_timeout") from None
        finally:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGKILL)
                child.wait()
    if child.returncode:
        raise RuntimeError(f"referee_exit_{child.returncode} (see {attempt.name}/referee.log)")
    return json.loads((attempt / "outcome.json").read_bytes())


def cleanup_attempt(attempt, job):
    """Try every seat and durably record whether the cleanup must be retried."""
    if not job["image"] and not job.get("isolated_build"):
        return True
    path = attempt / "cleanup.json"
    previous = json.loads(path.read_bytes()) if path.exists() else {}
    if previous.get("status") == "complete":
        return True
    errors = {}
    seat_containers = job["containers"] if job["image"] else []
    names = seat_containers + list(job.get("build_containers", {}).values())
    for name in names:
        try:
            remove_container(name)
        except Exception as exc:
            errors[name] = str(exc)
    state = {"status":"pending" if errors else "complete"}
    if errors or previous.get("last_errors"):
        state["last_errors"] = errors or previous["last_errors"]
    write(path, state)
    return not errors


def _version(entry):
    files, origin = entry
    return {**packages.inspect(files, allow_legacy="pr" not in origin), **origin}


def _local_runtime():
    libraries = {}
    for name in ("numpy", "onnxruntime", "JPype1"):
        try:
            libraries[name] = metadata.version(name)
        except metadata.PackageNotFoundError:
            pass
    home = os.environ.get("JAVA_HOME")
    jdk = Path(home) / "release" if home else None
    return {"python": platform.python_version(), "system": platform.system(), "kernel": platform.release(),
            "architecture": platform.machine(), "libraries": libraries,
            "jdk_release_sha256": hashlib.sha256(jdk.read_bytes()).hexdigest() if jdk and jdk.is_file() else None}


def _environment(local, image):
    from engine.runtime import distribution_path, runtime_identity

    if local:
        image = None
    else:
        image = official_image() if image is None else image_id(image)
    return {"referee_sha256": source_hash(), "crforge_lock": json.loads(
                (ROOT / "engine/assets.lock.json").read_bytes()),
            "image": image,
            "engine_build": runtime_identity(distribution_path()),
            "runtime": "local" if local else "docker", "limits": LIMITS,
            **({"local_runtime": _local_runtime()} if local else {})}


class RoundPackages:
    """Reuse each validated package and code build within this evaluator process."""

    def __init__(self, folder, environment, compiler, entries, *, container_compiler=False):
        # Docker binds each individual package dir. The parent can stay private.
        self.folder = folder
        self.environment = environment
        self.compiler = compiler
        self.local_compiler = environment["image"] is None and not container_compiler
        self.compiler_fingerprint = None
        self.versions = {key: _version(entry) for key, entry in entries.items()}
        keys = {version["sha256"] for version in self.versions.values()}
        self.locks = {key: Lock() for key in keys}
        self.artifacts = {}

    def prepare(self, job, inputs, versions, attempt, job_path):
        for seat, ((files, _), version) in enumerate(zip(inputs, versions, strict=True)):
            track = version.get("track")
            key = version["sha256"]
            index = str(seat)
            # Official anchor packages are trusted and use fresh bot processes every game.
            # Reuse their immutable ONNX files just as container rounds do.
            official = "official" in version and "pr" not in version
            if self.environment["image"] is None and track != "code" and not official:
                packages.materialize(files, Path(job["packages"][seat]))
                continue
            with self.locks[key]:
                if key not in self.artifacts:
                    source = self.folder / key
                    if not source.exists():
                        packages.materialize(files, source)
                    path, error, log = source, None, None
                    if track == "code":
                        path = self.folder / (key + "-binary")
                        path.mkdir(exist_ok=True)
                        path.chmod(0o755)
                        log = self.folder / (key + ".log")
                        name = f'{job["containers"][seat]}-build'
                        job["build_containers"][index] = name
                        if not self.local_compiler and self.environment["image"] is None:
                            job["isolated_build"] = True
                        write(job_path, job)
                        try:
                            compile_bot(source, path / "bot", compiler=self.compiler,
                                        local=self.local_compiler, name=name, diagnostics=log)
                        except BuildFault as exc:
                            error = exc.code
                    self.artifacts[key] = path, error, log
                path, error, log = self.artifacts[key]
            if log is not None and log.exists():
                shutil.copyfile(log, attempt / f"compile-{index}.log")
            if error is not None:
                job["compile_faults"][index] = error
            job["packages"][seat] = str(path)
            job["prepared"][index] = True


def evaluate(inputs, deck_ids, seed, *, local=False, image=None, runtime=RUNTIME,
             on_start=None, season=S1, replay_public=True, compiler_image=COMPILER_TAG,
             competition=None, prepared=None):
    if competition is None:
        deck_spec = match_decks(inputs, deck_ids, season)
    else:
        deck_spec = match_decks(inputs, deck_ids, season, preset_only=True)
    versions = ([_version(entry) for entry in inputs] if prepared is None
                else [prepared.versions[id(entry)] for entry in inputs])
    environment = _environment(local, image) if prepared is None else prepared.environment
    image = environment["image"]
    spec = {**deck_spec, **environment, "bots": versions, "replay_public": replay_public,
            "seed": seed, "seat_limits": [limits_for(bot.get("track")) for bot in versions]}
    if competition is not None:
        spec["competition"] = competition
    code_seats = [i for i, bot in enumerate(versions) if bot.get("track") == "code"]
    if code_seats:
        spec["compiler"] = (compiler_identity(local=local, image=compiler_image)
                            if prepared is None else prepared.compiler_fingerprint or prepared.compiler)
    mid = digest(spec)
    folder = runtime / "matches" / mid
    receipt = folder / "receipt.json"
    with lock(folder):
        attempts = sorted(folder.glob("attempt-*"))
        pending = []
        for previous in attempts:
            status = previous / "status.json"
            state = json.loads(status.read_bytes()) if status.exists() else {}
            if state.get("status") in (None, "running"):
                write(status, {**state, "status":"interrupted"})
            old = previous / "job.json"
            if old.exists() and not cleanup_attempt(previous, json.loads(old.read_bytes())):
                pending.append(previous.name)
        if pending:
            raise RuntimeError(f"container cleanup pending for {', '.join(pending)}")
        if receipt.exists():
            return read_receipt(receipt)
        if on_start:
            on_start(mid)
        attempt = folder / f"attempt-{len(attempts) + 1:05}"
        attempt.mkdir()
        dirs = [attempt / "a", attempt / "b"]
        container_prefix = f"crbench-{uuid4().hex}"
        job = {"spec":spec, "image":image, "packages":[str(p) for p in dirs],
               "containers":[f"{container_prefix}-{s}" for s in ("a", "b")]}
        job["build_containers"] = ({str(i): f"{container_prefix}-build-{i}" for i in code_seats}
                                   if prepared is None else {})
        job_path = attempt / "job.json"
        write(job_path, job)
        path = attempt / "status.json"
        state = {"status":"running", "started":int(time.time())}
        write(path, state)
        try:
            if prepared is None:
                for (files, _), dest in zip(inputs, dirs, strict=True):
                    packages.materialize(files, dest)
            else:
                job.update(prepared={}, compile_faults={})
                prepared.prepare(job, inputs, versions, attempt, job_path)
                write(job_path, job)
            outcome = run_worker(attempt)
            if competition and competition.get("phase") in ("pr", "full"):
                from .diagnostics import ranked_metrics
                # Both sides of an official calibration are published as benchmark anchors.
                seats = range(2) if all("official" in bot for bot in versions) else (competition["challenger_seat"],)
                for seat in seats:
                    ranked_metrics(outcome, attempt, seat)
            final = seal(spec, outcome)
            finalize_replay(attempt, folder, final)
            write(receipt, final)
        except BaseException as exc:
            write(path, {**state, "status":"environment_fault", "reason":str(exc)})
            cleanup_attempt(attempt, job)
            raise
        write(path, {**state, "status":outcome["status"], "receipt":final["sha256"]})
        if not cleanup_attempt(attempt, job):
            raise RuntimeError(f"container cleanup pending for {attempt.name}")
        return final



def evaluate_many(jobs, *, workers=2, container_compiler=False, stable_compiler=False, **kwargs):
    """Evaluate jobs in parallel with one C++ compilation per package per round.

    Jobs are (inputs, deck_ids, seed) or add a fourth dict with per-match
    competition metadata and/or a replay_public flag.
    """
    if workers < 1:
        raise ValueError("workers must be positive")
    jobs = list(jobs)
    if not jobs:
        return []
    entries = {id(entry): entry for inputs, *_ in jobs for entry in inputs}
    local = kwargs.get("local", False)
    bundle = os.environ.get("CR_BENCH_PREBUILT")
    if local and bundle:
        raise ValueError("prebuilt candidates require Docker isolation")
    environment = _environment(local, kwargs.get("image"))
    with tempfile.TemporaryDirectory(prefix="crbench-round-") as folder:
        prepared = RoundPackages(Path(folder), environment, None, entries, container_compiler=container_compiler)
        if any(v.get("track") == "code" for v in prepared.versions.values()):
            prepared.compiler = compiler_identity(local=prepared.local_compiler, image=kwargs.get("compiler_image", COMPILER_TAG))

        if stable_compiler and prepared.local_compiler:
            raise ValueError("stable compiler identity requires an isolated compiler")
        if (stable_compiler or bundle) and prepared.compiler:
            prepared.compiler_fingerprint = prebuild.compiler_fingerprint(prepared.compiler)

        if bundle:
            restored = prebuild.restore(Path(bundle), prepared.versions.values(),
                                        prepared.compiler_fingerprint, prepared.folder)
            if restored is not None:
                key, artifact = restored
                prepared.artifacts[key] = artifact

        def run(job):
            inputs, deck_ids, seed, *rest = job
            options = rest[0] if rest else {}
            if len(rest) > 1 or options.keys() - {"competition", "replay_public"}:
                raise ValueError("unsupported per-match options")
            return evaluate(inputs, deck_ids, seed, **{**kwargs, **options}, prepared=prepared)

        with ThreadPoolExecutor(max_workers=workers) as pool:
            return list(pool.map(run, jobs))
