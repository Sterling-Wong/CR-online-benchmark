"""Project the compact PUBLIC observation into the frozen PPO Basic 128 tensor layout."""
import math
from collections import Counter

import numpy as np

from cr_benchmark import bitmap_cells

WIDTH, HEIGHT, MAX_OBJECTS = 18, 32, 128
OBJECT_KINDS = {'character': 1, 'building': 1, 'tower': 2, 'area': 3, 'projectile': 4, 'timed': 5}
OBJECT_KEYS = ('obj_card', 'obj_data', 'obj_side', 'obj_kind', 'obj_float', 'eff_id', 'eff_left')
CATEGORICAL = 'int64'
FLOAT = 'float32'
BOOL = 'bool'
# Shapes follow moonlightcr-full-fair-v3 before batch/time dimensions.
INPUTS = {
    'obj_card': (CATEGORICAL, (MAX_OBJECTS,)), 'obj_data': (CATEGORICAL, (MAX_OBJECTS,)),
    'obj_side': (CATEGORICAL, (MAX_OBJECTS,)), 'obj_kind': (CATEGORICAL, (MAX_OBJECTS,)),
    'obj_float': (FLOAT, (MAX_OBJECTS, 47)), 'eff_id': (CATEGORICAL, (MAX_OBJECTS, 6)),
    'eff_left': (FLOAT, (MAX_OBJECTS, 6)), 'hand_card': (CATEGORICAL, (4,)),
    'mirror_card': (CATEGORICAL, (4,)), 'hand_float': (FLOAT, (4, 7)),
    'cycle_card': (CATEGORICAL, (4,)), 'ability_card': (CATEGORICAL, (2,)),
    'ability': (FLOAT, (2, 17)), 'own_flight_card': (CATEGORICAL, (4,)),
    'own_flight_float': (FLOAT, (4, 4)), 'opp_flight_card': (CATEGORICAL, (2,)),
    'opp_flight_float': (FLOAT, (2, 4)), 'opp_seen_card': (CATEGORICAL, (8,)),
    'opp_seen_float': (FLOAT, (8, 3)), 'opp_hero_card': (CATEGORICAL, (2,)),
    'scalars': (FLOAT, (14,)), 'legal': (BOOL, (4, HEIGHT, WIDTH)),
    'live_playable': (BOOL, (4,)), 'live_abilities': (BOOL, (2,)),
}
HEADS_INPUTS = tuple(name for name in INPUTS if name not in ('legal', 'live_playable', 'live_abilities'))


def empty_inputs(object_rows=MAX_OBJECTS):
    return {
        name: np.zeros((object_rows, *shape[1:]) if name in OBJECT_KEYS else shape, dtype=dtype)
        for name, (dtype, shape) in INPUTS.items()
    }


def rotate(position, owner):
    x, y = position
    return (WIDTH * 1000 - x, HEIGHT * 1000 - y) if owner else (x, y)


def clip(value, low, high):
    return min(max(value, low), high)


class PublicEncoder:
    def __init__(self, vocabulary, card_costs, seat):
        self.vocab = {card: index for index, card in enumerate(vocabulary, 2)}
        self.costs = {int(card): cost for card, cost in card_costs.items()}
        self.owner = seat
        self.tick = None
        self.positions = {}
        self.opponent_plays = []
        self.opponent_heroes = set()
        self.last_event = 0
        self.unknown_ids = set()
        self.gaps = Counter()

    def token(self, value, *, unknown=True):
        if value is None:
            return int(unknown)
        identity = int(value) & 0xFFFFFFFF
        if identity in self.vocab:
            return self.vocab[identity]
        self.unknown_ids.add(identity)
        return 1

    def encode(self, obs):
        if obs['version'] != 'observation.v1' or obs['owner'] != self.owner:
            raise ValueError('观察版本或席位与 PPO Basic 128 输入不符')
        tick = obs['tick']
        if self.tick is not None and tick <= self.tick:
            raise ValueError('PPO Basic 128 要求按 tick 递增接收观察')
        own, opponent = obs['players'][self.owner], obs['players'][1 - self.owner]
        mask = obs['action_mask']
        objects = self.objects(obs)
        arrays = empty_inputs(max(1, len(objects)))
        self.hands(arrays, own, mask)
        binding = self.abilities(arrays, own, mask)
        self.encode_objects(arrays, objects, tick, binding)
        self.pending(arrays, obs['pending_actions'], tick, binding)
        self.events(arrays, obs['events'])
        rate = obs['time']['elixir_multiplier']
        arrays['scalars'][:10] = (
            (own.get('elixir_exact') or 0) / 10, 0, rate == 1, rate == 2, rate == 3,
            obs['phase'] in ('overtime', 'bonustime', 'tiebreak'),
            (obs['time'].get('remaining_ms') or 0) / 60000, 0,
            own['crowns'] / 3, opponent['crowns'] / 3,
        )
        # Fields unavailable in PUBLIC use neutral floats or explicitly unknown tokens.
        self.gaps.update(('clock.next_rate_ms', 'clock.chef', 'own.cycle_suffix', 'engine.native_unit_detail'))
        self.tick = tick
        return arrays, binding

    def hands(self, arrays, own, mask):
        runtime = own.get('metadata', {}).get('hand_runtime_by_slot', {})
        evolutions = {row['card_id']: row for row in own['evolution_runtime_states']}
        elixir = own.get('elixir_exact') or 0
        for key, card in runtime.items():
            slot = int(key)
            placement = mask['placement_masks'].get(key, {})
            visible_id = card['visible_card_id']
            cost = placement.get('effective_cost')
            if cost is None:
                cost = self.costs.get(visible_id, 0)
                self.gaps['hand.effective_cost'] += 1
            form = max(0, card.get('form_code') or 0)
            effective = placement.get('effective_card_id', card.get('effective_card_id'))
            evo = evolutions.get(visible_id, {})
            arrays['hand_card'][slot] = self.token(visible_id)
            arrays['mirror_card'][slot] = self.token(effective if effective != visible_id else None, unknown=False)
            arrays['hand_float'][slot, :6] = (
                cost / 10, elixir >= cost, bool(evo.get('ready')),
                (evo.get('deployments_in_cycle') or 0) / (evo.get('cycle_required') or 1),
                bool(form & 2), bool(evo) or bool(form & 1),
            )
            if 'bitmap' in placement:
                legal = np.asarray(bitmap_cells(placement['bitmap']), dtype=bool)
                arrays['legal'][slot] = legal[::-1, ::-1] if self.owner else legal
            arrays['live_playable'][slot] = mask['hand_slots'][slot]
        preview = own.get('next_card')
        arrays['cycle_card'][:] = 1
        arrays['cycle_card'][0] = self.token(preview)

    def abilities(self, arrays, own, mask):
        sources = set(mask['ability_sources'])
        bindings, choices = {}, {}
        for row in own['ability_runtime_states']:
            attr = row['attributes']
            slot = attr.get('controller_slot')
            if slot not in (1, 2):
                self.gaps['ability.controller_slot'] += 1
                continue
            slot -= 1
            source = row['source_entity']
            bindings[source] = slot
            if slot not in choices or (source in sources, -source) > (
                    choices[slot]['source_entity'] in sources, -choices[slot]['source_entity']):
                choices[slot] = row
        for slot, row in choices.items():
            attr = row['attributes']
            button = attr.get('native_button_state_raw')
            ready = row['source_entity'] in sources
            arrays['ability_card'][slot] = self.token(attr.get('source_card_id'))
            arrays['ability'][slot, :4] = (
                1, button in (2, 4) if button is not None else ready,
                clip(row.get('charges') or 0, 0, 3) / 3,
                (row.get('remaining_cooldown_ms') or 0) / (row.get('cooldown_ms') or 1),
            )
            arrays['ability'][slot, 5 + (button if type(button) is int and 0 <= button <= 10 else 11)] = 1
            arrays['live_abilities'][slot] = ready
        return bindings

    def objects(self, obs):
        towers = [(True, obj) for obj in obs['towers'] if obj['active']]
        entities = [(False, obj) for obj in obs['entities']
                    if obj.get('hitpoints') is None or obj['hitpoints'] > 0]
        objects = sorted(towers + entities, key=lambda pair: (not pair[0], pair[1]['entity_id']))
        if len(objects) > MAX_OBJECTS:
            self.gaps['objects.overflow_128'] += 1
        return objects[:MAX_OBJECTS]

    def encode_objects(self, arrays, objects, tick, bindings):
        positions = {obj['entity_id']: rotate(obj['position'], self.owner) for _, obj in objects}
        next_positions = {}
        gap = 5 if self.tick is None else tick - self.tick
        for i, (tower, obj) in enumerate(objects):
            oid, owner = obj['entity_id'], obj['owner']
            data_id = obj.get('native_data_global_id')
            identity = (oid, data_id, owner)
            kind = 'tower' if tower else obj['entity_kind']
            own = owner == self.owner
            arrays['obj_kind'][i] = OBJECT_KINDS.get(kind, 0)
            arrays['obj_side'][i] = 1 if own else 2
            arrays['obj_card'][i] = self.token(obj.get('card_id'))
            arrays['obj_data'][i] = self.token(data_id)
            row = arrays['obj_float'][i]
            px, py = positions[oid]
            next_positions[identity] = (px, py)
            row[:2] = px / 18000, py / 32000
            if identity in self.positions:
                bx, by = self.positions[identity]
                row[2:4] = clip((px - bx) * .005 / gap, -3, 3), clip((py - by) * .005 / gap, -3, 3)
            hp, cap = obj.get('hitpoints'), obj.get('max_hitpoints')
            if hp is not None and cap:
                row[4:6] = hp / cap, math.log1p(cap) / 16
            deploy = obj.get('deployment_runtime') or {}
            row[6] = clip((deploy.get('remaining_native_ms') or 0) / 1000, 0, 5)
            row[10:12] = own, tower
            if obj.get('visible_aim') is not None:
                ax, ay = rotate(obj['visible_aim'], self.owner)
                row[28:30] = clip((ax - px) / 20000, -1, 1), clip((ay - py) / 20000, -1, 1)
            if own and oid in bindings:
                row[45] = (bindings[oid] + 1) / 2
        self.positions = next_positions

    def pending(self, arrays, pending, tick, bindings):
        plays = []
        for item in pending:
            action = item['action']
            if action['owner'] != self.owner or not item['requested_tick'] <= tick:
                raise ValueError('待执行动作超出席位公开范围')
            if item['status'] != 'queued' or tick >= item['expected_execution_tick']:
                continue
            if action['kind'] == 'play_card':
                plays.append((item, action))
            elif action['kind'] == 'activate_ability' and action['source_entity'] in bindings:
                arrays['ability'][bindings[action['source_entity']], 4] = 1
        for i, (item, action) in enumerate(plays[:4]):
            offset = action.get('subcell_offset') or (0, 0)
            x, y = rotate([coord * 1000 + 500 + shift * 1000
                           for coord, shift in zip(action['target_grid'], offset, strict=True)], self.owner)
            card = action.get('card_id')
            cost = action.get('metadata', {}).get('effective_cost')
            if cost is None:
                cost = self.costs.get(card, 0)
                self.gaps['pending.effective_cost'] += 1
            arrays['own_flight_card'][i] = self.token(card)
            arrays['own_flight_float'][i] = x / 18000, y / 32000, (item['expected_execution_tick'] - tick) / 22, cost / 10

    def events(self, arrays, events):
        for event in events:
            seq = event['seq']
            if seq <= self.last_event:
                continue
            if seq != self.last_event + 1:
                raise ValueError('公开事件序号不连续')
            self.last_event = seq
            card = event.get('card_id')
            if event['owner'] == self.owner or card is None or event['event_type'] not in ('action_executed', 'card_revealed'):
                continue
            self.opponent_plays.append(card)
            if max(0, event.get('data', {}).get('form_code') or 0) & 2:
                self.opponent_heroes.add(card)
        ages = {}
        for age, card in enumerate(reversed(self.opponent_plays)):
            if card not in ages:
                ages[card] = age
                if len(ages) == 8:
                    break
        for i, (card, since) in enumerate(ages.items()):
            arrays['opp_seen_card'][i] = self.token(card)
            arrays['opp_seen_float'][i] = max(0, 4 - since) / 4, since / 8, self.costs.get(card, 0) / 10
        for i, card in enumerate(sorted(self.opponent_heroes)[:2]):
            arrays['opp_hero_card'][i] = self.token(card)
