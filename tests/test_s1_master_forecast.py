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

    def test_save_blocker_when_visible_fireball_covers_the_runner(self):
        cells = [(x, y) for x in range(18) for y in range(15)]
        for seat in (0, 1):
            for aim in (None, 3500, 14500):
                with self.subTest(seat=seat, aim=aim):
                    view = anchors.visible(seat, elixir=4.)
                    view.update(tick=1705, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    runner = anchors.unit(seat, False, 30, "HogRider", 3500, 12100, 1050)
                    spell = anchors.unit(seat, True, 32, "FireballSpell", 7062, 5290, None)
                    spell["entity_kind"] = "projectile"
                    if aim:
                        spell["visible_aim"] = anchors.point(seat, aim, 9500)
                    view["entities"] = [runner, spell]
                    anchors.placement(view, seat, 1, 26000000, 3, cells)
                    action, = anchors.S1CppAnchorTests.observe(self, "master", seat, view)
                    if aim == 3500:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], 1)

    def test_reconsider_defense_before_the_queued_order_arrives(self):
        cells = [(x, y) for x in range(18) for y in range(15)]
        for seat in (0, 1):
            for delay in (1, 16):
                with self.subTest(seat=seat, delay=delay):
                    view = anchors.visible(seat, elixir=3.2)
                    view.update(tick=1705, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    view["entities"] = [anchors.unit(seat, False, 30, "HogRider", 3500, 16400, 2700)]
                    view["pending_actions"] = [dict(
                        requested_tick=view["tick"] + delay - 21, expected_execution_tick=view["tick"] + delay,
                        status="queued", action=dict(owner=seat, kind="play_card", hand_slot=0, card_id=26000021,
                                                     target_grid=[14, anchors.grid_y(seat, 14)]))]
                    view["action_mask"]["reasons"]["reserved_elixir"] = 4.
                    anchors.placement(view, seat, 1, 27000000, 3, cells)
                    anchors.placement(view, seat, 2, 26000010, 1, cells)
                    action, = anchors.S1CppAnchorTests.observe(self, "master", seat, view)
                    if delay == 1:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], 1)
                        self.assertLess(action["target_grid"][0], 9)

    def test_escort_prices_a_runner_in_rotation_and_the_remaining_hand(self):
        for seat in (0, 1):
            for ready, elixir, expected in ((True, 3.2, None), (False, 3.2, 1), (True, 5.6, 0)):
                with self.subTest(seat=seat, ready=ready, elixir=elixir):
                    old = anchors.visible(seat, elixir=.1)
                    old.update(tick=360, phase="normal", events=[])
                    old["time"].update(elixir_multiplier=1, remaining_ms=162000, elapsed_ms=18000)
                    cards = [26000021, 26000010, 26000030, 28000008, 28000011]
                    if not ready:
                        cards = cards[1:] + cards[:1]
                    for index, card in enumerate(cards):
                        old["events"].append(dict(owner=1-seat, event_type="action_executed", card_id=card,
                                                  tick=70+65*index, data={"native_event_id": str(index)}))
                    view = anchors.visible(seat, elixir=elixir)
                    view.update(tick=600, phase="normal", events=old["events"])
                    view["time"].update(elixir_multiplier=1, remaining_ms=150000, elapsed_ms=30000)
                    view["entities"] = [anchors.unit(seat, True, 42, "Knight", 3500, 17700, 1850)]
                    hand = [26000014, 26000010, 28000008, 28000011]
                    view["players"][seat].update(hand=hand, next_card=27000000,
                                                 deck=hand+[27000000, 26000003, 26000030, 26000000])
                    for slot, (card, cost) in enumerate(zip(hand, (4, 1, 2, 2))):
                        cells = [(x, y) for x in range(18) for y in range(32 if slot == 2 else 15)]
                        anchors.placement(view, seat, slot, card, cost, cells if cost <= elixir else [])
                        if cost > elixir:
                            view["action_mask"]["hand_slots"][slot] = False
                    action = anchors.S1CppAnchorTests.observe(self, "master", seat, old, view)[-1]
                    if expected is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], expected)
                        self.assertEqual(action["target_grid"], [3, anchors.grid_y(seat, 14)])

    def test_spend_two_spells_when_no_single_play_can_tie_regulation(self):
        for seat in (0, 1):
            first = anchors.visible(seat, elixir=6., enemy_left_hp=320)
            first.update(tick=3540, phase="normal", events=[])
            first["time"].update(elixir_multiplier=2, remaining_ms=3000, elapsed_ms=177000)
            first["players"][1 - seat]["crowns"] = 1
            anchors.placement(first, seat, 0, 28000000, 4, [(3, 25)])
            anchors.placement(first, seat, 1, 28000008, 2, [(3, 25)])
            second = anchors.visible(seat, elixir=2.6, enemy_left_hp=320)
            second.update(tick=3565, phase="normal", events=[])
            second["time"].update(elixir_multiplier=2, remaining_ms=1750, elapsed_ms=178250)
            second["players"][1 - seat]["crowns"] = 1
            anchors.placement(second, seat, 1, 28000008, 2, [(3, 25)])
            actions = anchors.S1CppAnchorTests.observe(self, "master", seat, first, second)
            self.assertEqual(actions, [
                {"kind": "play_card", "hand_slot": slot, "target_grid": [3, anchors.grid_y(seat, 25)]}
                for slot in (0, 1)
            ])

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
