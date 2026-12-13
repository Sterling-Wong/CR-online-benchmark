"""Exercise both S1 candidate anchors with synthetic public wire observations."""

import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from tests.test_protocol import public_view
from workspace.sdk.cr_benchmark import COLS, ROWS, encode_message

ROOT = Path(__file__).resolve().parents[1]
DOCKER = os.environ.get("CR_TEST_DOCKER") == "1"


def grid_y(seat, row):
    return row if seat == 0 else ROWS - 1 - row


def point(seat, x, y):
    return [x, y if seat == 0 else ROWS * 1000 - y]


def visible(seat, *, elixir=8.0, enemy_left_hp=4858):
    source = public_view(seat)
    source["tick"] = 4900
    source["phase"] = "overtime"
    source["time"] = {"remaining_ms": 55000, "elapsed_ms": 245000, "elixir_multiplier": 3}
    source["entities"] = []
    source["players"][seat]["ability_runtime_states"] = []
    source["action_mask"] = dict(
        hand_slots=[False] * 4, ability_sources=[], placement_masks={},
        reasons={"effective_elixir": elixir, "reserved_elixir": 0.0},
    )
    for owner in (0, 1):
        own = owner == seat
        for index, (name, x) in enumerate((("king", 9000), ("princess_left", 3500),
                                           ("princess_right", 14500))):
            base = 7728 if index == 0 else 4858
            y = 3000 if index == 0 else 6500
            source["towers"].append(dict(
                entity_id=3 * owner + index, owner=owner, active=True, tower_kind=name,
                position=point(seat, x, y if own else 32000 - y),
                hitpoints=enemy_left_hp if not own and index == 1 else base, max_hitpoints=base,
            ))
    return source


def placement(source, seat, slot, card, cost, cells, *, visible_card=None):
    allowed = {(col, grid_y(seat, row)) for col, row in cells}
    source["action_mask"]["hand_slots"][slot] = True
    source["action_mask"]["placement_masks"][str(slot)] = {
        "row_major": [[(col, row) in allowed for col in range(COLS)] for row in range(ROWS)],
        "visible_card_id": visible_card or card, "effective_card_id": card,
        "effective_cost": cost, "form_code": 0,
    }


def unit(seat, own, entity_id, name, x, y, hp):
    return dict(entity_id=entity_id, owner=seat if own else 1 - seat, name=name,
                position=point(seat, x, y), hitpoints=hp, max_hitpoints=hp,
                entity_kind="character")


@unittest.skipUnless(DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1CppAnchorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.binaries = {}
        for name in ("expert", "master"):
            binary = Path(directory.name) / name
            command = [sys.executable, "workspace/cpp/build.py", f"bots/{name}", "--output", str(binary)]
            if not DOCKER:
                command.append("--local")
            subprocess.run(command, cwd=ROOT, check=True, timeout=60, capture_output=True)
            cls.binaries[name] = binary

    def observe(self, bot, seat, *sources):
        protocol = SeatProtocol(seat)
        observations = [protocol.observation(source) for source in sources]
        messages = [
            {"protocol": PROTOCOL, "type": "start", "seat": seat},
            *({"protocol": PROTOCOL, "type": "observe", "observation": obs} for obs in observations),
            {"protocol": PROTOCOL, "type": "end"},
        ]
        execution = subprocess.run(
            [self.binaries[bot]], input=b"".join(map(encode_message, messages)),
            capture_output=True, check=True, timeout=6,
        )
        ready, *result = [json.loads(line) for line in execution.stdout.splitlines()]
        self.assertEqual(ready, {"protocol": PROTOCOL, "type": "ready"})
        self.assertEqual(len(result), len(observations))
        return [validate_action(message["action"], obs) for message, obs in zip(result, observations)]

    def test_lethal_spell_through_mirror_slot_respects_mask_and_reserved_elixir(self):
        for bot in self.binaries:
            for seat in (0, 1):
                with self.subTest(bot=bot, seat=seat):
                    lethal = visible(seat, enemy_left_hp=80)
                    placement(lethal, seat, 2, 28000000, 5, [(3, 25), (3, 15)], visible_card=28000006)
                    pending = copy.deepcopy(lethal)
                    pending["pending_actions"].append({
                        "requested_tick": 4895, "expected_execution_tick": 4902, "status": "queued",
                        "action": {"owner": seat, "kind": "play_card", "hand_slot": 2,
                                   "target_grid": [3, grid_y(seat, 25)], "card_id": 28000006},
                    })
                    reserved = copy.deepcopy(lethal)
                    reserved["action_mask"]["reasons"] = {"effective_elixir": 4., "reserved_elixir": 4.}
                    actions = self.observe(bot, seat, reserved, pending, lethal)
                    self.assertEqual(actions, [
                        {"kind": "wait"}, {"kind": "wait"},
                        {"kind": "play_card", "hand_slot": 2, "target_grid": [3, grid_y(seat, 25)]},
                    ])

    def test_lightning_ranks_live_targets_before_claiming_a_finish(self):
        for bot in self.binaries:
            for seat in (0, 1):
                for count, col, row, blocked in [(2, 3, 25, False), (3, 3, 25, True), (2, 6, 27, True)]:
                    with self.subTest(bot=bot, seat=seat, count=count, col=col):
                        source = visible(seat, enemy_left_hp=60)
                        source["events"] = []
                        # From the middle the King also takes a bolt.
                        source["entities"] = [
                            unit(seat, False, 70 + i, "Knight", col * 1000 + 200 + 450 * i,
                                 row * 1000 + 500, 400) for i in range(count)
                        ]
                        placement(source, seat, 0, 28000007, 6, [(col, row)])
                        if blocked:
                            placement(source, seat, 1, 28000008, 2, [(3, 25)])
                        action, = self.observe(bot, seat, source)
                        target = (3, 25) if blocked else (col, row)
                        self.assertEqual(action, {
                            "kind": "play_card", "hand_slot": int(blocked),
                            "target_grid": [target[0], grid_y(seat, target[1])],
                        })

    def test_escort_prices_a_runner_in_rotation_and_the_remaining_hand(self):
        for bot in self.binaries:
            for seat in (0, 1):
                for ready, elixir, expected in ((True, 3.2, None), (False, 3.2, 1), (True, 5.6, 0)):
                    with self.subTest(bot=bot, seat=seat, ready=ready, elixir=elixir):
                        old = visible(seat, elixir=.1)
                        old.update(tick=360, phase="normal", events=[])
                        old["time"].update(elixir_multiplier=1, remaining_ms=162000, elapsed_ms=18000)
                        cards = [26000021, 26000010, 26000030, 28000008, 28000011]
                        if not ready:
                            cards = cards[1:] + cards[:1]
                        for index, card in enumerate(cards):
                            old["events"].append(dict(owner=1-seat, event_type="action_executed", card_id=card,
                                                      tick=70+65*index, data={"native_event_id": str(index)}))
                        view = visible(seat, elixir=elixir)
                        view.update(tick=600, phase="normal", events=old["events"])
                        view["time"].update(elixir_multiplier=1, remaining_ms=150000, elapsed_ms=30000)
                        view["entities"] = [unit(seat, True, 42, "Knight", 3500, 17700, 1850)]
                        hand = [26000014, 26000010, 28000008, 28000011]
                        view["players"][seat].update(hand=hand, next_card=27000000,
                                                     deck=hand+[27000000, 26000003, 26000030, 26000000])
                        for slot, (card, cost) in enumerate(zip(hand, (4, 1, 2, 2))):
                            cells = [(x, y) for x in range(18) for y in range(32 if slot == 2 else 15)]
                            placement(view, seat, slot, card, cost, cells if cost <= elixir else [])
                            if cost > elixir:
                                view["action_mask"]["hand_slots"][slot] = False
                        action = self.observe(bot, seat, old, view)[-1]
                        if expected is None:
                            self.assertEqual(action, {"kind": "wait"})
                        else:
                            self.assertEqual(action["hand_slot"], expected)
                            self.assertEqual(action["target_grid"], [3, grid_y(seat, 14)])

    def test_master_can_pull_a_balloon_with_a_ground_building(self):
        for seat in (0, 1):
            source = visible(seat, elixir=6.)
            source.update(tick=2000, phase="normal", events=[])
            source["time"].update(elapsed_ms=100000, remaining_ms=80000, elixir_multiplier=1)
            for tower in source["towers"]:
                if tower["owner"] == seat and tower["tower_kind"] == "princess_left":
                    tower["hitpoints"] = 700
            cells = [(7, 9), (8, 11), (8, 10)]
            placement(source, seat, 0, 27000000, 3, cells)
            for name in ("Balloon", "LavaHound", "HogRider", "BabyDragon"):
                with self.subTest(seat=seat, name=name):
                    source["entities"] = [unit(seat, False, 10, name, 3500, 14500, 2600)]
                    action, = self.observe("master", seat, source)
                    if name == "BabyDragon":
                        self.assertEqual(action, {"kind": "wait"})
                    else:
                        self.assertEqual(action["kind"], "play_card")
                        self.assertEqual(action["hand_slot"], 0)
                        self.assertIn(action["target_grid"], [[x, grid_y(seat, y)] for x, y in cells])

    def test_master_screens_a_deploying_siege_building_in_tower_range(self):
        for seat in (0, 1):
            source = visible(seat, elixir=4.)
            source.update(tick=2000, phase="normal", events=[])
            source["time"].update(elapsed_ms=100000, remaining_ms=80000, elixir_multiplier=1)
            for tower in source["towers"]:
                if tower["owner"] == seat and tower["tower_kind"] == "princess_left":
                    tower["hitpoints"] = 1900
            placement(source, seat, 0, 26000000, 3, [(3, 14), (3, 13), (4, 13), (4, 11), (14, 14)])
            for name, y, defend in [("Xbow", 18500, True), ("Mortar_EV1", 18500, True),
                                    ("Xbow", 23500, False), ("Cannon", 18500, False)]:
                with self.subTest(seat=seat, name=name, y=y):
                    building = unit(seat, False, 10, name, 3500, y, 2556)
                    building.update(entity_kind="building", deployment_runtime={
                        "remaining_native_ms": 3000, "remaining_wall_ms": 3000,
                        "phase": "deploying", "complete": False,
                    })
                    source["entities"] = [building]
                    action, = self.observe("master", seat, source)
                    if defend:
                        self.assertEqual(action["kind"], "play_card")
                        self.assertLess(action["target_grid"][0], 9)
                    else:
                        self.assertEqual(action, {"kind": "wait"})

    def test_master_finishes_with_a_log_only_from_the_front_row(self):
        for seat in (0, 1):
            source = visible(seat, elixir=2., enemy_left_hp=56)
            placement(source, seat, 1, 28000011, 2, [(3, 13), (3, 14)])
            short = copy.deepcopy(source)
            placement(short, seat, 1, 28000011, 2, [(3, 13)])
            self.assertEqual(self.observe("master", seat, short, source), [
                {"kind": "wait"},
                {"kind": "play_card", "hand_slot": 1, "target_grid": [3, grid_y(seat, 14)]},
            ])

    def test_air_defense_and_repeated_public_events(self):
        for bot in self.binaries:
            for seat in (0, 1):
                with self.subTest(bot=bot, seat=seat):
                    first = visible(seat, elixir=4.25)
                    first["entities"] = [unit(seat, False, 36, "Balloon", 3600, 10500, 2650)]
                    placement(first, seat, 1, 26000011, 4, [(3, 8)])
                    placement(first, seat, 3, 26000014, 4, [(3, 8)])
                    event = dict(owner=1 - seat, event_type="action_executed", card_id=26000006,
                                 tick=first["tick"], data={"native_event_id": "crforge.enemy.1"})
                    first["events"].append(event)
                    second = copy.deepcopy(first)
                    second["tick"] += 5
                    second["events"] += [dict(event), dict(
                        event, event_type="action_position_revealed", position=point(seat, 3500, 14000))]
                    result = self.observe(bot, seat, first, second)
                    self.assertEqual(result, [
                        {"kind": "play_card", "hand_slot": 3, "target_grid": [3, grid_y(seat, 8)]},
                    ] * 2)


    def test_master_preserves_reserve_for_vulnerable_tower_in_sudden_death(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                # Public tower/field situation from pilot a4d397195b at tick 5020.
                # The replay omits the actual hand and mask. Isolate the rear Giant play.
                source = visible(seat, elixir=8.6)
                source["tick"] = 5020
                source["players"][seat]["crowns"] = 1
                source["players"][1-seat]["crowns"] = 1
                for tower in source["towers"]:
                    own = tower["owner"] == seat
                    hp = {
                        "king": 6128 if own else 7190,
                        "princess_left": 650 if own else 0,
                        "princess_right": 0 if own else 1589,
                    }[tower["tower_kind"]]
                    tower.update(hitpoints=hp, active=hp > 0)
                source["entities"] = [
                    unit(seat, True, 31, "BabyDragon_EV1", 14570, 15615, 466),
                    unit(seat, False, 32, "BlowdartGoblin", 11537, 22386, 417),
                    unit(seat, False, 33, "ValkyrieHero", 13736, 15393, 1131),
                ]
                placement(source, seat, 0, 26000085, 7, [(14, 3)])
                source["action_mask"]["placement_masks"]["0"]["form_code"] = 1
                for index, card in enumerate((26000058, 26000070, 26000030, 27000000, 26000060, 26000011)):
                    source["events"].append(dict(
                        owner=1-seat, event_type="action_executed", card_id=card, tick=4640+index*50,
                        data={"native_event_id": f"crforge.enemy.{index}"},
                    ))
                self.assertEqual(self.observe("master", seat, source), [{"kind": "wait"}])
                # Keep the same public threat and placement at full elixir, with room for a defense.
                source["action_mask"]["reasons"]["effective_elixir"] = 10.
                source["tick"] += 5
                self.assertEqual(self.observe("master", seat, source), [
                    {"kind": "play_card", "hand_slot": 0, "target_grid": [14, grid_y(seat, 3)]},
                ])

    def test_expert_cycle_pressure_relinquishes_control_at_contact(self):
        for seat in (0, 1):
            source = visible(seat, elixir=7.)
            source.update(tick=245, phase="normal", events=[])
            source["time"].update(elixir_multiplier=1, remaining_ms=167750, elapsed_ms=12250)
            source["players"][seat]["deck"] = [26000021, 26000010, 26000014, 26000030,
                                                27000000, 28000000, 28000011, 26000038]
            col = 16 if seat else 1
            placement(source, seat, 0, 26000021, 4, [(col, 14)])
            contact = copy.deepcopy(source)
            contact["tick"] += 5
            contact["entities"] = [unit(seat, False, 11, "HogRider", 3500, 14000, 2350)]
            self.assertEqual(self.observe("expert", seat, source, contact), [
                {"kind": "play_card", "hand_slot": 0, "target_grid": [col, grid_y(seat, 14)]},
                {"kind": "wait"},
            ])

    def test_skill_needs_available_mask_and_cost(self):
        for bot in self.binaries:
            with self.subTest(bot=bot):
                source = visible(0)
                source["entities"] = [
                    unit(0, True, 19, "KnightHero", 3500, 21900, 2400),
                    unit(0, False, 20, "Knight", 3500, 22300, 2400),
                    unit(0, False, 21, "Knight", 4500, 22900, 2500),
                ]
                ability = {"source_entity": 19, "ability_id": "Knight_hero_Ability",
                           "available": True, "elixir_cost": 2.0, "charges": 1, "attributes": {}}
                source["players"][0]["ability_runtime_states"] = [ability]
                unmasked = copy.deepcopy(source)
                source["action_mask"]["ability_sources"] = [19]
                costly = copy.deepcopy(source)
                costly["action_mask"]["reasons"]["effective_elixir"] = 1.75
                self.assertEqual(self.observe(bot, 0, unmasked, costly, source), [
                    {"kind": "wait"}, {"kind": "wait"},
                    {"kind": "activate_ability", "source_entity": 19, "ability_id": "Knight_hero_Ability"},
                ])


if __name__ == "__main__":
    unittest.main()
