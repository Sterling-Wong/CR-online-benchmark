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
                # Pilot frame 268a77e7 @245. Place the frame on a quiet decision interval
                # so the with-threat and safe controls both offer an offensive decision.
                source = visible(seat, elixir=10.)
                source.update(tick=240, phase="normal")
                source["time"] = {"remaining_ms": 168000, "elapsed_ms": 12000, "elixir_multiplier": 1}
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

    def test_bridge_pull_precedes_tower_lock(self):
        for seat in (0, 1):
            for right in (False, True):
                with self.subTest(seat=seat, right=right):
                    source = visible(seat, elixir=4.0)
                    source.update(tick=245, phase="normal")
                    source["time"].update(remaining_ms=167750, elapsed_ms=12250, elixir_multiplier=1)
                    x = 9 if right else 8
                    source["entities"] = [unit(seat, False, 30, "HogRider",
                                               14500 if right else 3500, 15700, 2711)]
                    placement(source, seat, 0, 27000000, 3, [(x, 9), (x, 10)])
                    self.assertEqual(self.observe(seat, source), {
                        "kind": "play_card", "hand_slot": 0, "target_grid": [x, grid_y(seat, 9)],
                    })
                    covered = unit(seat, True, 31, "Cannon", 1000 * x + 500, 9500, 950)
                    covered["entity_kind"] = "building"
                    source["entities"].append(covered)
                    self.assertEqual(self.observe(seat, source), {"kind": "wait"})
                    source["entities"].pop()
                    placement(source, seat, 0, 27000000, 3, [(x, 10)])
                    self.assertEqual(self.observe(seat, source)["target_grid"], [x, grid_y(seat, 10)])
                    source["action_mask"]["reasons"]["effective_elixir"] = 2.5
                    self.assertEqual(self.observe(seat, source), {"kind": "wait"})

    def test_fragile_cycle_develops_behind_the_bridge(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                # p17 Expert opened with bridge Skeletons in four featured v2 losses.
                source = visible(seat, elixir=8.4)
                source.update(tick=120, phase="normal")
                source["time"] = {"remaining_ms": 174000, "elapsed_ms": 6000, "elixir_multiplier": 1}
                const_lane = 14 if seat == 1 else 3
                placement(source, seat, 0, 26000010, 1,
                          [(const_lane, row) for row in (14, 12, 8, 5)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 0, "target_grid": [const_lane, grid_y(seat, 8)],
                })

    def test_log_covers_graveyard_skeletons_below_the_aim_point(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                # Public Strong–PPO frame 527cb1067 @2120.
                source = visible(seat, elixir=4.)
                source.update(tick=2120, phase="normal")
                source["time"] = {"remaining_ms": 74000, "elapsed_ms": 106000, "elixir_multiplier": 1}
                source["entities"] = [
                    unit(seat, False, 60, "Graveyard_rework_Skeleton", 4390, 4455, 130),
                    unit(seat, False, 61, "Graveyard_rework_Skeleton", 4600, 3585, 130),
                    unit(seat, False, 62, "Graveyard_rework_Skeleton", 4170, 2847, 130),
                ]
                placement(source, seat, 0, 28000011, 2, [(4, 2), (4, 5)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 0, "target_grid": [4, grid_y(seat, 2)],
                })

    def test_fireball_prefers_damage_to_both_support_and_tower(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                source = visible(seat, elixir=8.)
                source["tick"] = 4920
                source["entities"] = [unit(seat, False, 70, "Wizard", 14500, 23500, 500)]
                placement(source, seat, 0, 28000000, 4, [(14, 21), (14, 24)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 0, "target_grid": [14, grid_y(seat, 24)],
                })


if __name__ == "__main__":
    unittest.main()
