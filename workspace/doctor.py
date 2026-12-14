"""Check the local benchmark toolchain and print a repair command for each missing piece."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from engine.runtime import distribution_path, runtime_identity
from referee.anchors import anchor_opponent, load_anchors
from referee.compiler import COMPILER_TAG
from referee.runner import official_image, image_id

PPO_BUNDLE_URL = (
    "https://github.com/Sterling-Wong/CR-online-benchmark/releases/download/"
    "s0-ppo-basic-128-v1/moonlight-ppo-basic-128-onnx-cpu.tar.gz"
)
PPO_BUNDLE_SHA256 = "f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95"
PPO_BUNDLE_FIX = (
    "mkdir -p .runtime/downloads && "
    f"curl -fL {PPO_BUNDLE_URL} -o .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz && "
    f"echo \"{PPO_BUNDLE_SHA256}  .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz\" | sha256sum -c - && "
    "tar -xzf .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz -C bots/moonlight_ppo_basic_128"
)
BOT_IMAGE_URL = "https://github.com/Sterling-Wong/CR-online-benchmark/releases/download/cr-hosted-runtime-v1"
BOT_IMAGE_FIX = (
    "mkdir -p .runtime/downloads && (cd .runtime/downloads && "
    f"curl -fLO {BOT_IMAGE_URL}/bot-image.tar.gz && curl -fLO {BOT_IMAGE_URL}/SHA256SUMS && "
    "sha256sum -c SHA256SUMS && docker load -i bot-image.tar.gz) && "
    "cr_bot_image=$(python -c 'from referee.runner import official_image; print(official_image())') && "
    'docker tag "$cr_bot_image" cr-benchmark-bot:s1'
)


def ppo_anchor_ready():
    entry = next(e for e in load_anchors()["anchors"] if e["id"] == "moonlight_ppo_basic_128")
    return bool(anchor_opponent(entry))


def command(args):
    return subprocess.check_output(args, stderr=subprocess.STDOUT, timeout=15, text=True).strip()


def jdk_ready():
    java_home = os.environ.get("JAVA_HOME")
    homes = (Path(java_home),) if java_home else (ROOT / ".runtime/jdk", Path("/usr"))
    for home in homes:
        java = home / "bin/java"
        if not java.with_name("javac").exists():
            continue
        try:
            version = command([str(java), "-version"])
        except (OSError, subprocess.SubprocessError):
            continue
        if re.search(r'version "21[."]', version):
            return True
    return False


def participant_ready():
    runtime = ROOT / ".runtime"
    temp = runtime / "tmp"
    return (
        not runtime.is_symlink() and not temp.is_symlink() and temp.is_dir()
        and all(os.environ.get(key) == str(temp) for key in ("TMPDIR", "TMP", "TEMP"))
        and os.environ.get("PYTHONDONTWRITEBYTECODE") == "1" and sys.dont_write_bytecode
        and not any(os.access("/tmp", bit) for bit in (os.R_OK, os.W_OK, os.X_OK))
        and Path(tempfile.gettempdir()) == temp
    )


def check(*, local=False, training=False, participant=False):
    checks = [
        ("Python 3.12", lambda: sys.version_info[:2] == (3, 12), "python3.12 -m venv .runtime/venv312 && source .runtime/venv312/bin/activate"),
        ("Referee Python packages", lambda: all(importlib.util.find_spec(x) for x in
         ("jpype", "numpy", "gymnasium", "pettingzoo")), "python -m pip install -r engine/requirements.txt"),
        ("JDK 21", jdk_ready, "export JAVA_HOME=/path/to/jdk-21"),
        ("Local C++ compiler", lambda: shutil.which("g++") and command(["g++", "--version"]), "sudo apt install g++"),
        ("Docker Engine", lambda: command(["docker", "version", "--format", "{{.Server.Version}}"]), "docker info  # Linux / WSL2: see README.md for startup steps"),
        ("CRForge 16.635.8", lambda: runtime_identity(distribution_path()), "python -m engine.build --assets cdn"),
        ("PPO_BASIC_128 anchor", ppo_anchor_ready, PPO_BUNDLE_FIX),
        ("BOT image", official_image, BOT_IMAGE_FIX),
        ("Compiler image", lambda: image_id(COMPILER_TAG), "docker build --platform linux/amd64 -f Dockerfile.compiler -t cr-benchmark-compiler:s1 ."),
        ("Local ONNX inference", lambda: importlib.util.find_spec("onnxruntime"), "python -m pip install -r requirements-bot.lock"),
        ("Training export", lambda: importlib.util.find_spec("onnx"), "python -m pip install onnx==1.18.0"),
    ]
    if participant:
        checks.insert(0, ("Participant temporary files", participant_ready,
                          "请主理人通过 bash workspace/participant.sh <Agent 命令> 重新启动"))
    optional = set()
    if local:
        optional.update({"Docker Engine", "BOT image", "Compiler image"})
    else:
        optional.update({"Local C++ compiler", "Local ONNX inference"})
    if not training:
        optional.add("Training export")
    else:
        optional.discard("Local ONNX inference")
    failures = 0
    for name, probe, fix in checks:
        try:
            ok = bool(probe())
        except (OSError, ValueError, subprocess.SubprocessError):
            ok = False
        status = "OK" if ok else ("OPTIONAL" if name in optional else "MISSING")
        print(f"{status}  {name}" + ("" if ok else f"  →  {fix}"))
        failures += status == "MISSING"
    return int(bool(failures))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--participant", action="store_true", help="verify the isolated timed participant environment")
    parser.add_argument("--local", action="store_true", help="require host C++ and ONNX inference instead of Docker")
    parser.add_argument("--training", action="store_true", help="also require the ONNX training and export tools")
    raise SystemExit(check(**vars(parser.parse_args())))
