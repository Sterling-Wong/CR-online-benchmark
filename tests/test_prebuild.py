"""The ranked build handoff is bound to a candidate, compiler and SDK."""

import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import compiler, packages, prebuild
from referee.deckbuild import S1
from referee.evaluate import evaluate_many
from referee.records import ROOT, write
from referee.runner import IMAGE_TAG, Seat, image_id
from workspace.sdk.cr_benchmark import PROTOCOL


CANDIDATE_ID = {"pr": 13, "commit": "a" * 40, "author": "alice", "slug": "alice__code"}
LAYER = "sha256:" + "1" * 64
IMAGES = ["sha256:" + char * 64 for char in "23"]
ELF = b"\x7fELF" + b"fixture executable"
LOG = b"/source/bot.cpp:2: error: fixture diagnostic\n"
COMPILER_KEY = "docker-compiler:" + "d" * 64


def _packages(track="code"):
    prefix = "s1/code" if track == "code" else "s1/model"
    return packages.directory(ROOT / "submissions/_example" / prefix)


def _image_info(image, *, layer=LAYER, env=None):
    return {"Id": image, "Os": "linux", "Architecture": "amd64",
            "RootFS": {"Type": "layers", "Layers": [layer]},
            "Config": {"Labels": {"build_time": image}, "Env": env or ["LC_ALL=C", "PATH=/usr/bin"]}}


class CompilerFingerprintTests(unittest.TestCase):
    def test_runtime_inputs_and_sdk_define_compiler_identity(self):
        with patch("referee.prebuild.docker") as inspect:
            def fingerprint(image, **options):
                inspect.return_value = json.dumps(_image_info(image, **options)).encode()
                return prebuild.compiler_fingerprint(image)

            original = fingerprint(IMAGES[0])
            self.assertEqual(original, fingerprint(IMAGES[1]))
            self.assertNotEqual(original, fingerprint(IMAGES[0], layer="sha256:" + "8" * 64))
            self.assertNotEqual(original, fingerprint(IMAGES[0], env=["LC_ALL=C.UTF-8", "PATH=/usr/bin"]))
            with TemporaryDirectory() as temporary:
                sdk = Path(temporary)
                for member in compiler.SDK_FILES:
                    shutil.copyfile(compiler.SDK / member, sdk / member)
                with patch.object(compiler, "SDK", sdk):
                    self.assertEqual(original, fingerprint(IMAGES[0]))
                    with (sdk / compiler.SDK_FILES[0]).open("ab") as file:
                        file.write(b"\n// SDK modified")
                    self.assertNotEqual(original, fingerprint(IMAGES[0]))


class PrebuildTests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.bundle = self.root / "prebuilt"
        self.cache = self.root / "cache"
        self.cache.mkdir()
        self.files = _packages()
        self.version = {**packages.inspect(self.files), **CANDIDATE_ID}

    def plan(self, compile_mock=None):
        with (patch.object(packages, "read_submission", return_value=(self.files, self.version)) as read,
              patch.object(compiler, "compiler_identity", return_value=IMAGES[0]) as resolve,
              patch.object(prebuild, "compiler_fingerprint", return_value=COMPILER_KEY),
              patch.object(compiler, "compile_bot", side_effect=compile_mock) as compile_bot):
            value = prebuild.build({"version": self.version, "games": []}, self.bundle)
        read.assert_called_once_with(CANDIDATE_ID)
        self.assertEqual(resolve.call_count, self.version["track"] == "code")
        self.assertEqual(compile_bot.call_count, self.version["track"] == "code")
        return value

    def test_two_shards_restore_the_candidate_and_preserve_its_provenance(self):
        def compile_fixture(source, target, *, local, compiler, diagnostics, **_):
            self.assertEqual((source / "bot.cpp").read_bytes(), self.files["bot.cpp"])
            self.assertFalse(local)
            self.assertEqual(compiler, IMAGES[0])
            target.write_bytes(ELF)
            diagnostics.write_bytes(LOG)

        manifest = self.plan(compile_fixture)
        self.assertEqual(manifest["status"], "compiled")
        # Actions download does not preserve executable permissions.
        (self.bundle / prebuild.EXECUTABLE).chmod(0o644)
        entrant = (self.files, CANDIDATE_ID)
        opponent = (_packages("model"), {"official": "fixture"})
        jobs = [([entrant, opponent], ["p01", "p02"], seed) for seed in range(4)]

        def run_match(attempt):
            job = json.loads((attempt / "job.json").read_bytes())
            binary = Path(job["packages"][0]) / "bot"
            self.assertTrue(job["image"])
            self.assertTrue(job["prepared"]["0"])
            self.assertEqual(binary.read_bytes(), ELF)
            self.assertEqual(binary.stat().st_mode & 0o777, 0o755)
            self.assertEqual((attempt / "compile-0.log").read_bytes(), b"[path]:2: error: fixture diagnostic\n")
            self.assertEqual(job["build_containers"], {})
            return {"status": "completed", "result": {"winner": 0, "tick": 100}}

        with (patch.dict(os.environ, {"CR_BENCH_PREBUILT": str(self.bundle)}),
              patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.official_image", return_value="fixture-bot-image"),
              patch("referee.evaluate.compiler_identity", side_effect=IMAGES),
              patch.object(prebuild, "compiler_fingerprint", return_value=COMPILER_KEY),
              patch("referee.evaluate.compile_bot") as rebuild,
              patch("referee.evaluate.remove_container"),
              patch("referee.evaluate.run_worker", side_effect=run_match)):
            runtime = self.root / "runtime"
            first = evaluate_many(jobs[::2], runtime=runtime)
            second = evaluate_many(jobs[1::2], runtime=runtime)
            rebuild.assert_not_called()
        self.assertEqual({row["spec"]["compiler"] for row in first + second}, {COMPILER_KEY})
        self.assertEqual({row["spec"]["seed"] for row in first + second}, set(range(4)))

    def test_can_restore_compile_fault_and_diagnostics(self):
        def broken(_source, _target, *, diagnostics, **_options):
            diagnostics.write_bytes(LOG)
            raise compiler.BuildFault("compile_error")

        manifest = self.plan(broken)
        self.assertEqual(manifest["fault"], "compile_error")
        key, (folder, fault, log) = prebuild.restore(self.bundle, [self.version], COMPILER_KEY, self.cache)
        self.assertEqual(key, self.version["sha256"])
        self.assertFalse((folder / "bot").exists())
        self.assertEqual(fault, "compile_error")
        self.assertEqual(log.read_bytes(), b"[path]:2: error: fixture diagnostic\n")

    def test_rejects_tampering_and_mismatched_bindings(self):
        def compile_fixture(_source, target, **_options):
            target.write_bytes(ELF)

        value = self.plan(compile_fixture)
        with self.assertRaisesRegex(ValueError, "candidate is absent"):
            prebuild.restore(self.bundle, [{**self.version, "pr": 14}], COMPILER_KEY, self.cache)
        with self.assertRaisesRegex(ValueError, "compiler or SDK"):
            prebuild.restore(self.bundle, [self.version], "different compiler", self.cache)
        executable = self.bundle / prebuild.EXECUTABLE
        executable.write_bytes(ELF + b"alteration")
        with self.assertRaisesRegex(ValueError, "checksum"):
            prebuild.restore(self.bundle, [self.version], COMPILER_KEY, self.cache)
        executable.unlink()
        (self.root / "external").write_bytes(ELF)
        executable.symlink_to(self.root / "external")
        with self.assertRaisesRegex(ValueError, "invalid prebuild member"):
            prebuild.restore(self.bundle, [self.version], COMPILER_KEY, self.cache)
        executable.unlink()
        write(self.bundle / prebuild.MANIFEST, {**value, "status": "local"})
        with self.assertRaisesRegex(ValueError, "invalid prebuild outcome"):
            prebuild.restore(self.bundle, [self.version], COMPILER_KEY, self.cache)

    def test_model_marker_does_not_require_or_produce_a_compiler_output(self):
        self.files = _packages("model")
        self.version = {**packages.inspect(self.files), **CANDIDATE_ID}
        manifest = self.plan()
        self.assertEqual(manifest["status"], "model")
        self.assertEqual({path.name for path in self.bundle.iterdir()}, {prebuild.MANIFEST})
        self.assertIsNone(prebuild.restore(self.bundle, [self.version], None, self.cache))

    def test_cannot_load_prebuilt_for_local_execution(self):
        with (patch.dict(os.environ, {"CR_BENCH_PREBUILT": str(self.bundle)}),
              patch("engine.runtime.runtime_identity", return_value={}),
              patch("referee.evaluate.compiler_identity", return_value="fixture")):
            inputs = [(self.files, CANDIDATE_ID)] * 2
            with self.assertRaisesRegex(ValueError, "Docker isolation"):
                evaluate_many([(inputs, ["p01", "p02"], 1)], local=True)


@unittest.skipUnless(os.environ.get("CR_TEST_DOCKER") == "1", "set CR_TEST_DOCKER=1")
class IsolatedHandoffTest(unittest.TestCase):
    def test_pinned_compiler_and_isolated_seat_use_a_real_git_candidate(self):
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "git"
            repo.mkdir()

            def git(*args):
                return subprocess.check_output(["git", "-C", str(repo), *args])

            git("init", "-q", "-b", "main")
            package = _packages()
            path = f"submissions/s1/{CANDIDATE_ID['slug']}"
            packages.materialize(package, repo / path)
            git("add", "submissions")
            git("-c", "user.name=Fixture", "-c", "user.email=fixture@localhost", "commit", "-qm", "candidate")
            commit = git("rev-parse", "HEAD").decode().strip()
            version = {**packages.inspect(package), **CANDIDATE_ID, "commit": commit, "season": S1,
                       "submission_path": path}
            artifact = root / "artifact"
            with patch.object(packages, "git", side_effect=git):
                result = prebuild.build({"version": version}, artifact)
            self.assertEqual(result["status"], "compiled")
            compiler_id = compiler.compiler_identity()
            cache = root / "cache"
            cache.mkdir()
            _, (folder, error, _) = prebuild.restore(
                artifact, [version], prebuild.compiler_fingerprint(compiler_id), cache)
            self.assertIsNone(error)
            with Seat(0, folder, "bot.cpp", image_id(IMAGE_TAG), f"crbench-{root.name}-prebuilt", track="code") as seat:
                ready = seat.exchange({"type": "start", "protocol": PROTOCOL, "seat": 0}, 15, "startup_timeout")
            self.assertEqual(ready, {"type": "ready", "protocol": PROTOCOL})


if __name__ == "__main__":
    unittest.main()
