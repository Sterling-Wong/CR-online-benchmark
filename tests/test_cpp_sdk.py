"""Check C++ decoding and actions against the referee protocol fixtures."""

import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from tests.test_protocol import public_view
from workspace.sdk.cr_benchmark import encode_message


ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / "workspace" / "cpp"

BOT = r'''
#include "cards.hpp"
#include "cr_arena.hpp"

#include <cassert>

namespace {
int seat = -1;
}

void init(int assigned) {
    seat = assigned;
}

cr::Action decide(const cr::Observation& obs) {
    assert(obs.owner == seat && obs.own_player().owner == seat);
    static_assert(cr::cards::Knight.id == 26000000);
    static_assert(cr::cards::Archer.stats.base_hitpoints == 119);
    static_assert(cr::cards::Archer.stats.base_damage == 44);
    static_assert(cr::cards::Archer.stats.hit_speed_ms == 900 && cr::cards::Archer.stats.move_speed == 60);
    static_assert(cr::cards::Archer.stats.range == 5000 && cr::cards::Archer.stats.targets_air.value());
    static_assert(cr::cards::Balloon.stats.buildings_only.value() && cr::cards::airborne("Balloon"));
    static_assert(cr::cards::Fireball.stats.spell_radius == 2500 && cr::cards::Fireball.stats.splash.value());
    static_assert(!cr::cards::Fireball.stats.base_hitpoints.has_value());
    static_assert(cr::cards::find_stats(cr::cards::Knight.id, 2)->ability == "Knight_hero_Ability");
    static_assert(cr::cards::Rocket.ranked_crown_damage == 546);
    static_assert(cr::cards::find(cr::cards::Fireball.id)->base_cost == 4);

    if (obs.tick == 125) {
        assert(obs.towers.size() == 6 && obs.entities.size() == 2 && obs.events.size() == 2);
        assert((obs.towers[3].position == cr::Point{9000, 29000}));
        assert(obs.entities[1].native_data_global_id == -437504191);
        assert(obs.events[0].seq == 1 && !obs.events[0].entity_id);
        assert(obs.raw.get("pending_actions").as<cr::Json::Array>().empty());
        const auto& ability = obs.own_player().abilities.front();
        return cr::activate_ability(ability.source_entity, ability.ability_id);
    }

    assert(!obs.entities[0].hitpoints && obs.entities[0].max_hitpoints == 0);
    assert(obs.effective_elixir == 3.5 && obs.reserved_elixir == 0);
    assert(obs.elapsed_ms == 0 && obs.elixir_multiplier == 1);
    assert(obs.own_player().hand.front() == cr::cards::Knight.id);
    const auto legal = obs.legal_cells(0);
    std::size_t expected_count = 0;
    for (int row = 0; row < cr::rows; ++row) {
        for (int column = 0; column < cr::columns; ++column) {
            const bool expected = (row + column) % 3 == 0;
            assert(obs.is_legal_cell(0, column, row) == expected);
            if (expected) {
                assert((legal.at(expected_count++) == cr::Cell{column, row}));
            }
        }
    }
    assert(legal.size() == expected_count);
    assert(obs.legal_cells(1).empty() && obs.legal_cells(-1).empty());
    assert(!obs.is_legal_cell(0, -1, 0) && !obs.is_legal_cell(0, 0, cr::rows));

    if (obs.tick == 0) {
        return cr::play(0, legal.back()[0], legal.back()[1]);
    }
    const auto& ability = obs.own_player().abilities.front();
    return cr::activate_ability(ability.source_entity, ability.ability_id);
}
'''


@unittest.skipUnless(shutil.which("g++"), "requires g++ with C++20 support")
class CppSdkTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        source = Path(directory.name) / "bot.cpp"
        source.write_text(BOT, encoding="utf-8")
        cls.binary = Path(directory.name) / "bot"
        subprocess.run(
            ["g++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
             "-I", str(SDK), str(SDK / "cr_main.cpp"), str(source), "-o", str(cls.binary)],
            check=True, timeout=60,
        )

    def play(self, seat, observations, *, ascii_only=False):
        messages = [
            {"protocol": PROTOCOL, "type": "start", "seat": seat},
            *({"protocol": PROTOCOL, "type": "observe", "observation": obs} for obs in observations),
            {"protocol": PROTOCOL, "type": "end"},
            {"protocol": PROTOCOL, "type": "unexpected_after_end"},
        ]
        if ascii_only:
            payload = ("\n".join(json.dumps(message, ensure_ascii=True) for message in messages) + "\n").encode()
        else:
            payload = b"".join(map(encode_message, messages))
        result = subprocess.run([str(self.binary)], input=payload, capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr.decode())
        ready, *actions = map(json.loads, result.stdout.splitlines())
        self.assertEqual(ready, {"protocol": PROTOCOL, "type": "ready"})
        self.assertEqual(len(actions), len(observations))
        for message, obs in zip(actions, observations):
            self.assertEqual((message["protocol"], message["type"]), (PROTOCOL, "action"))
            self.assertEqual(validate_action(message["action"], obs), message["action"])
        return [message["action"] for message in actions]

    def test_bitmap_and_escaped_ability_for_both_seats(self):
        for seat in (0, 1):
            with self.subTest(seat=seat):
                source = public_view(seat)
                protocol = SeatProtocol(seat)
                first = protocol.observation(source)
                source["tick"] = 1
                ability = source["players"][seat]["ability_runtime_states"][0]
                ability["ability_id"] = 'Ability "测" \\ \n \U0001F680'
                second = protocol.observation(source)
                self.assertEqual(
                    self.play(seat, [first, second], ascii_only=bool(seat)),
                    [{"kind": "play_card", "hand_slot": 0, "target_grid": [17, 31]},
                     {"kind": "activate_ability", "source_entity": 21, "ability_id": ability["ability_id"]}],
                )

    def test_protocol_example_has_towers_entities_and_events(self):
        example = (ROOT / "docs/guide/PROTOCOL.md").read_text(encoding="utf-8").split("\n```json\n", 1)[1]
        data = json.loads(example.split("\n```", 1)[0])
        self.assertEqual(
            self.play(1, [data["observation"]]),
            [{"kind": "activate_ability", "source_entity": 6, "ability_id": "Knight_hero_Ability"}],
        )


if __name__ == "__main__":
    unittest.main()
