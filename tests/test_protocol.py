import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import unittest

from referee.protocol import PROTOCOL, ProtocolError, SeatProtocol, validate_action
from workspace.sdk.cr_benchmark import (
    COLS, ROWS, bitmap_cells, encode_message, events_since, legal_cells,
)


def public_view(owner=0):
    cells = tuple(tuple((row + col) % 3 == 0 for col in range(COLS)) for row in range(ROWS))
    hand = {'hand_slot': 0, 'visible_card_id': 26000000, 'form_code': 2}
    own = dict(owner=owner, crowns=0, hand=(26000000,), cycle=(), next_card=None,
               metadata={'hand_runtime_by_slot': {'0': hand}, 'private': 'never'},
               ability_runtime_states=[
                   dict(source_entity=21, ability_id='example', available=True, provenance={'internal': True},
                        attributes={'controller_slot': 1, 'internal': True})
               ], evolution_runtime_states=[])
    enemy = dict(owner=1 - owner, crowns=0, hand=(26000001,), elixir_exact=10,
                 metadata={'private': 'never'})
    return dict(
        owner=owner, version='observation.v1', tick=0, phase='normal',
        time=dict(elapsed_ms=0, remaining_ms=180000, elixir_multiplier=1),
        players=sorted((own, enemy), key=lambda player: player['owner']), towers=[],
        entities=[dict(entity_id=21, owner=owner, position=(3141, 2718), hitpoints=None, max_hitpoints=0,
                       native_data_global_id=13000000, runtime_provenance={'internal': True})],
        events=[], pending_actions=[], metadata={'private': 'never'},
        action_mask=dict(hand_slots=(True, False, False, False), ability_sources=(21,),
                         placement_masks={'0': {'row_major': cells, 'effective_cost': 3,
                                                'source_native_hand_slot': 0}},
                         reasons={'effective_elixir': 3.5, 'reserved_elixir': 0}),
    )


class ProtocolTests(unittest.TestCase):
    def test_bitmap_is_lossless_for_both_seats(self):
        for owner in (0, 1):
            with self.subTest(owner=owner):
                source = public_view(owner)
                obs = SeatProtocol(owner).observation(source)
                original = source['action_mask']['placement_masks']['0']['row_major']
                actual = bitmap_cells(obs['action_mask']['placement_masks']['0']['bitmap'])
                self.assertEqual(original, actual)
                self.assertEqual(list(legal_cells(obs, 0)),
                                 [(col, row) for row in range(ROWS) for col in range(COLS) if original[row][col]])
                self.assertEqual(list(legal_cells(obs, 1)), [])

    def test_known_byte_order(self):
        source = public_view()
        source['action_mask']['placement_masks']['0']['row_major'] = [
            [row == 0 and col in (0, 7, 8) or row == 1 and col == 1 for col in range(COLS)]
            for row in range(ROWS)
        ]
        obs = SeatProtocol(0).observation(source)
        self.assertEqual(obs['action_mask']['placement_masks']['0']['bitmap'][:4], 'gQEI')

    def test_incremental_events_reveal_position_after_card(self):
        source = public_view()
        protocol = SeatProtocol(0)
        source['events'].append(dict(owner=1, event_type='action_executed', card_id=28000000, position=None,
                                     tick=5, data={'native_event_id': 'crforge.enemy.0', 'hidden': True}))
        first = protocol.observation(copy.deepcopy(source))
        self.assertEqual(first['events'][0]['seq'], 1)
        self.assertIsNone(first['events'][0]['position'])
        self.assertEqual(protocol.observation(copy.deepcopy(source))['events'], [])

        source['events'].append(dict(owner=1, event_type='action_position_revealed', card_id=28000000,
                                     position=(10, 20), tick=25, data={'native_event_id': 'crforge.enemy.0'}))
        second = protocol.observation(source)
        self.assertEqual([event['seq'] for event in events_since(second, 1)], [2])
        self.assertEqual(second['events'][0]['data'], first['events'][0]['data'])
        self.assertEqual(second['events'][0]['position'], (10, 20))
        protocol.defer_events(second)
        self.assertEqual(protocol.observation(source)['events'], second['events'])
        self.assertEqual(protocol.observation(source)['events'], [])

    def test_scope_and_unknown_values_survive_transport(self):
        for owner in (0, 1):
            source = public_view(owner)
            source['pending_actions'] = [
                {'action': {'owner': 1 - owner, 'kind': 'play_card'}, 'requested_tick': 1},
                {'action': {'owner': owner, 'kind': 'play_card', 'hand_slot': 0, 'target_grid': (3, 3)},
                 'requested_tick': 5, 'expected_execution_tick': 7, 'status': 'queued'},
            ]
            wire = encode_message(SeatProtocol(owner).observation(source))
            obs = json.loads(wire)
            entity = obs['entities'][0]
            self.assertEqual((entity['entity_id'], entity['position']), (21, [3141, 2718]))
            self.assertIsNone(entity['hitpoints'])
            self.assertEqual(entity['max_hitpoints'], 0)
            self.assertEqual(obs['pending_actions'][0]['expected_execution_tick'], 7)
            self.assertEqual(len(obs['pending_actions']), 1)
            self.assertEqual(obs['players'][1 - owner], {'owner': 1 - owner, 'crowns': 0})
            for key in (b'provenance', b'internal', b'private', b'native_hand_slot'):
                self.assertNotIn(key, wire)

    def test_actions_checked_against_snapshot(self):
        observation = SeatProtocol(0).observation(public_view())
        legal = ({'kind': 'wait'},
                 {'kind': 'play_card', 'hand_slot': 0, 'target_grid': [3, 0]},
                 {'kind': 'activate_ability', 'source_entity': 21, 'ability_id': 'example'})
        for action in legal:
            self.assertEqual(validate_action(action, observation), action)
        for action, code in [
            ({'kind': 'wait', 'hand_slot': 0}, 'invalid_action'),
            ({'kind': 'play_card', 'hand_slot': False, 'target_grid': [0, 0]}, 'invalid_action'),
            ({'kind': 'play_card', 'hand_slot': 0, 'target_grid': [1, 0]}, 'illegal_action'),
            ({'kind': 'play_card', 'hand_slot': 4, 'target_grid': [0, 0]}, 'illegal_action'),
            ({'kind': 'activate_ability', 'source_entity': 21, 'ability_id': 'other'}, 'illegal_action'),
        ]:
            with self.subTest(action=action), self.assertRaises(ProtocolError) as raised:
                validate_action(action, observation)
            self.assertEqual(raised.exception.code, code)

    def test_template_stdio_handshake(self):
        root = Path(__file__).resolve().parents[1]
        original = public_view()
        observation = SeatProtocol(0).observation(original)
        start = {'protocol': PROTOCOL, 'type': 'start', 'seat': 0}
        observe = {'protocol': PROTOCOL, 'type': 'observe', 'observation': observation}
        result = subprocess.run(
            [sys.executable, '-B', str(root / 'tests/fixtures/legacy_rule/bot.py')],
            input=encode_message(start) + encode_message(observe),
            capture_output=True, check=True, timeout=5,
            env={**os.environ, 'PYTHONPATH': str(root / 'workspace/sdk')},
        )
        ready, action = map(json.loads, result.stdout.splitlines())
        self.assertEqual(ready, {'protocol': PROTOCOL, 'type': 'ready'})
        self.assertEqual(action['type'], 'action')
        self.assertEqual(validate_action(action['action'], observation), action['action'])


if __name__ == '__main__':
    unittest.main()
