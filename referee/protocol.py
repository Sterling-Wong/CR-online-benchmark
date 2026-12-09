"""Whitelist PUBLIC observation.v1 facts and validate contestant actions."""

import base64

from workspace.sdk.cr_benchmark import COLS, HAND_SLOTS, PROTOCOL, ROWS, is_legal_cell


_ROOT = 'version owner tick phase'
_TIME = 'elapsed_ms remaining_ms elixir_multiplier'
_PLAYER = 'owner crowns tower_ids private_state_visible'
_OWN_PLAYER = 'hand deck cycle next_card elixir_exact'
_HAND = 'hand_slot visible_card_id effective_card_id effective_cost form_code'
_ENTITY = 'entity_id owner name position hitpoints max_hitpoints native_data_global_id level'
_TOWER = 'active tower_kind tower_troop_id'
_UNIT = 'entity_kind shield visible_aim'
_DEPLOYMENT = 'version phase remaining_native_ms remaining_wall_ms observed_tick complete'
_ABILITY = ('version source_entity ability_id elixir_cost cooldown_ms remaining_cooldown_ms '
            'charges available phase cast_started_tick active_until_tick target_entity target_position')
_ABILITY_ATTRIBUTES = 'controller_slot source_card_id native_ability_global_id native_button_state_raw'
_EVOLUTION = ('version card_id deck_slot phase base_form_id current_form_id next_form_id cycle_required '
              'cycle_remaining ready active deployments_in_cycle')
_EVENT = 'tick owner card_id position entity_id event_type'
_EVENT_DATA = 'kind native_event_id form_code ability_id visible_card_id effective_card_id effective_cost'
_PLACEMENT = 'visible_card_id effective_card_id effective_cost form_code footprint_width_tiles footprint_height_tiles model_subcell_offset'
_PENDING = 'version requested_tick expected_execution_tick status'
_PENDING_ACTION = 'version owner kind hand_slot target_grid target_kind card_id source_entity ability_id execute_offset_ticks subcell_offset'
_MASK = 'hand_slots ability_sources'
_ELIXIR = 'effective_elixir reserved_elixir'


def _fields(source, keys):
    return {key: source[key] for key in keys.split() if key in source}


def _bitmap(rows):
    if len(rows) != ROWS or any(len(row) != COLS for row in rows):
        raise ValueError('unexpected CRForge placement dimensions')
    result = bytearray(COLS * ROWS // 8)
    for row_index, row in enumerate(rows):
        for col, legal in enumerate(row):
            if legal:
                index = row_index * COLS + col
                result[index // 8] |= 1 << (index % 8)
    return base64.b64encode(result).decode('ascii')


def _entity(row, fields):
    item = _fields(row, f'{_ENTITY} {fields}')
    if 'deployment_runtime' in row:
        item['deployment_runtime'] = _fields(row['deployment_runtime'], _DEPLOYMENT)
    return item


def _player(row, owner):
    player = _fields(row, _PLAYER)
    if row['owner'] != owner:
        return player
    player.update(_fields(row, _OWN_PLAYER))
    hand = row['metadata']['hand_runtime_by_slot']
    player['metadata'] = dict(
        hand_runtime_by_slot={slot: _fields(state, _HAND) for slot, state in hand.items()},
        hand_slot_by_card={str(state['visible_card_id']): state['hand_slot'] for state in hand.values()},
    )
    player['ability_runtime_states'] = [
        {**_fields(ability, _ABILITY), 'attributes': _fields(ability['attributes'], _ABILITY_ATTRIBUTES)}
        for ability in row['ability_runtime_states']
    ]
    player['evolution_runtime_states'] = [_fields(item, _EVOLUTION) for item in row['evolution_runtime_states']]
    return player


def _pending(row):
    item = _fields(row, _PENDING)
    item['action'] = _fields(row['action'], _PENDING_ACTION)
    if 'metadata' in row['action']:
        item['action']['metadata'] = _fields(row['action']['metadata'], 'effective_cost')
    return item


class ProtocolError(ValueError):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


class SeatProtocol:
    """One encoder per seat and match. CRForge PUBLIC keeps an append-only event list."""

    def __init__(self, owner):
        self.owner = owner
        self._events_sent = 0

    def defer_events(self, observation):
        """Carry the events from an unsent observation into the next message."""
        self._events_sent -= len(observation["events"])

    def observation(self, source):
        if source['version'] != 'observation.v1' or source['owner'] != self.owner:
            raise ValueError('expected observation.v1 from the acting seat')
        mask = source['action_mask']
        placements = mask['placement_masks']
        if len(mask['hand_slots']) != HAND_SLOTS:
            raise ValueError('unexpected CRForge hand size')
        events = source['events']
        if len(events) < self._events_sent:
            raise ValueError('PUBLIC events moved backwards')
        recent_events = [
            {**_fields(event, _EVENT), 'data': _fields(event.get('data', {}), _EVENT_DATA), 'seq': seq}
            for seq, event in enumerate(events[self._events_sent:], self._events_sent + 1)
        ]
        result = {
            **_fields(source, _ROOT),
            'time': _fields(source['time'], _TIME),
            'players': [_player(row, self.owner) for row in source['players']],
            'towers': [_entity(row, _TOWER) for row in source['towers']],
            'entities': [_entity(row, _UNIT) for row in source['entities']],
            'action_mask': {
                **_fields(mask, _MASK),
                'placement_masks': {
                    slot: {**_fields(entry, _PLACEMENT), 'bitmap': _bitmap(entry['row_major'])}
                    for slot, entry in placements.items()
                },
                'reasons': _fields(mask['reasons'], _ELIXIR),
            },
            'events': recent_events,
            'pending_actions': [_pending(row) for row in source['pending_actions']
                                if row['action']['owner'] == self.owner],
        }
        self._events_sent = len(events)
        return result


def validate_action(action, observation):
    """Return the wire action checked against the corresponding seat snapshot."""
    if not isinstance(action, dict) or type(action.get('kind')) is not str:
        raise ProtocolError('invalid_action', 'action must be an object with a string kind')
    kind = action['kind']
    if kind == 'wait' and action.keys() == {'kind'}:
        return action
    if kind == 'play_card' and action.keys() == {'kind', 'hand_slot', 'target_grid'}:
        slot, target = action['hand_slot'], action['target_grid']
        if (type(slot) is not int or not isinstance(target, list) or len(target) != 2
                or any(type(value) is not int for value in target)):
            raise ProtocolError('invalid_action', 'play_card requires integer hand_slot and [column, row]')
        if not is_legal_cell(observation, slot, *target):
            raise ProtocolError('illegal_action', 'hand slot or target tile is unavailable')
        return action
    if kind == 'activate_ability' and action.keys() == {'kind', 'source_entity', 'ability_id'}:
        source, ability = action['source_entity'], action['ability_id']
        if type(source) is not int or type(ability) is not str or not ability:
            raise ProtocolError('invalid_action', 'activate_ability requires integer source_entity and string ability_id')
        own = next(player for player in observation['players'] if player['owner'] == observation['owner'])
        if (source not in observation['action_mask']['ability_sources']
                or not any(state['source_entity'] == source and state['ability_id'] == ability
                           for state in own['ability_runtime_states'])):
            raise ProtocolError('illegal_action', 'ability source or ability ID is unavailable')
        return action
    raise ProtocolError('invalid_action', 'unsupported action kind or fields')
