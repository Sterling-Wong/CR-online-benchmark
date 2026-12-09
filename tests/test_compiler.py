"""Run with CR_TEST_DOCKER=1 to exercise the prepared Docker images."""

import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from uuid import uuid4

from referee import packages
from referee.compiler import COMPILER_TAG, BuildFault, _inspect_includes, compile_bot, compiler_identity
from referee.protocol import PROTOCOL
from referee.runner import IMAGE_TAG, ROOT, Seat, docker, image_id, limits_for


class IncludePolicyTests(unittest.TestCase):
    def test_classifies_missing_and_outside_headers(self):
        def inspect(log):
            return _inspect_includes(log, Path("/sdk"), Path("/source"), Path("/tmp"))

        self.assertFalse(inspect(b". /usr/include/c++/14/vector\n.. /source/local.hpp\n")[0])
        self.assertTrue(inspect(b". /source/../etc/os-release\n")[0])
        self.assertTrue(inspect(b"/source/bot.cpp:1:10: fatal error: missing.hpp: No such file or directory\n")[0])
        self.assertFalse(inspect(b"/source/bot.cpp:1:10: error: expected declaration\n")[0])


@unittest.skipUnless(os.environ.get("CR_TEST_DOCKER") == "1", "set CR_TEST_DOCKER=1")
class CompilerContainerTests(unittest.TestCase):
    def test_compile_faults_then_successful_isolated_seat(self):
        compiler = compiler_identity(image=os.getenv("CR_TEST_COMPILER_IMAGE", COMPILER_TAG))
        image = image_id(IMAGE_TAG)
        template = (ROOT / "workspace/cpp/template.cpp").read_bytes()
        with tempfile.TemporaryDirectory(prefix="crbench-compiler-test-") as temporary:
            root = Path(temporary)
            failures = {
                "compile_error": b"int syntax error here;\n",
                "illegal_include": b'#include "/etc/os-release"\n' + template,
                "compile_timeout": template,
            }
            for code, contents in failures.items():
                with self.subTest(code=code):
                    name = f"crbench-test-{uuid4().hex}"
                    source, artifact = root / code / "source", root / code / "run/bot"
                    packages.materialize({"bot.cpp": contents}, source)
                    deadline = 0.5 if code == "compile_timeout" else 30
                    with patch("referee.compiler.COMPILE_TIMEOUT", deadline):
                        with self.assertRaises(BuildFault) as fault:
                            compile_bot(source, artifact, compiler=compiler, local=False, name=name,
                                        diagnostics=source.parent / "compile.log")
                    self.assertEqual(fault.exception.code, code)
                    self.assertFalse(artifact.exists())
                    self.assertEqual(docker("ps", "--all", "--filter", f"name=^{name}$", "--format", "{{.ID}}"),
                                     b"")

            source, artifact = root / "success/source", root / "success/run/bot"
            packages.materialize({"bot.cpp": template}, source)
            name = f"crbench-test-{uuid4().hex}"
            compile_bot(source, artifact, compiler=compiler, local=False, name=name,
                        diagnostics=source.parent / "compile.log")
            self.assertEqual([path.name for path in artifact.parent.iterdir()], ["bot"])
            self.assertEqual(docker("ps", "--all", "--filter", f"name=^{name}$", "--format", "{{.ID}}"), b"")
            with Seat(0, artifact.parent, "bot.cpp", image, name, track="code") as seat:
                self.assertEqual(seat.limits["step_s"], 0.2)
                self.assertEqual(limits_for("model")["step_s"], 2)
                hello = seat.exchange({"protocol": PROTOCOL, "type": "start", "seat": 0},
                                      seat.limits["start_s"], "startup_timeout")
                self.assertEqual(hello, {"protocol": PROTOCOL, "type": "ready"})
                state = json.loads(docker("inspect", name))[0]
                self.assertEqual(state["HostConfig"]["NetworkMode"], "none")
                self.assertTrue(state["HostConfig"]["ReadonlyRootfs"])
                self.assertEqual([(mount["Destination"], mount["RW"]) for mount in state["Mounts"]],
                                 [("/bot", False)])
