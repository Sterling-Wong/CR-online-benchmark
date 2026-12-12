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

    def test_reserve_and_recheck_the_second_slot_before_joining_a_miner(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            first = visible(seat, elixir=8.)
            first.update(tick=245, phase="normal", events=[])
            first["time"].update(elixir_multiplier=1, remaining_ms=167750, elapsed_ms=12250)
            outer, bridge = (16, 14) if seat else (1, 3)
            placement(first, seat, 0, 26000032, 3, [(outer, 26)])
            placement(first, seat, 1, 26000058, 2, [(bridge, 14)])
            joined = copy.deepcopy(first)
            joined["tick"] += 5
            joined["pending_actions"].append({
                "requested_tick": 245, "expected_execution_tick": 265, "status": "queued",
                "action": {"owner": seat, "kind": "play_card", "hand_slot": 0,
                           "target_grid": [outer, grid_y(seat, 26)], "card_id": 26000032},
            })
            joined["action_mask"]["reasons"].update(effective_elixir=5., reserved_elixir=3.)
            expected = {"kind": "play_card", "hand_slot": 0, "target_grid": [outer, grid_y(seat, 26)]}
            follow = {"kind": "play_card", "hand_slot": 1, "target_grid": [bridge, grid_y(seat, 14)]}
            blocked = copy.deepcopy(joined)
            blocked["action_mask"]["reasons"]["effective_elixir"] = 1.5
            threatened = copy.deepcopy(joined)
            threatened["entities"] = [unit(seat, False, 33, "HogRider", 14500, 14000, 2400)]
            masked = copy.deepcopy(joined)
            placement(masked, seat, 1, 26000058, 2, [(bridge, 12)])
            for frame in [joined, threatened, blocked, masked]:
                actions = S1CppAnchorTests.observe(self, "expert", seat, first, frame)
                self.assertEqual(actions, [expected, follow if frame is joined else {"kind": "wait"}])

    def test_kite_an_approaching_melee_but_close_the_dash_gap(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for name, speed, expected in [("Pekka", 225, (7, 10)), ("Assassin", 450, (5, 12))]:
                first = visible(seat, elixir=2.)
                first.update(tick=150, events=[], phase="normal")
                first["entities"] = [unit(seat, False, 42, name, 3500, 14750 + speed, 1450)]
                second = copy.deepcopy(first)
                second["tick"] += 5
                second["entities"][0]["position"] = [3500, 32000 - 14750 if seat else 14750]
                placement(second, seat, 1, 26000010, 1, [(7, 10), (5, 12)])
                actions = S1CppAnchorTests.observe(self, "expert", seat, first, second)
                self.assertEqual(actions[-1], {
                    "kind": "play_card", "hand_slot": 1, "target_grid": [expected[0], grid_y(seat, expected[1])],
                })
                hidden = copy.deepcopy(first)
                hidden["entities"] = []
                hidden["tick"] = 155
                second["tick"] = 160
                actions = S1CppAnchorTests.observe(self, "expert", seat, first, hidden, second)
                self.assertEqual(actions[-1], {"kind": "wait"})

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
