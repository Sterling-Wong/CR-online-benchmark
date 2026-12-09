"""Freeze inputs, serialize retries per match, and finalize verified receipts."""
import hashlib
import json
import os
import signal
import subprocess
import sys
import time
from pathlib import Path
from uuid import uuid4

from . import packages
from .deckbuild import S0, match_decks
from .records import ROOT, RUNTIME, digest, lock, read_receipt, seal, write
from .replay import finalize_replay
from .runner import IMAGE_TAG, LIMITS, image_id, remove_container


def source_hash():
    files = {}
    for dirname in ("engine", "referee", "workspace/sdk"):
        for p in sorted((ROOT / dirname).rglob("*")):
            if p.is_file() and not any(x.startswith(".") or x == "__pycache__"
                                       for x in p.relative_to(ROOT).parts):
                files[str(p.relative_to(ROOT))] = hashlib.sha256(p.read_bytes()).hexdigest()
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
    if not job["image"]:
        return True
    path = attempt / "cleanup.json"
    previous = json.loads(path.read_bytes()) if path.exists() else {}
    if previous.get("status") == "complete":
        return True
    errors = {}
    for name in job["containers"]:
        try:
            remove_container(name)
        except Exception as exc:
            errors[name] = str(exc)
    state = {"status":"pending" if errors else "complete"}
    if errors or previous.get("last_errors"):
        state["last_errors"] = errors or previous["last_errors"]
    write(path, state)
    return not errors


def evaluate(inputs, deck_ids, seed, *, local=False, image=IMAGE_TAG, runtime=RUNTIME,
             on_start=None, season=S0, replay_public=True):
    from engine.runtime import distribution_path, runtime_identity
    deck_spec = match_decks(inputs, deck_ids, season)
    versions = [{**packages.inspect(files), **origin} for files, origin in inputs]
    image = None if local else image_id(image)
    spec = {**deck_spec, "bots":versions, "replay_public":replay_public,
            "seed":seed, "referee_sha256":source_hash(), "crforge_lock":json.loads(
                (ROOT / "engine/assets.lock.json").read_bytes()), "image":image,
            "engine_build":runtime_identity(distribution_path()),
            "runtime":"local" if local else "docker", "limits":LIMITS}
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
        write(attempt / "job.json", job)
        path = attempt / "status.json"
        state = {"status":"running", "started":int(time.time())}
        write(path, state)
        try:
            for (files, _), dest in zip(inputs, dirs, strict=True):
                packages.materialize(files, dest)
            outcome = run_worker(attempt)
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
