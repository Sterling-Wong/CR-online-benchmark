"""Exercise Expert's deployment and response reserve with public wire snapshots."""

import copy
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from tests.test_s1_cpp_anchors import DOCKER, ROOT, grid_y, placement, unit, visible
from workspace.sdk.cr_benchmark import encode_message


@unittest.skipUnless(DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class ExpertContactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.binary = Path(folder.name) / "expert"
        command = [sys.executable, "workspace/cpp/build.py", "bots/expert", "--output", str(cls.binary)]
        if not DOCKER:
            command.append("--local")
        subprocess.run(command, cwd=ROOT, check=True, timeout=60, capture_output=True)

    def observe(self, seat, source):
        obs = SeatProtocol(seat).observation(source)
        messages = [
            {"protocol": PROTOCOL, "type": "start", "seat": seat},
            {"protocol": PROTOCOL, "type": "observe", "observation": obs},
            {"protocol": PROTOCOL, "type": "end"},
        ]
        execution = subprocess.run([self.binary], input=b"".join(map(encode_message, messages)),
                                   capture_output=True, check=True, timeout=6)
        _, response = map(json.loads, execution.stdout.splitlines())
        return validate_action(response["action"], obs)

    def test_spending_eight_elixir_opposite_an_approaching_threat(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                # Pilot frame 268a77e7 @245. Synthetic alternatives expose the reserve decision.
                source = visible(seat, elixir=10.)
                source.update(tick=245, phase="normal")
                source["time"] = {"remaining_ms": 167750, "elapsed_ms": 12250, "elixir_multiplier": 1}
                source["entities"] = [
                    unit(seat, True, 11, "Bomber", 3270, 19555, 140),
                    unit(seat, False, 33, "MiniPekkaHero", 14739, 11591, 2097),
                ]
                placement(source, seat, 0, 26000009, 8, [(3, 3)])
                self.assertEqual(self.observe(seat, source), {"kind": "wait"})

                safe = copy.deepcopy(source)
                safe["entities"].pop()
                self.assertEqual(self.observe(seat, safe), {
                    "kind": "play_card", "hand_slot": 0, "target_grid": [3, grid_y(seat, 3)],
                })

                placement(source, seat, 1, 26000087, 4, [(14, 9)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 1, "target_grid": [14, grid_y(seat, 9)],
                })

    def test_fragile_cycle_develops_behind_the_bridge(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                # p17 Expert opened with bridge Skeletons in four featured v2 losses.
                source = visible(seat, elixir=8.4)
                source.update(tick=125, phase="normal")
                source["time"] = {"remaining_ms": 173750, "elapsed_ms": 6250, "elixir_multiplier": 1}
                placement(source, seat, 0, 26000010, 1, [(3, 14), (3, 12), (3, 8), (3, 5)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 0, "target_grid": [3, grid_y(seat, 8)],
                })


if __name__ == "__main__":
    unittest.main()
