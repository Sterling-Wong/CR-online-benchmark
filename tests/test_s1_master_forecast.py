"""Check public decisions where staged spawn pressure competes with defense."""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
import unittest

from tests import test_s1_cpp_anchors as anchors


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterForecastTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        binary = Path(directory.name) / "master"
        command = [sys.executable, "workspace/cpp/build.py", "bots/master", "--output", str(binary)]
        if not anchors.DOCKER:
            command.append("--local")
        subprocess.run(command, cwd=anchors.ROOT, check=True, timeout=60, capture_output=True)
        cls.binaries = {"master": binary}

    def test_supported_graveyard_respects_opposite_lane_defense(self):
        for seat in (0, 1):
            for scenario, expected in (("idle", None), ("supported", 0), ("defend", 1)):
                with self.subTest(seat=seat, scenario=scenario):
                    source = anchors.visible(seat, elixir=7, enemy_left_hp=3000)
                    source["phase"] = "normal"
                    source["time"] = {"remaining_ms": 90000, "elapsed_ms": 90000, "elixir_multiplier": 1}
                    positions = ((3, 13), (3, 9), (3, 5), (14, 13), (14, 7))
                    anchors.placement(source, seat, 0, 28000010, 5, [(1, 23), (2, 24), (15, 24)])
                    anchors.placement(source, seat, 1, 26000010, 1, positions)
                    anchors.placement(source, seat, 2, 26000000, 3, positions)
                    if scenario != "idle":
                        source["entities"].append(anchors.unit(seat, True, 21, "Knight", 3500, 21000, 2300))
                    if scenario == "defend":
                        source["entities"].append(anchors.unit(seat, False, 22, "Pekka", 14000, 9400, 5910))
                    [action] = anchors.S1CppAnchorTests.observe(self, "master", seat, source)
                    self.assertEqual(action.get("hand_slot"), expected)
                    self.assertEqual(action["kind"], "wait" if expected is None else "play_card")


if __name__ == "__main__":
    unittest.main()
