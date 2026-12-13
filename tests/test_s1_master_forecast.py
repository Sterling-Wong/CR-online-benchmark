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

    def test_opening_preserves_a_response_until_reveal_or_overflow(self):
        for seat in (0, 1):
            for mode in ("blind", "preview", "reveal", "contact", "full"):
                with self.subTest(seat=seat, mode=mode):
                    bank = 9.6 if mode == "full" else 7.6
                    source = anchors.visible(seat, elixir=bank)
                    tick = 205 if mode == "full" else 110
                    source.update(tick=tick, phase="normal", events=[])
                    source["time"].update(elapsed_ms=50*tick, remaining_ms=180000-50*tick, elixir_multiplier=1)
                    # A Giant Skeleton start leaves enough for Bats on
                    # the next draw, but not for an Electro Wizard.
                    hand = (28000001, 26000046, 26000042, 26000020)
                    preview = 26000049 if mode == "preview" else 26000036
                    source["players"][seat].update(hand=hand, next_card=preview)
                    for slot, (card, cost) in enumerate(zip(hand, (3, 3, 4, 6))):
                        cells = [(x, y) for x in range(18) for y in range(32 if slot == 0 else 15)]
                        anchors.placement(source, seat, slot, card, cost, cells)
                    if mode == "reveal":
                        source["events"] = [dict(owner=1-seat, event_type="action_executed", card_id=26000021,
                                                 tick=105, data={"native_event_id": "first"})]
                    if mode == "contact":
                        source["entities"] = [anchors.unit(seat, False, 77, "HogRider", 3500, 14000, 2100)]
                    action, = anchors.S1CppAnchorTests.observe(self, "master", seat, source)
                    self.assertEqual(action["kind"] == "wait", mode == "blind")
                    if mode == "preview":
                        self.assertEqual(action.get("hand_slot"), 3)

    def test_bridge_attack_keeps_a_defensive_reserve(self):
        for seat in (0, 1):
            source = anchors.visible(seat, elixir=6.29, enemy_left_hp=3844)
            source.update(tick=800, phase="normal")
            source["time"].update(elapsed_ms=40000, remaining_ms=140000, elixir_multiplier=1)
            source["towers"][seat * 3 + 1]["hitpoints"] = 3337
            cannon = anchors.unit(seat, True, 53, "Cannon", 10500, 11500, 504)
            cannon.update(entity_kind="building", max_hitpoints=1316)
            source["entities"] = [cannon]
            source["events"] = [
                dict(owner=1 - seat, event_type="action_executed", card_id=card, tick=tick,
                     data={"native_event_id": str(tick)})
                for tick, card in [(115, 26000038), (140, 26000010), (165, 26000021), (180, 26000030),
                                   (250, 28000011), (430, 26000038), (475, 26000010)]
            ]
            hand = (26000064, 26000021, 26000065, 26000010)
            source["players"][seat].update(hand=hand, next_card=28000014)
            cells = [(x, y) for x in range(18) for y in range(15)]
            for slot, (card, cost) in enumerate(zip(hand, (3, 4, 4, 1))):
                anchors.placement(source, seat, slot, card, cost, cells)
            source["action_mask"]["reasons"]["effective_elixir"] = 5.
            hold, = anchors.S1CppAnchorTests.observe(self, "master", seat, source)
            self.assertEqual(hold["kind"], "wait")
            source["action_mask"]["reasons"]["effective_elixir"] = 6.29
            action, = anchors.S1CppAnchorTests.observe(self, "master", seat, source)
            self.assertEqual(action.get("hand_slot"), 1)
            self.assertLess(action["target_grid"][0], 9)
            self.assertEqual(anchors.grid_y(seat, action["target_grid"][1]), 14)

    def test_cover_lingering_tank_while_barbarians_counterpush(self):
        for seat in (0, 1):
            view = anchors.visible(seat, elixir=4.15)
            view.update(tick=905, phase="normal", events=[])
            view["time"].update(elapsed_ms=45250, remaining_ms=134750, elixir_multiplier=1)
            view["events"] = [
                dict(owner=1 - seat, event_type="action_executed", card_id=card, tick=tick,
                     data={"native_event_id": str(tick)})
                for tick, card in [(145, 26000033), (230, 26000039), (255, 28000016),
                                   (395, 28000002), (805, 26000060), (835, 28000008)]
            ]
            view["entities"] = [
                anchors.unit(seat, True, 11, "Barbarian", 3291, 19232, 493),
                anchors.unit(seat, True, 12, "Barbarian", 4186, 18306, 839),
                anchors.unit(seat, True, 13, "Barbarian", 4189, 17294, 839),
                anchors.unit(seat, True, 14, "Barbarian", 3188, 17177, 839),
                anchors.unit(seat, True, 15, "Barbarian", 3177, 18237, 839),
                anchors.unit(seat, False, 16, "SpearGoblinGiant", 14384, 13882, 212),
                anchors.unit(seat, False, 17, "SpearGoblinGiant", 15072, 13888, 212),
                anchors.unit(seat, False, 18, "GoblinGiant", 14735, 12985, 4317),
            ]
            anchors.placement(view, seat, 0, 26000015, 4, [(x, y) for x in range(18) for y in range(15)])
            anchors.placement(view, seat, 2, 28000000, 4, [(x, y) for x in range(18) for y in range(32)])
            for unit in view["entities"][:5]:
                unit["max_hitpoints"] = 1145
            view["entities"][7]["max_hitpoints"] = 4969
            action, = anchors.S1CppAnchorTests.observe(self, "master", seat, view)
            self.assertEqual(action.get("hand_slot"), 0)
            self.assertGreaterEqual(action["target_grid"][0], 9)
            self.assertLess(anchors.grid_y(seat, action["target_grid"][1]), 13)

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


    def test_overtime_cycle_takes_the_tower_before_a_second_push(self):
        for seat in (0, 1):
            for mode in ("race", "deadline", "defend", "unknown"):
                with self.subTest(seat=seat, mode=mode):
                    view = anchors.visible(seat, elixir=4.89, enemy_left_hp=366)
                    view.update(tick=4200)
                    view["time"].update(elapsed_ms=210000, remaining_ms=90000, elixir_multiplier=2)
                    if mode == "deadline":
                        view.update(tick=5920)
                        view["time"].update(elapsed_ms=296000, remaining_ms=4000, elixir_multiplier=3)
                    hand = (26000014, 26000021, 28000000, 28000011)
                    cycle = (26000010, 26000030, 27000000, 26000038)
                    view["players"][seat].update(hand=hand, next_card=None if mode == "unknown" else cycle[0])
                    view["events"] = [dict(
                        owner=seat, event_type="action_executed", tick=3800 + index * 80,
                        card_id=card, data={"native_event_id": str(index)},
                    ) for index, card in enumerate(cycle)]
                    view["entities"] = [
                        anchors.unit(seat, True, 71, "IceGolemite", 3500, 15344, 1267),
                        anchors.unit(seat, False, 72, "MightyMiner", 3500, 22499, 3595),
                    ]
                    if mode == "defend":
                        view["entities"].append(anchors.unit(seat, False, 73, "HogRider", 14500, 11600, 2350))
                    for slot, card in enumerate(hand):
                        cells = [(x, y) for x in range(18) for y in range(32 if slot == 2 else 15)]
                        anchors.placement(view, seat, slot, card, 2 if slot == 3 else 4, cells)
                    action, = anchors.S1CppAnchorTests.observe(self, "master", seat, view)
                    if mode == "race":
                        self.assertEqual(action.get("hand_slot"), 2)
                        self.assertLess(action["target_grid"][0], 7)
                    elif mode == "defend":
                        self.assertNotEqual(action.get("hand_slot"), 2)
                    else:
                        self.assertNotEqual(action.get("hand_slot"), 2)

    def test_bank_for_lethal_spell_only_until_affordable(self):
        for seat in (0, 1):
            views = []
            for tick, bank in [(4200, 3.7), (4210, 4.05)]:
                view = anchors.visible(seat, elixir=bank, enemy_left_hp=240)
                view.update(tick=tick)
                view["time"].update(elapsed_ms=tick * 50, remaining_ms=300000 - tick * 50, elixir_multiplier=2)
                view["players"][seat].update(hand=(26000000, 28000000, 26000010, 26000014))
                anchors.placement(view, seat, 0, 26000000, 3, [(14, 14), (3, 14)])
                anchors.placement(view, seat, 1, 28000000, 4, [(3, 25)])
                view["action_mask"]["hand_slots"][1] = bank >= 4
                view["entities"] = [anchors.unit(seat, True, 70, "Musketeer", 3500, 18500, 850)]
                views.append(view)
            first, second = anchors.S1CppAnchorTests.observe(self, "master", seat, *views)
            self.assertEqual(first["kind"], "wait")
            self.assertEqual(second["hand_slot"], 1)


if __name__ == "__main__":
    unittest.main()
