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
from tests.test_s1_cpp_anchors import DOCKER, ROOT, grid_y, placement, point, unit, visible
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

    def test_interrupt_during_a_queued_push_only_if_waiting_loses_time(self):
        cells = [(x, y) for x in range(18) for y in range(15)]
        for seat in (0, 1):
            for mode in ("urgent", "almost_clear", "covered", "reserved", "masked", "two_pending"):
                with self.subTest(seat=seat, mode=mode):
                    frame = visible(seat, elixir=.9 if mode == "reserved" else 3.2)
                    frame.update(tick=1705, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    frame["entities"] = [unit(seat, False, 30, "HogRider", 3500, 16400, 2700)]
                    requested = 1685 if mode == "almost_clear" else 1700
                    covered = mode == "covered"
                    first = {"requested_tick": requested, "expected_execution_tick": requested + 21,
                             "status": "queued",
                             "action": {"owner": seat, "kind": "play_card", "hand_slot": 0,
                                        "target_grid": [3, grid_y(seat, 10)] if covered else [14, grid_y(seat, 14)],
                                        "card_id": 26000000 if covered else 26000021}}
                    frame["pending_actions"] = [first]
                    frame["action_mask"]["reasons"]["reserved_elixir"] = 3. if covered else 4.
                    if mode == "two_pending":
                        other = copy.deepcopy(first)
                        other["action"].update(hand_slot=2, card_id=26000010)
                        other.update(requested_tick=1695, expected_execution_tick=1716)
                        frame["pending_actions"].insert(0, other)
                        frame["action_mask"]["reasons"]["reserved_elixir"] += 1.
                    if mode != "masked":
                        placement(frame, seat, 1, 27000000, 3, cells)
                    if mode != "two_pending":
                        placement(frame, seat, 2, 26000010, 1, cells)
                    placement(frame, seat, 3, 28000011, 2, cells)
                    play = self.observe(seat, frame)
                    if mode == "urgent":
                        self.assertEqual(play["hand_slot"], 1)
                        self.assertLess(play["target_grid"][0], 9)
                    elif mode == "masked":
                        self.assertNotEqual(play.get("hand_slot"), 1)
                    else:
                        self.assertEqual(play, {"kind": "wait"})

    def test_simultaneous_attacks_protect_the_crown_at_risk(self):
        # A single cheap distraction can go to either lane. The right
        # attacker threatens more damage, the left can take a crown.
        for seat in (0, 1):
            for hp in (1000, 4858):
                with self.subTest(seat=seat, hp=hp):
                    frame = visible(seat, elixir=4.)
                    frame.update(tick=3370, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=2, remaining_ms=11500, elapsed_ms=168500)
                    for tower in frame["towers"]:
                        if tower["owner"] == seat and tower["tower_kind"] == "princess_left":
                            tower["hitpoints"] = hp
                    frame["entities"] = [unit(seat, False, 30, "Knight", 3500, 8900, 1100),
                                         unit(seat, False, 31, "Pekka", 14500, 12200, 2650)]
                    placement(frame, seat, 0, 26000010, 1, [(x, y) for x in (3, 14) for y in (8, 10, 12)])
                    play = self.observe(seat, frame)
                    self.assertEqual(play["target_grid"][0], 3 if hp == 1000 else 14)

    def test_committed_spells_prevent_duplicate_interception(self):
        cells = [(x, y) for x in range(18) for y in range(15)]
        for seat in (0, 1):
            for name in ("Poison", "Earthquake", "Tornado", "FireballSpell"):
                for covered in (False, True):
                    with self.subTest(seat=seat, effect=name, covered=covered):
                        frame = visible(seat, elixir=4.)
                        frame.update(tick=1705, phase="normal", events=[])
                        frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                        if name == "FireballSpell":
                            runner = unit(seat, False, 30, "HogRider", 3500, 12100, 1050)
                            spell = unit(seat, True, 32, name, 7062, 5290, None)
                            spell["entity_kind"] = "projectile"
                            if covered:
                                spell["visible_aim"] = point(seat, 3500, 9500)
                        else:
                            runner = unit(seat, False, 30, "HogRider", 3500, 13700, 650)
                            spell = unit(seat, True, 32, name, 3500 if covered else 14500, 9500, None)
                            spell["entity_kind"] = "area"
                        frame["entities"] = [runner, spell]
                        placement(frame, seat, 1, 26000000, 3, cells)
                        play = self.observe(seat, frame)
                        if covered:
                            self.assertEqual(play, {"kind": "wait"})
                        else:
                            self.assertEqual(play["hand_slot"], 1)

    def test_lightning_prices_the_surviving_support_troop(self):
        for seat in (0, 1):
            for support in (False, True):
                with self.subTest(seat=seat, support=support):
                    frame = visible(seat, elixir=6.)
                    frame.update(tick=1705, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    frame["entities"] = [unit(seat, False, 30, "HogRider", 3500, 12500, 900)]
                    if support:
                        frame["entities"].append(unit(seat, False, 31, "Musketeer", 4500, 13700, 1000))
                    placement(frame, seat, 0, 28000007, 6, [(x, y) for x in range(18) for y in range(32)])
                    placement(frame, seat, 1, 26000010, 1, [(x, y) for x in range(18) for y in range(15)])
                    play = self.observe(seat, frame)
                    self.assertEqual(play.get("hand_slot") == 0, support)

    def test_unit_damage_changes_reload_estimates_in_both_seats(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for guarded, loss, slot in [
                (False, 0, None), (False, 172, None), (False, 173, 2),
                (True, 0, 1), (True, 1344, 1), (True, 1345, None),
            ]:
                with self.subTest(seat=seat, guarded=guarded, loss=loss):
                    frame = visible(seat, elixir=4.)
                    frame.update(tick=1705, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    enemy = unit(seat, False, 30, "Pekka", 3500, 12600 if guarded else 9150,
                                 1650 if guarded else 450)
                    enemy["max_hitpoints"] = 5100
                    frame["entities"] = [enemy]
                    if guarded:
                        guard = unit(seat, True, 31, "Knight", 3500, 10900, 500)
                        guard["max_hitpoints"] = 2822
                        frame["entities"].append(guard)
                    previous = copy.deepcopy(frame)
                    previous["tick"] -= 5
                    previous["action_mask"]["reasons"]["effective_elixir"] = 0.
                    previous["entities"][-1]["hitpoints"] += loss
                    for index, card, cost in ((0, 26000025, 3), (1, 26000010, 1), (2, 28000011, 2)):
                        placement(frame, seat, index, card, cost, [(x, y) for x in range(18) for y in range(4, 15)])
                    # A recent tower shot delays the next bolt. A recent
                    # hit on the Knight instead gives him time to finish.
                    last = S1CppAnchorTests.observe(self, "expert", seat, previous, frame)[-1]
                    if slot is None:
                        self.assertEqual(last, {"kind": "wait"})
                    else:
                        self.assertEqual(last["hand_slot"], slot)

    def test_barbarian_roll_and_rage_consider_the_surviving_wave(self):
        for seat in (0, 1):
            for name, hp, y, slot, row in [
                ("Knight", 1600, 12600, 1, 8),
                ("Knight", 1600, 11000, 1, 6),
                ("HogRider", 2350, 23000, 1, 24),
                ("HogRider", 950, 23000, None, None),
            ]:
                with self.subTest(seat=seat, name=name, hp=hp, y=y):
                    frame = visible(seat, elixir=4.)
                    frame.update(tick=1705, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    attacking = name == "HogRider"
                    frame["entities"] = [unit(seat, attacking, 30, name, 3500, y, hp)]
                    if attacking:
                        # The acceleration only helps if the runner lives
                        # long enough to attack again after the spell lands.
                        placement(frame, seat, 1, 28000002, 2,
                                  [(x, y) for x in range(18) for y in range(32)])
                    else:
                        # Roll into the melee, with a body at the far end.
                        for index, card, cost in ((0, 26000025, 3), (1, 28000015, 2), (2, 26000014, 4)):
                            placement(frame, seat, index, card, cost,
                                      [(x, y) for x in range(18) for y in range(1, 15)])
                    action = self.observe(seat, frame)
                    if slot is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], slot)
                        self.assertEqual(action["target_grid"], [3, grid_y(seat, row)])

    def test_healing_only_saves_the_guard_inside_the_visible_area(self):
        for seat in (0, 1):
            for x in (None, 3500, 14500):
                with self.subTest(seat=seat, x=x):
                    frame = visible(seat, elixir=4.)
                    frame.update(tick=1705, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                    guard = unit(seat, True, 31, "Knight", 3500, 9100, 350)
                    guard["max_hitpoints"] = 2822
                    frame["entities"] = [unit(seat, False, 30, "Knight", 3500, 11000, 1600), guard]
                    if x is not None:
                        area = unit(seat, True, 32, "HealSpirit", x, 9100, None)
                        area["entity_kind"] = "area"
                        frame["entities"].append(area)
                    for index, card, cost in ((0, 26000025, 3), (1, 26000010, 1), (2, 26000014, 4)):
                        placement(frame, seat, index, card, cost,
                                  [(x, y) for x in range(18) for y in range(1, 15)])
                    action = self.observe(seat, frame)
                    if x == 3500:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], 1)

    def test_tower_damage_reveals_a_melee_reload_in_both_seats(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for king in (True, False):
                for hit in (0, 1345, 173):
                    with self.subTest(seat=seat, king=king, hit=hit):
                        view = visible(seat, elixir=4.)
                        view.update(phase="normal", tick=1705, events=[])
                        view["time"].update(elixir_multiplier=1, remaining_ms=94750, elapsed_ms=85250)
                        if king:
                            view["players"][1 - seat]["crowns"] = 1
                        target = "king" if king else "princess_left"
                        for t in view["towers"]:
                            if t["owner"] != seat:
                                continue
                            if king and t["tower_kind"] == "princess_left":
                                t.update(active=False, hitpoints=0)
                            if t["tower_kind"] == target:
                                t["hitpoints"] = 1050
                        x, y = (9000, 6300) if king else (3500, 9400)
                        view["entities"] = [unit(seat, False, 32, "Pekka", x, y, 700)]
                        old = copy.deepcopy(view)
                        old["tick"] -= 5
                        old["action_mask"]["reasons"]["effective_elixir"] = 0.
                        for t in old["towers"]:
                            if t["owner"] == seat and t["tower_kind"] == target:
                                t["hitpoints"] += hit
                        cells = [(x, y) for x in range(18) for y in range(4, 15)]
                        for slot, card, cost in ((0, 26000025, 3), (1, 26000010, 1), (2, 28000011, 2)):
                            placement(view, seat, slot, card, cost, cells)
                        last = S1CppAnchorTests.observe(self, "expert", seat, old, view)[-1]
                        # Only a matching hit buys time for a delayed interrupt.
                        if hit == 1345:
                            self.assertEqual(last["hand_slot"], 2)
                        else:
                            self.assertEqual(last, {"kind": "wait"})

    def test_incoming_barrel_uses_flight_time_and_existing_roll_in_either_lane(self):
        # The public flight has no target yet. Mirror the bearing, the
        # remaining distance and a separate friendly spell already in flight.
        cells = [(x, y) for x in range(18) for y in range(15)]
        for seat in (0, 1):
            for direction in (-1, 1):
                for frame, cover in ((1, 0), (7, 0), (7, 1), (7, -1)):
                    with self.subTest(seat=seat, direction=direction, frame=frame, cover=cover):
                        view = visible(seat, elixir=4.)
                        view.update(phase="normal", tick=1000 + (frame - 1) * 5, events=[])
                        view["time"].update(elixir_multiplier=1, remaining_ms=130000, elapsed_ms=50000)
                        barrel = unit(seat, False, 74, "GoblinBarrelSpell",
                                      9000 + direction * 474 * frame, 29000 - 1940 * frame, None)
                        barrel["entity_kind"] = "projectile"
                        view["entities"] = [barrel]
                        if cover:
                            rolling = unit(seat, True, 72, "LogProjectile",
                                           9000 + direction * cover * 5500, 300, None)
                            rolling["entity_kind"] = "projectile"
                            view["entities"].append(rolling)
                        placement(view, seat, 0, 28000015, 2, cells)
                        action = self.observe(seat, view)
                        if frame == 1 or cover == 1:
                            self.assertEqual(action, {"kind": "wait"})
                        else:
                            self.assertEqual(action["hand_slot"], 0)
                            x, y = action["target_grid"]
                            self.assertLessEqual(abs(x - (3 if direction < 0 else 14)), 1)
                            self.assertLess(grid_y(seat, y), 6)

    def test_defer_for_visible_unaffordable_answer_only_with_time_to_spare(self):
        cells = [(x, y) for x in (1, 3, 4, 5, 6, 7, 8, 9, 12, 14, 16)
                 for y in (4, 6, 7, 8, 9, 10, 11, 12, 13, 14)]
        for seat in (0, 1):
            for cash, height, slot in ((3.4, 14300, 0), (3.85, 14300, None),
                                       (3.85, 12500, 0), (4., 14300, 1)):
                with self.subTest(seat=seat, elixir=cash, height=height):
                    view = visible(seat, elixir=cash)
                    view.update(tick=1865, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=86750, elapsed_ms=93250)
                    view["entities"] = [unit(seat, False, 30, "HogRider", 3500, height, 2711)]
                    placement(view, seat, 0, 26000000, 3, cells)
                    placement(view, seat, 1, 26000018, 4, cells if cash >= 4. else [])
                    view["action_mask"]["hand_slots"][1] = cash >= 4.
                    action = self.observe(seat, view)
                    if slot is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], slot)

    def test_escort_uses_observed_progress_and_releases_the_hand_on_attack(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        cells = [(x, y) for x in (3, 14) for y in range(3, 15)]
        for seat in (0, 1):
            for mode in ("ready", "stalled", "low", "other_lane", "masked"):
                with self.subTest(seat=seat, mode=mode):
                    first = visible(seat, elixir=9.75)
                    first.update(tick=745, phase="normal", events=[])
                    first["time"].update(elixir_multiplier=1, remaining_ms=142750, elapsed_ms=37250)
                    placement(first, seat, 0, 26000003, 5, cells)
                    placement(first, seat, 1, 26000014, 4, cells)
                    start = copy.deepcopy(first)
                    start["tick"] = 765
                    start["time"].update(remaining_ms=141750, elapsed_ms=38250)
                    start["action_mask"]["reasons"]["effective_elixir"] = 5.1
                    start["action_mask"]["hand_slots"][0] = False
                    x = 14 if seat else 3
                    start["entities"] = [unit(seat, True, 35, "Giant", x * 1000 + 500, 10500, 3100)]
                    now = copy.deepcopy(start)
                    now["tick"] = 885
                    now["time"].update(remaining_ms=135750, elapsed_ms=44250)
                    now["action_mask"]["reasons"]["effective_elixir"] = 6.25 if mode == "low" else 7.25
                    now["action_mask"]["hand_slots"][1] = mode != "masked"
                    height = 10900 if mode == "stalled" else 14500
                    now["entities"] = [unit(seat, True, 35, "Giant", x * 1000 + 500, height, 3100)]
                    if mode == "other_lane":
                        now["entities"].append(unit(seat, False, 29, "HogRider", 17500 - x * 1000, 12500, 2400))
                    a, b, c = S1CppAnchorTests.observe(self, "expert", seat, first, start, now)
                    self.assertEqual(a["hand_slot"], 0)
                    self.assertEqual(a["target_grid"], [x, grid_y(seat, 10)])
                    self.assertEqual(b, {"kind": "wait"})
                    if mode in ("ready", "other_lane"):
                        self.assertEqual(c["hand_slot"], 1)
                        self.assertEqual(c["target_grid"][0], x if mode == "ready" else 17 - x)
                    else:
                        self.assertEqual(c, {"kind": "wait"})

    def test_overtime_checks_pulls_and_alternative_defenders_in_rotation(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for backup, available in ((False, True), (False, False), (True, True), (True, False)):
                with self.subTest(seat=seat, backup=backup, available=available):
                    view = visible(seat, elixir=5., enemy_left_hp=500)
                    view.update(tick=4500, phase="overtime", events=[])
                    view["time"].update(elixir_multiplier=2, remaining_ms=75000, elapsed_ms=225000)
                    for tower in view["towers"]:
                        if tower["owner"] == seat and tower["tower_kind"] == "princess_right":
                            tower["hitpoints"] = 600
                    old = copy.deepcopy(view)
                    old["tick"] -= 350 if backup else 200
                    old["action_mask"]["reasons"]["effective_elixir"] = 0.
                    cards = [27000000, 26000010, 26000030, 28000008, 28000011]
                    if not available:
                        cards = cards[1:] + cards[:1]
                    if backup:
                        # Skeletons are always available. If the Knight
                        # can also return, the left runner may miss the
                        # winning hit. Cover the right lane instead.
                        cards = [26000010, 26000000, 28000000, 28000001,
                                 26000021, 28000011, 28000008, 26000030]
                        if not available:
                            cards[1], cards[4] = cards[4], cards[1]
                    for i, card in enumerate(cards):
                        old["events"].append(dict(
                            owner=1 - seat, event_type="action_executed", card_id=card,
                            tick=old["tick"] - (200 if backup else 100) + i * 20, data={"native_event_id": str(i)},
                        ))
                    view["events"] = old["events"]
                    view["entities"] = [
                        unit(seat, True, 30, "HogRider", 3500, 17300 if backup else 16000,
                             800 if backup else 2400),
                        unit(seat, False, 31, "HogRider", 14500, 13200 if backup else 14000, 2410),
                    ]
                    placement(view, seat, 0, 27000000, 3, [(10, 10), (9, 9), (12, 10)])
                    placement(view, seat, 2, 26000014, 4, [(5, 8), (3, 14), (14, 14), (12, 8)])
                    placement(view, seat, 3, 28000000, 4, [(3, 23), (3, 24), (3, 25)])
                    action = S1CppAnchorTests.observe(self, "expert", seat, old, view)[-1]
                    if available:
                        self.assertEqual(action["hand_slot"], 0)
                        self.assertGreater(action["target_grid"][0], 8)
                    else:
                        self.assertEqual(action, {"kind": "wait"})

    def test_musketeer_shot_committed_to_the_farther_target(self):
        cells = [(x, y) for x in range(1, 10) for y in range(5, 15)]
        for seat in (0, 1):
            for x, allied in ((3500, True), (4860, True), (4860, False)):
                with self.subTest(seat=seat, x=x, allied=allied):
                    view = visible(seat, elixir=5.)
                    view.update(tick=1260, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=117000, elapsed_ms=63000)
                    shot = unit(seat, allied, 33, "MusketeerProjectile", x, 9600, None)
                    shot["entity_kind"] = "projectile"
                    view["entities"] = [
                        unit(seat, False, 33, "HogRider", 3500, 11200, 500),
                        unit(seat, False, 34, "Giant", 6900, 12600, 185),
                        unit(seat, True, 38, "Musketeer", 3500, 7600, 500),
                        shot,
                    ]
                    placement(view, seat, 0, 27000000, 3, cells)
                    placement(view, seat, 1, 26000010, 1, cells)
                    placement(view, seat, 2, 26000014, 4, cells)
                    placement(view, seat, 3, 28000011, 2, cells)
                    action = self.observe(seat, view)
                    # If the shot was spent on the Giant, the Hog needs
                    # help. An opposing projectile cannot spend our shot.
                    if allied and x == 4860:
                        self.assertEqual(action["hand_slot"], 1)
                        self.assertEqual(action["target_grid"][0], 3)
                    else:
                        self.assertEqual(action, {"kind": "wait"})

    def test_tower_projectile_bearing_changes_which_runner_needs_help(self):
        cells = [(x, y) for x in range(1, 10) for y in range(5, 15)]
        for seat in (0, 1):
            for x in (3500, 5300):
                with self.subTest(seat=seat, projectile_x=x):
                    view = visible(seat, elixir=5.)
                    view.update(tick=1260, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=117000, elapsed_ms=63000)
                    # An allied projectile can share an entity number with
                    # an opposing character. Its owner is part of the key.
                    shot = unit(seat, True, 33, "TowerPrincessProjectile", x, 9150, None)
                    shot["entity_kind"] = "projectile"
                    view["entities"] = [
                        unit(seat, False, 33, "HogRider", 3500, 11800, 425),
                        unit(seat, False, 34, "Giant", 6900, 12600, 185),
                        shot,
                    ]
                    placement(view, seat, 0, 27000000, 3, cells)
                    placement(view, seat, 1, 26000010, 1, cells)
                    placement(view, seat, 2, 26000014, 4, cells)
                    placement(view, seat, 3, 28000011, 2, cells)
                    play = self.observe(seat, view)
                    if x == 3500:
                        self.assertEqual(play, {"kind": "wait"})
                    else:
                        self.assertEqual(play["hand_slot"], 3)
                        self.assertLess(play["target_grid"][0], 9)

    def test_tornado_can_draw_a_melee_attacker_but_skip_a_fading_swarm(self):
        cells = [(x, y) for x in range(18) for y in range(32)]
        for seat in (0, 1):
            for name, hp in (("AngryBarbarian", 1278), ("Bat", 130)):
                with self.subTest(seat=seat, unit=name):
                    view = visible(seat, elixir=4.)
                    view.update(tick=1260, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=117000, elapsed_ms=63000)
                    view["entities"] = [unit(seat, False, 33, name, 3500, 8700, hp)]
                    placement(view, seat, 0, 28000012, 3, cells)
                    play = self.observe(seat, view)
                    if name == "Bat":
                        self.assertEqual(play, {"kind": "wait"})
                    else:
                        self.assertEqual(play["target_grid"], [8, grid_y(seat, 7)])

    def test_use_recoil_and_charge_evidence_only_for_the_same_runner(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        cells = [(x, y) for x in range(1, 10) for y in range(5, 15)]
        for seat in (0, 1):
            for name, hp, travel in (("ZapMachine", 2150, -625), ("DarkPrinceHero_Mount", 1300, 600)):
                for mode in ("motion", "still", "stale", "different"):
                    with self.subTest(seat=seat, name=name, mode=mode):
                        view = visible(seat, elixir=5.)
                        view.update(tick=1260, phase="normal", events=[])
                        view["time"].update(elixir_multiplier=1, remaining_ms=117000, elapsed_ms=63000)
                        view["entities"] = [unit(seat, False, 33, name, 3500, 11500, hp)]
                        previous = copy.deepcopy(view)
                        previous["tick"] -= 10 if mode == "stale" else 5
                        previous["action_mask"]["reasons"]["effective_elixir"] = 0.
                        prior = 11500 if mode == "still" else 11500 + travel
                        previous["entities"] = [unit(seat, False, 34 if mode == "different" else 33,
                                                     name, 3500, prior, hp)]
                        for index, card, cost in ((0, 27000000, 3), (1, 26000010, 1),
                                                  (2, 26000014, 4), (3, 28000011, 2)):
                            placement(view, seat, index, card, cost, cells)
                        action = S1CppAnchorTests.observe(self, "expert", seat, previous, view)[-1]
                        self.assertEqual(action["hand_slot"], 1 if mode == "motion" else 0)

    def test_check_neighboring_intercepts_against_the_mask(self):
        for seat in (0, 1):
            for blocked in (False, True):
                with self.subTest(seat=seat, blocked=blocked):
                    view = visible(seat, elixir=4.)
                    view.update(tick=1780, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=91000, elapsed_ms=89000)
                    view["entities"] = [unit(seat, False, 33, "Giant", 3500, 14400, 2450)]
                    cells = [(x, y) for x in range(1, 10) for y in range(5, 15)
                             if not blocked or (x, y) != (3, 11)]
                    placement(view, seat, 0, 27000000, 3, cells)
                    placement(view, seat, 1, 26000010, 1, cells)
                    placement(view, seat, 2, 26000014, 4, cells)
                    result = self.observe(seat, view)
                    self.assertEqual(result["hand_slot"], 1)
                    self.assertEqual(result["target_grid"], [3, grid_y(seat, 12 if blocked else 11)])

    def test_follow_runner_bearing_only_on_consecutive_views(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        cells = [(x, y) for x in range(1, 10) for y in range(5, 15)]
        for seat in (0, 1):
            for lateral, gap in ((False, 5), (True, 5), (True, 10)):
                with self.subTest(seat=seat, lateral=lateral, gap=gap):
                    view = visible(seat, elixir=5.)
                    view.update(tick=1260, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=117000, elapsed_ms=63000)
                    lure = unit(seat, True, 34, "Cannon", 7500, 9500, 870)
                    lure["entity_kind"] = "building"
                    view["entities"] = [unit(seat, False, 33, "HogRider", 3500, 9900, 1250), lure]
                    previous = copy.deepcopy(view)
                    previous["tick"] -= gap
                    previous["action_mask"]["reasons"]["effective_elixir"] = 0.
                    last = (3100, 10050) if lateral else (3500, 10350)
                    previous["entities"][0]["position"] = point(seat, *last)
                    for index, card, cost in ((0, 26000000, 3), (1, 26000010, 1),
                                              (2, 26000014, 4), (3, 28000011, 2)):
                        placement(view, seat, index, card, cost, cells)
                    action = S1CppAnchorTests.observe(self, "expert", seat, previous, view)[-1]
                    # A runner already turning into the cannon needs no
                    # distraction. A stale observation cannot establish it.
                    if lateral and gap == 5:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], 1)

    def test_pull_depends_on_an_available_follow_up(self):
        # Against a supported tank, a central pull can buy the time needed
        # for a cheap distraction. Remove that slot and reprice the opener.
        cells = [(x, y) for x in (*range(2, 10), 14) for y in (4, 6, *range(8, 15))]
        for seat in (0, 1):
            for name, hp, row, alternative in [
                ("Giant", 5930, 9, 3),
                ("HogRider", 2711, 10, 2),
            ]:
                with self.subTest(seat=seat, attacker=name):
                    view = visible(seat, elixir=4.)
                    view.update(tick=2260, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=67000, elapsed_ms=113000)
                    view["entities"] = [
                        unit(seat, False, 33, name, 3500, 14200, hp),
                        unit(seat, False, 34, "Musketeer", 3800, 16400, 940),
                    ]
                    placement(view, seat, 0, 27000000, 3, cells)
                    placement(view, seat, 2, 26000014, 4, cells)
                    placement(view, seat, 3, 28000000, 4, cells)
                    self.assertEqual(self.observe(seat, view)["hand_slot"], alternative)
                    placement(view, seat, 1, 26000010, 1, cells)
                    pull = self.observe(seat, view)
                    self.assertEqual(pull["hand_slot"], 0)
                    self.assertEqual(pull["target_grid"][1], grid_y(seat, row))

    def test_distinguish_carriers_ranged_children_and_death_spawns(self):
        for seat in (0, 1):
            for name, hp, y, slot in [
                ("DarkPrinceHero_Mount", 2167, 14100, 0),
                ("RascalGirl", 417, 12750, None),
                ("ElectroWizard", 1100, 12200, 1),
                ("LavaHound", 1000, 9200, 2),
                # The death blast now reaches the tower unless the
                # fragments are pulled away by the cannon.
                ("Golem", 400, 10700, 0),
                ("Golem", 600, 10700, 0),
            ]:
                with self.subTest(seat=seat, name=name):
                    frame = visible(seat, elixir=6.)
                    frame.update(tick=185, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=170750, elapsed_ms=9250)
                    frame["entities"] = [unit(seat, False, 33, name, 3500, y, hp)]
                    placement(frame, seat, 0, 27000000, 3, [(7, 10), (8, 9), (5, 10)])
                    placement(frame, seat, 1, 26000025, 3, [(4, 12), (3, 14), (14, 14), (8, 10)])
                    placement(frame, seat, 2, 26000014, 4, [(5, 8), (3, 14), (14, 14)])
                    action = self.observe(seat, frame)
                    if slot is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], slot)
                        self.assertLess(action["target_grid"][0], 9)
                        if name == "Golem":
                            self.assertEqual(action["target_grid"], [5, grid_y(seat, 10)])

    def test_price_a_bridge_push_against_a_possible_returning_runner(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for mode in ("ready", "spent", "funded"):
                with self.subTest(seat=seat, mode=mode):
                    first = visible(seat, elixir=.1)
                    first.update(tick=180, phase="normal", events=[])
                    first["time"].update(elixir_multiplier=1, remaining_ms=171000, elapsed_ms=9000)
                    cards = [26000021, 26000010, 26000030, 28000008, 28000011]
                    if mode == "spent":
                        cards = cards[1:] + cards[:1]
                    for index, card in enumerate(cards):
                        first["events"].append(dict(
                            owner=1 - seat, event_type="action_executed", card_id=card,
                            tick=45 + 25 * index, data={"native_event_id": f"foe.{index}"},
                        ))
                    view = copy.deepcopy(first)
                    view["tick"] = 600
                    view["time"].update(remaining_ms=150000, elapsed_ms=30000)
                    view["action_mask"]["reasons"]["effective_elixir"] = 7.5 if mode == "funded" else 6.5
                    hand = [26000003, 26000021, 26000014, 26000018]
                    view["players"][seat]["deck"] = hand + [26000010, 26000030, 28000000, 28000011]
                    for slot, card in enumerate(hand):
                        placement(view, seat, slot, card, 5 if slot == 0 else 4,
                                  [(x, y) for x in (1, 3, 14, 16) for y in (8, 11, 14)])
                    action = S1CppAnchorTests.observe(self, "expert", seat, first, view)[-1]
                    if mode == "ready":
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], 1)
                        self.assertEqual(action["target_grid"][1], grid_y(seat, 14))

    def test_precontact_uses_same_advancing_body_and_can_delay_a_pull(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for mode in ("moving", "spare_time", "full", "retreat", "replaced", "gap"):
                with self.subTest(seat=seat, mode=mode):
                    y = 17500 if mode in ("spare_time", "full") else 16500
                    first = visible(seat, elixir=10. if mode == "full" else 6.5)
                    first.update(tick=180, phase="normal", events=[])
                    first["time"].update(elixir_multiplier=1, remaining_ms=171000, elapsed_ms=9000)
                    prior = y - 600 if mode == "retreat" else y + 600
                    first["entities"] = [unit(seat, False, 33, "HogRider", 3500, prior, 2711)]
                    view = copy.deepcopy(first)
                    view["tick"] += 10 if mode == "gap" else 5
                    uid = 34 if mode == "replaced" else 33
                    view["entities"] = [unit(seat, False, uid, "HogRider", 3500, y, 2711)]
                    placement(view, seat, 0, 27000000, 3, [(7, 10), (8, 9), (5, 10)])
                    placement(view, seat, 2, 26000014, 4, [(5, 8), (3, 14), (14, 14)])
                    action = S1CppAnchorTests.observe(self, "expert", seat, first, view)[-1]
                    if mode in ("moving", "full"):
                        self.assertEqual(action["hand_slot"], 0)
                    else:
                        self.assertEqual(action, {"kind": "wait"})

    def test_reinforce_or_split_only_after_pricing_the_home_lane(self):
        for seat in (0, 1):
            for mode, slot in (("support", 3), ("surviving", 3), ("hold", None), ("split", 1),
                               ("recover", 2), ("divert", 1),
                               ("escort", 2), ("defend", 0), ("save", None)):
                with self.subTest(seat=seat, mode=mode):
                    frame = visible(seat, elixir=5. if mode in ("save", "hold") else 8.)
                    frame.update(tick=850, phase="normal", events=[])
                    frame["time"].update(elixir_multiplier=1, remaining_ms=137500, elapsed_ms=42500)
                    # A dying front line can no longer shield the Musketeer.
                    # With reserve elixir a lone runner can still split.
                    # Check the same full towers again with a stronger screen.
                    defender = "Knight" if mode in ("hold", "split", "escort", "recover", "divert") else "Musketeer"
                    if mode == "split":
                        for tower in frame["towers"]:
                            if tower["owner"] != seat and tower["tower_kind"] == "princess_right":
                                tower["hitpoints"] = 2400
                    health = {"support": 1000, "escort": 2600, "hold": 700, "divert": 700}.get(mode, 1200)
                    frame["entities"] = [
                        unit(seat, True, 30, "Giant", 3500, 17500, health),
                        unit(seat, False, 31, defender, 3500, 23500, 700),
                    ]
                    if mode == "defend":
                        frame["entities"].append(unit(seat, False, 36, "HogRider", 14500, 13200, 2500))
                    placement(frame, seat, 0, 27000000, 3, [(10, 10), (9, 9), (12, 10)])
                    placement(frame, seat, 1, 26000021, 4, [(16, 14), (1, 14)])
                    placement(frame, seat, 2, 26000014, 4, [(5, 8), (3, 14), (14, 14), (12, 8)])
                    placement(frame, seat, 3, 28000000, 4, [(3, 23), (3, 24), (3, 25)])
                    action = self.observe(seat, frame)
                    if slot is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], slot)
                        self.assertEqual(action["target_grid"][0] < 9, mode in ("support", "surviving", "escort", "recover"))

    def test_compare_interception_and_wait_in_both_seats(self):
        # All hand slots and deployment masks here are synthetic. The Sparky
        # approach is based on the public 9 s bridge position in #169/#180.
        for seat in (0, 1):
            for name, hp, y, guarded, slot in [
                ("HogRider", 130, 12000, False, None),
                ("HogRider", 2711, 14000, False, 0),
                ("Knight", 2400, 13300, False, 1),
                ("Knight", 2400, 13300, True, None),
                ("ZapMachine", 2319, 16621, False, 1),
                ("ZapMachine", 2319, 16621, True, None),
            ]:
                with self.subTest(seat=seat, attacker=name, hp=hp, guarded=guarded):
                    view = visible(seat, elixir=6.)
                    view.update(tick=185, phase="normal", events=[])
                    view["time"].update(elixir_multiplier=1, remaining_ms=170750, elapsed_ms=9250)
                    view["entities"] = [unit(seat, False, 33, name, 3500, y, hp)]
                    if guarded:
                        view["entities"].append(unit(seat, True, 35, "Pekka", 3500, 12500, 4650))
                    placement(view, seat, 0, 27000000, 3, [(7, 10), (8, 9), (5, 10)])
                    placement(view, seat, 1, 26000010, 1, [(4, 12), (3, 14), (14, 14), (8, 10)])
                    placement(view, seat, 2, 26000014, 4, [(5, 8), (3, 14), (14, 14)])
                    action = self.observe(seat, view)
                    if slot is None:
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["hand_slot"], slot)
                        self.assertLess(action["target_grid"][0], 9)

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

    def test_support_advancing_defenders_only_after_contact_breaks(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            first = visible(seat, elixir=7.)
            first.update(tick=10, phase="normal", events=[])
            first["time"].update(elixir_multiplier=1, remaining_ms=179500, elapsed_ms=500)
            first["entities"] = [unit(seat, True, 41, "Knight", 3500, 14400, 1900)]
            second = copy.deepcopy(first)
            second["tick"] = 15
            second["entities"][0] = unit(seat, True, 41, "Knight", 3500, 14700, 1900)
            placement(second, seat, 1, 26000014, 4, [(3, 12)])
            for mode in ("advancing", "engaged", "stationary", "replaced", "reserved"):
                frame = copy.deepcopy(second)
                if mode == "engaged":
                    frame["entities"].append(unit(seat, False, 42, "Knight", 3500, 16200, 2000))
                if mode == "stationary":
                    frame["entities"][0] = first["entities"][0]
                if mode == "replaced":
                    frame["entities"][0]["entity_id"] = 88
                if mode == "reserved":
                    frame["action_mask"]["reasons"]["effective_elixir"] = 4.
                actions = S1CppAnchorTests.observe(self, "expert", seat, first, frame)
                expected = {"kind": "play_card", "hand_slot": 1, "target_grid": [3, grid_y(seat, 12)]}
                self.assertEqual(actions[-1], expected if mode == "advancing" else {"kind": "wait"}, mode)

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

    def test_runner_after_a_preview_requires_actual_draw_and_safe_lane(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            first = visible(seat, elixir=8.)
            first.update(tick=245, phase="normal", events=[])
            first["time"].update(elixir_multiplier=1, remaining_ms=167750, elapsed_ms=12250)
            first["players"][seat]["next_card"] = 26000021
            x, outer = (14, 16) if seat else (3, 1)
            placement(first, seat, 2, 26000038, 2, [(x, 14)])
            second = copy.deepcopy(first)
            second["tick"] = 275
            second["players"][seat]["next_card"] = 26000014
            second["action_mask"]["reasons"]["effective_elixir"] = 6.
            placement(second, seat, 2, 26000021, 4, [(outer, 14)])
            for mode in ("drawn", "reserved", "masked", "threat", "another"):
                frame = copy.deepcopy(second)
                if mode == "reserved":
                    frame["action_mask"]["reasons"]["effective_elixir"] = 3.5
                if mode == "masked":
                    placement(frame, seat, 2, 26000021, 4, [(outer, 11)])
                if mode == "threat":
                    frame["entities"] = [unit(seat, False, 99, "HogRider", 3500, 14700, 2400)]
                if mode == "another":
                    placement(frame, seat, 2, 26000014, 4, [(outer, 14)])
                actions = S1CppAnchorTests.observe(self, "expert", seat, first, frame)
                self.assertEqual(actions[0], {"kind": "play_card", "hand_slot": 2,
                                              "target_grid": [x, grid_y(seat, 14)]})
                expected = {"kind": "play_card", "hand_slot": 2,
                            "target_grid": [outer, grid_y(seat, 14)]}
                self.assertEqual(actions[1], expected if mode == "drawn" else {"kind": "wait"}, mode)

    def test_existing_attack_joins_an_open_flank_only_under_cover(self):
        for seat in (0, 1):
            col = 14 if seat else 3
            src = visible(seat, elixir=9.)
            src.update(tick=1200, phase="normal", events=[])
            src["time"].update(elixir_multiplier=1, remaining_ms=120000, elapsed_ms=60000)
            src["towers"] = [t for t in src["towers"] if t["owner"] == seat or
                             t["position"][0] != col * 1000 + 500]
            src["players"][seat]["crowns"] = 1
            src["entities"] = [unit(seat, True, 61, "Knight", col * 1000 + 500, 23700, 2000)]
            placement(src, seat, 0, 26000014, 4, [(col, 14), (col, 20)])
            for mode in ("covered", "exposed", "masked"):
                frame = copy.deepcopy(src)
                if mode == "exposed":
                    frame["entities"].clear()
                if mode == "masked":
                    placement(frame, seat, 0, 26000014, 4, [(col, 14)])
                self.assertEqual(self.observe(seat, frame), {
                    "kind": "play_card", "hand_slot": 0,
                    "target_grid": [col, grid_y(seat, 20 if mode == "covered" else 14)],
                }, mode)

    def test_decoy_crosses_away_from_melee_without_pulling_runners(self):
        for seat in (0, 1):
            for right in (False, True):
                src = visible(seat, elixir=3.)
                src.update(tick=245, phase="normal", events=[])
                src["players"][seat]["deck"] = [26000038, 26000021, 26000010, 26000014, 26000030,
                                                27000000, 28000000, 28000011]
                src["time"].update(elixir_multiplier=1, remaining_ms=167750, elapsed_ms=12250)
                x = 14500 if right else 3500
                col = 8 if right else 9
                src["entities"] = [unit(seat, False, 67, "MiniPekka", x, 15200, 1900)]
                placement(src, seat, 0, 26000038, 2, [(8, 13), (9, 13)])
                for mode in ("approach", "rush", "near", "guarded", "short", "masked"):
                    frame = copy.deepcopy(src)
                    if mode == "rush":
                        frame["entities"][0]["name"] = "HogRider"
                    if mode == "near":
                        frame["entities"][0] = unit(seat, False, 67, "MiniPekka", x, 13000, 1900)
                    if mode == "guarded":
                        frame["entities"].append(unit(seat, True, 88, "Knight", x, 12200, 1600))
                    if mode == "short":
                        frame["action_mask"]["reasons"]["effective_elixir"] = 1.9
                    if mode == "masked":
                        placement(frame, seat, 0, 26000038, 2, [(3, 13)])
                    expected = {"kind": "play_card", "hand_slot": 0, "target_grid": [col, grid_y(seat, 13)]}
                    self.assertEqual(self.observe(seat, frame), expected if mode == "approach" else {"kind": "wait"}, mode)

    def test_ability_competes_with_waiting_and_uses_the_current_mask(self):
        for seat in (0, 1):
            for hero, ability, hp, cost, enemy, enemy_hp, row in (
                ("KnightHero", "Knight_hero_Ability", 2822, 2, "Pekka", 5400, 11000),
                ("MusketeerHero", "Musketeer_hero_Ability", 1153, 3, "Giant", 6000, 13000),
                ("DarkPrinceHero", "DarkPrinceHero_Ability", 1918, 3, "Pekka", 5400, 13000),
            ):
                with self.subTest(seat=seat, hero=hero):
                    view = visible(seat, elixir=3.)
                    view.update(phase="normal", tick=1825, events=[])
                    view["time"].update(remaining_ms=88750, elapsed_ms=91250, elixir_multiplier=1)
                    view["players"][seat]["ability_runtime_states"] = [{
                        "source_entity": 19, "ability_id": ability, "available": True,
                        "elixir_cost": cost, "charges": 1, "attributes": {},
                    }]
                    view["entities"] = [
                        unit(seat, True, 19, hero, 3500, 8000, hp),
                        unit(seat, False, 19, enemy, 3500, row, enemy_hp),
                    ]
                    self.assertEqual(self.observe(seat, view), {"kind": "wait"})
                    view["action_mask"]["ability_sources"] = [19]
                    self.assertEqual(self.observe(seat, view), {
                        "kind": "activate_ability", "source_entity": 19, "ability_id": ability,
                    })
                    view["entities"] = [
                        unit(seat, True, 19, hero, 3500, 10000, hp),
                        unit(seat, False, 19, "Skeleton", 3500, 13000, 80),
                        unit(seat, False, 20, "Skeleton", 3900, 13400, 80),
                    ]
                    self.assertEqual(self.observe(seat, view), {"kind": "wait"})

    def test_knight_shield_cannot_be_relied_on_to_pull_a_runner(self):
        for seat in (0, 1):
            view = visible(seat, elixir=3.)
            view.update(phase="normal", tick=1825, events=[])
            view["time"].update(remaining_ms=88750, elapsed_ms=91250, elixir_multiplier=1)
            view["players"][seat]["ability_runtime_states"] = [{
                "source_entity": 19, "ability_id": "Knight_hero_Ability", "available": True,
                "elixir_cost": 2, "charges": 1, "attributes": {},
            }]
            view["action_mask"]["ability_sources"] = [19]
            view["entities"] = [
                unit(seat, True, 19, "KnightHero", 6000, 10000, 2822),
                unit(seat, False, 20, "HogRider", 3500, 13000, 2711),
            ]
            self.assertEqual(self.observe(seat, view), {"kind": "wait"})
            placement(view, seat, 0, 27000000, 3, [(7, 10), (6, 10), (3, 10)])
            self.assertEqual(self.observe(seat, view)["hand_slot"], 0)

    def test_ability_uses_only_our_source_with_shared_entity_ids(self):
        for seat in (0, 1):
            source = visible(seat, elixir=3.)
            source["players"][seat]["ability_runtime_states"] = [{
                "source_entity": 19, "ability_id": "Knight_hero_Ability", "available": True,
                "elixir_cost": 2., "charges": 1, "attributes": {},
            }]
            source["action_mask"]["ability_sources"] = [19]
            x = 14500 if seat else 3500
            source["entities"] = [unit(seat, False, 19, "Knight", x, 23300, 1600),
                                  unit(seat, True, 19, "KnightHero", x, 7500, 1800)]
            self.assertEqual(self.observe(seat, source), {"kind": "wait"})
            source["entities"][1] = unit(seat, True, 19, "KnightHero", x, 22100, 1800)
            self.assertEqual(self.observe(seat, source), {
                "kind": "activate_ability", "source_entity": 19, "ability_id": "Knight_hero_Ability",
            })

    def test_save_log_if_the_tower_can_finish_the_runner_before_cast(self):
        for seat in (0, 1):
            col = 14 if seat else 3
            source = visible(seat, elixir=2.)
            source.update(tick=240, phase="normal", events=[])
            source["time"].update(elixir_multiplier=1, remaining_ms=168000, elapsed_ms=12000)
            placement(source, seat, 0, 28000011, 2, [(col, 6)])
            for hp in (120, 780):
                runner = unit(seat, False, 45, "HogRider", 1000 * col + 500, 10800, hp)
                runner["max_hitpoints"] = 2711
                source["entities"] = [runner]
                expected = {"kind": "play_card", "hand_slot": 0, "target_grid": [col, grid_y(seat, 6)]}
                self.assertEqual(self.observe(seat, source), expected if hp == 780 else {"kind": "wait"})

    def test_counter_reserve_depends_on_opposing_cycle_and_own_hand(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            col = 16 if seat else 1
            for mode in ("ready", "spent", "funded", "no_counter"):
                first = visible(seat, elixir=0.)
                first.update(tick=185, phase="normal", events=[])
                first["time"].update(elixir_multiplier=1, remaining_ms=170750, elapsed_ms=9250)
                for index, card in enumerate([26000021, 26000030, 26000010, 26000084, 26000013]):
                    if mode == "spent" and index == 4:
                        break
                    first["events"].append(dict(
                        owner=1 - seat, event_type="action_executed", card_id=card,
                        tick=40 + 35 * index, data={"native_event_id": f"foe.{index}"},
                    ))
                turn = visible(seat, elixir=8. if mode == "funded" else 6.5)
                turn.update(tick=565, phase="normal", events=first["events"])
                turn["time"].update(elixir_multiplier=1, remaining_ms=151750, elapsed_ms=28250)
                turn["players"][seat]["deck"] = [26000021, 26000018, 26000000, 26000013, 26000030,
                                                  26000010, 28000000, 28000011]
                placement(turn, seat, 0, 26000021, 4, [(col, 14)])
                if mode != "no_counter":
                    placement(turn, seat, 1, 26000018, 4, [(3, 10)])
                action = S1CppAnchorTests.observe(self, "expert", seat, first, turn)[1]
                play = {"kind": "play_card", "hand_slot": 0, "target_grid": [col, grid_y(seat, 14)]}
                self.assertEqual(action, {"kind": "wait"} if mode == "ready" else play, mode)

    def test_intercept_measured_charge_before_the_tower_is_in_reach(self):
        from tests.test_s1_cpp_anchors import S1CppAnchorTests
        self.binaries = {"expert": self.binary}
        for seat in (0, 1):
            for side in (0, 1):
                x = 14500 if side else 3500
                col = 10 if side else 7
                for mode in ("rush", "walk", "other", "screen", "reserved", "gap"):
                    first = visible(seat, elixir=3.)
                    first.update(tick=320, phase="normal", events=[])
                    first["time"].update(elixir_multiplier=1, remaining_ms=164000, elapsed_ms=16000)
                    first["entities"] = [unit(seat, False, 41, "Ram", x, 15700, 2822)]
                    frame = copy.deepcopy(first)
                    frame["tick"] += 10 if mode == "gap" else 5
                    frame["entities"] = [unit(seat, False, 42 if mode == "other" else 41,
                                              "Ram", x, 15400 if mode == "walk" else 15100, 2822)]
                    if mode == "screen":
                        ally = unit(seat, True, 22, "Tesla", x, 10800, 1620)
                        ally["entity_kind"] = "building"
                        frame["entities"].append(ally)
                    if mode == "reserved":
                        frame["action_mask"]["reasons"]["effective_elixir"] = 2.75
                    placement(frame, seat, 1, 27000000, 3, [(col, 10)])
                    expected = {"kind": "play_card", "hand_slot": 1, "target_grid": [col, grid_y(seat, 10)]}
                    action = S1CppAnchorTests.observe(self, "expert", seat, first, frame)[1]
                    self.assertEqual(action, expected if mode == "rush" else {"kind": "wait"}, mode)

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
