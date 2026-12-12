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

    def test_reserve_then_pull_before_the_fast_unit_crosses(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                source = visible(seat, elixir=8.)
                source.update(tick=120, phase="normal", events=[])
                source["time"].update(remaining_ms=174000, elapsed_ms=6000, elixir_multiplier=1)
                placement(source, seat, 0, 26000009, 8, [(3, 3)])
                placement(source, seat, 1, 27000000, 3, [(7, 10), (10, 10)])
                self.assertEqual(self.observe(seat, source), {"kind": "wait"})

                source["tick"] += 5
                source["entities"] = [unit(seat, False, 11, "HogRider", 3500, 17200, 2711),
                                      unit(seat, False, 12, "Skeleton", 14500, 9000, 130)]
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 1, "target_grid": [7, grid_y(seat, 10)],
                })

    def test_support_a_survivor_then_use_the_open_pocket(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                source = visible(seat, elixir=6.)
                source["entities"] = [unit(seat, True, 20, "Knight", 14500, 15000, 2200)]
                placement(source, seat, 1, 26000014, 4, [(3, 14), (14, 14)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 1, "target_grid": [14, grid_y(seat, 14)],
                })

                source["players"][seat]["crowns"] = 1
                for t in source["towers"]:
                    if t["owner"] != seat and t["tower_kind"] == "princess_left":
                        t.update(active=False, hitpoints=0)
                placement(source, seat, 1, 26000014, 4, [(8, 20), (14, 14)])
                self.assertEqual(self.observe(seat, source), {
                    "kind": "play_card", "hand_slot": 1, "target_grid": [8, grid_y(seat, 20)],
                })

    def test_follow_the_open_lane_when_the_king_is_in_reach(self):
        for seat in (0, 1):
            source = visible(seat, elixir=7.)
            source["players"][seat]["crowns"] = 1
            for t in source["towers"]:
                if t["owner"] != seat:
                    if t["tower_kind"] == "princess_right":
                        t.update(active=False, hitpoints=0)
                    elif t["tower_kind"] == "king":
                        t.update(hitpoints=2700)
            placement(source, seat, 1, 26000000, 3, [(9, 20), (13, 20), (14, 14)])
            self.assertEqual(self.observe(seat, source), {
                "kind": "play_card", "hand_slot": 1, "target_grid": [13, grid_y(seat, 20)],
            })

            # CRForge can remove the destroyed tower row altogether.
            source["towers"] = [t for t in source["towers"] if t["active"]]
            self.assertEqual(self.observe(seat, source), {
                "kind": "play_card", "hand_slot": 1, "target_grid": [13, grid_y(seat, 20)],
            })

    def test_stage_slow_tank_and_release_support_when_it_advances(self):
        for seat in (0, 1):
            source = visible(seat, elixir=9.8)
            source.update(tick=225, phase="normal", events=[])
            source["time"].update(remaining_ms=168750, elapsed_ms=11250, elixir_multiplier=1)
            source["players"][seat]["deck"] = [26000009, 26000013, 26000018, 26000048,
                                               26000043, 26000087, 28000001, 28000008]
            col = 9 if seat else 8
            placement(source, seat, 0, 26000009, 8, [(col, 0), (3, 14), (14, 14)])
            self.assertEqual(self.observe(seat, source), {
                "kind": "play_card", "hand_slot": 0, "target_grid": [col, grid_y(seat, 0)],
            })
            source["action_mask"]["hand_slots"][0] = False
            source["action_mask"]["reasons"]["effective_elixir"] = 6.
            source["entities"] = [unit(seat, True, 21, "Golem", 3500, 6100, 8180)]
            placement(source, seat, 2, 26000048, 4, [(3, 10), (14, 10)])
            self.assertEqual(self.observe(seat, source), {"kind": "wait"})
            source["entities"] = [unit(seat, True, 21, "Golem", 3500, 11500, 8180)]
            self.assertEqual(self.observe(seat, source), {
                "kind": "play_card", "hand_slot": 2, "target_grid": [3, grid_y(seat, 10)],
            })

    def test_cycle_through_one_elixir_card_without_exposing_the_cannon(self):
        for seat in (0, 1):
            source = visible(seat, elixir=6.)
            source.update(tick=240, phase="normal", events=[])
            source["time"].update(remaining_ms=168000, elapsed_ms=12000, elixir_multiplier=1)
            source["players"][seat]["deck"] = [26000021, 26000010, 26000014, 26000030,
                                               27000000, 28000000, 28000011, 26000038]
            col = 14 if seat else 3
            placement(source, seat, 0, 27000000, 3, [(8, 9)])
            placement(source, seat, 2, 26000030, 1, [(col, 14)])
            self.assertEqual(self.observe(seat, source), {
                "kind": "play_card", "hand_slot": 2, "target_grid": [col, grid_y(seat, 14)],
            })
            source["action_mask"]["reasons"]["effective_elixir"] = 3.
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
