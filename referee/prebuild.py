"""Transfer one approved candidate's isolated build to the shards of the same run."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import stat
from tempfile import TemporaryDirectory
from uuid import uuid4

from . import compiler, packages
from .diagnostics import public_log_tail
from .records import ROOT, digest, write
from .runner import docker


SCHEMA = "cr.prebuild.v1"
MANIFEST = "manifest.json"
EXECUTABLE = "bot"
DIAGNOSTICS = "diagnostics.log"
BUILD_FAULTS = {"compile_error", "compile_timeout", "compile_output_limit",
                "compile_out_of_memory", "illegal_include"}
ORIGIN_KEYS = ("pr", "commit", "author", "slug")
SHA256 = re.compile(r"[0-9a-f]{64}")


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def _origin(version):
    if not isinstance(version, dict):
        raise ValueError("invalid frozen candidate identity")
    result = {key: version.get(key) for key in ORIGIN_KEYS}
    if (type(result["pr"]) is not int or result["pr"] < 1
            or not isinstance(result["commit"], str) or not packages.HEX.fullmatch(result["commit"])
            or not all(isinstance(result[key], str) for key in ("slug", "author"))):
        raise ValueError("invalid frozen candidate identity")
    if "submission_path" in version:
        result["submission_path"] = version["submission_path"]
    packages.submission_source(result)
    return result


def _identity(version):
    result = {**_origin(version), **{key: version.get(key) for key in ("track", "sha256")}}
    if (result["track"] not in ("code", "model") or not isinstance(result["sha256"], str)
            or not SHA256.fullmatch(result["sha256"])):
        raise ValueError("invalid frozen candidate package identity")
    return result


def compiler_fingerprint(image):
    """Bind the root filesystem and effective environment, independent of image creation time."""
    spec = json.loads(docker("image", "inspect", "--format", "{{json .}}", image))
    config = spec["Config"]
    layers = spec["RootFS"]["Layers"]
    if (spec["Id"] != image or spec["Os"] != "linux" or spec["Architecture"] != "amd64"
            or not layers or not all(re.fullmatch(r"sha256:[0-9a-f]{64}", layer) for layer in layers)):
        raise ValueError("unexpected compiler image platform or root filesystem")
    # docker create overrides User, Entrypoint and WorkingDir. Labels, timestamps and
    # history do not affect compilation. The mount paths and gcc flags come from compiler.py.
    environment = {key: config.get(key) for key in ("Env", "Volumes")}
    sdk = {name: _sha((compiler.SDK / name).read_bytes()) for name in compiler.SDK_FILES}
    return "docker-compiler:" + digest({
        "platform": [spec["Os"], spec["Architecture"], spec.get("Variant")],
        "layers": layers,
        "environment": environment,
        "sdk": sdk,
        "compiler_driver": _sha(Path(compiler.__file__).read_bytes()),
        "dockerfile": _sha((ROOT / "Dockerfile.compiler").read_bytes()),
    })


def build(plan, output, *, image=compiler.COMPILER_TAG):
    """Load the immutable planned package and export an executable or a sealed build fault."""
    expected = _identity(plan["version"])
    files, actual = packages.read_submission(_origin(expected))
    if _identity(actual) != expected:
        raise ValueError("candidate differs from the frozen plan")
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"prebuild destination already exists: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".crbench-prebuild-", dir=output.parent) as scratch:
        work = Path(scratch)
        stage = work / "artifact"
        stage.mkdir()
        record = {"schema": SCHEMA, "candidate": expected, "compiler": None, "status": "model",
                  "fault": None, "executable_sha256": None, "diagnostics_sha256": None}
        if expected["track"] == "code":
            resolved = compiler.compiler_identity(image=image)
            record["compiler"] = compiler_fingerprint(resolved)
            source = work / "source"
            packages.materialize(files, source)
            target, log = stage / EXECUTABLE, stage / DIAGNOSTICS
            try:
                compiler.compile_bot(source, target, compiler=resolved, local=False,
                                     name=f"crbench-build-{uuid4().hex}", diagnostics=log)
            except compiler.BuildFault as exc:
                if exc.code not in BUILD_FAULTS:
                    raise
                record.update(status="fault", fault=exc.code)
            else:
                record.update(status="compiled", executable_sha256=_sha(target.read_bytes()))
            if log.exists():
                public = public_log_tail(log.read_text(errors="replace")).encode()
                if public:
                    log.write_bytes(public)
                    record["diagnostics_sha256"] = _sha(public)
                else:
                    log.unlink()
        write(stage / MANIFEST, record)
        (stage / MANIFEST).chmod(0o644)
        stage.rename(output)
    return record


def _read(path, maximum):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= maximum:
        raise ValueError(f"invalid prebuild member {path.name}")
    return path.read_bytes()


def restore(bundle, versions, fingerprint, destination):
    """Validate the handoff and install it into the private round cache."""
    if bundle.is_symlink() or not bundle.is_dir():
        raise ValueError("invalid prebuild folder")
    data = json.loads(_read(bundle / MANIFEST, 16 * 1024))
    keys = {"schema", "candidate", "compiler", "status", "fault", "executable_sha256", "diagnostics_sha256"}
    if not isinstance(data, dict) or data.keys() != keys or data["schema"] != SCHEMA:
        raise ValueError("invalid prebuild manifest")
    candidate = _identity(data["candidate"])
    if (candidate != data["candidate"] or not any(
            all(row.get(k) == value for k, value in candidate.items()) for row in versions)):
        raise ValueError("prebuild candidate is absent from the evaluation shard")
    if candidate["track"] == "model":
        if (data["status"] != "model" or any(data[key] is not None for key in
                ("compiler", "fault", "executable_sha256", "diagnostics_sha256"))
                or {item.name for item in bundle.iterdir()} != {MANIFEST}):
            raise ValueError("invalid model prebuild marker")
        return None

    if not fingerprint or data["compiler"] != fingerprint:
        raise ValueError("prebuild compiler or SDK differs from evaluator")
    key = candidate["sha256"]
    path, log = destination / (key + "-binary"), destination / (key + ".log")
    if data["status"] == "compiled" and data["fault"] is None:
        binary = _read(bundle / EXECUTABLE, compiler.MAX_EXECUTABLE)
        if not binary.startswith(b"\x7fELF") or _sha(binary) != data["executable_sha256"]:
            raise ValueError("prebuilt executable checksum mismatch")
    elif (data["status"] == "fault" and isinstance(data["fault"], str) and data["fault"] in BUILD_FAULTS
          and data["executable_sha256"] is None):
        binary = None
    else:
        raise ValueError("invalid prebuild outcome")

    diagnostics = None
    if data["diagnostics_sha256"] is not None:
        diagnostics = _read(bundle / DIAGNOSTICS, compiler.MAX_DIAGNOSTICS)
        if _sha(diagnostics) != data["diagnostics_sha256"]:
            raise ValueError("prebuild diagnostic checksum mismatch")
    expected = {MANIFEST}
    if binary is not None:
        expected.add(EXECUTABLE)
    if diagnostics is not None:
        expected.add(DIAGNOSTICS)
    if {item.name for item in bundle.iterdir()} != expected:
        raise ValueError("unexpected prebuild members")

    path.mkdir()
    path.chmod(0o755)
    if binary is not None:
        target = path / EXECUTABLE
        target.write_bytes(binary)
        target.chmod(0o755)
    if diagnostics is not None:
        log.write_bytes(diagnostics)
    return key, (path, data["fault"], log if diagnostics is not None else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plan", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--compiler-image", default=compiler.COMPILER_TAG)
    args = parser.parse_args()
    build(json.loads(args.plan.read_bytes()), args.output, image=args.compiler_image)


if __name__ == "__main__":
    main()
