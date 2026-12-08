"""Seat-visible CRForge observations for external policies."""

from .catalog import area_has_public_body
from .contracts.action_contracts import ActionKind, ActionV1, PendingActionV1
from .contracts.arena import native_building_footprint
from .contracts.battle_state_contracts import (
    ENTITY_RUNTIME_SEMANTIC_FIELDS, PLAYER_RUNTIME_SEMANTIC_FIELDS,
)
from .contracts.contract_base import SemanticProvenanceV1
from .contracts.observation_contracts import OBSERVATION_VERSION
from .contracts.runtime_contracts import (
    ABILITY_RUNTIME_STATE_FIELDS, ABILITY_RUNTIME_STATE_VERSION, EvolutionRuntimeStateV1,
)

from .catalog import load_catalog, evolution_states


def _evidence(fields, tick, observed):
    return SemanticProvenanceV1(
        field_evidence={name: 'native_derived' if name in observed else 'unknown' for name in sorted(fields)},
        source_fields={name: (source,) for name, source in observed.items()},
        observed_tick=tick,
    ).to_dict()


def _ability(state, tick):
    evidence = state['provenance']['source_fields']
    return dict(state, version=ABILITY_RUNTIME_STATE_VERSION, provenance=_evidence(
        ABILITY_RUNTIME_STATE_FIELDS, tick, {name: sources[0] for name, sources in evidence.items()},
    ))


def _point(schema, owner, x, y):
    return schema.width_units - x if owner == 0 else x, schema.height_units - y if owner == 1 else y


def _hands(match, owner, hand, mask, cards):
    slots, runtime, placements = {}, {}, {}
    forms = match.field(owner, 'hand_form')
    evidence = mask['placement_masks']
    mirror = cards.get('Mirror')
    for slot, card in enumerate(hand):
        if card is None:
            continue
        key = str(slot)
        slots[str(card)] = slot
        state = dict(hand_slot=slot, visible_card_id=card, form_code=int(forms[slot]))
        if (entry := evidence.get(key)) is not None:
            state['effective_cost'] = entry['effective_cost']
            if mirror and card == mirror[0] and mask['hand_slots'][slot]:
                selected = match.environment.moonlightMirror(owner, slot)
                if selected is not None:
                    repeated = cards.get(str(selected.root()))
                    if repeated is not None:
                        state.update(effective_card_id=repeated[0], form_code=int(selected.form()))
            placement = {**entry, **state}
            footprint = native_building_footprint({'card_id': state.get('effective_card_id', card)})
            if footprint is not None:
                placement.update(footprint_width_tiles=footprint.width_tiles, footprint_height_tiles=footprint.height_tiles,
                                 model_subcell_offset=footprint.model_subcell_offset)
            placements[key] = placement
        runtime[key] = state
    return {'hand_slot_by_card': slots, 'hand_runtime_by_slot': runtime}, placements


def _evolutions(match, owner, deck):
    return tuple(EvolutionRuntimeStateV1(
        card_id=state['card_id'], deck_slot=deck.index(state['card_id']),
        phase='ready' if state['ready'] else 'cycling', ready=state['ready'],
        cycle_required=state['cycle_required'], deployments_in_cycle=state['deployments_in_cycle'],
        cycle_remaining=max(0, state['cycle_required'] - state['deployments_in_cycle']),
    ).to_dict() for state in evolution_states(match, owner))


def _pending(match, owner):
    for (seat, _), attempt in match.pending.items():
        if seat != owner:
            continue
        metadata = {'effective_cost': attempt['effective_cost']}
        if attempt['kind'] == ActionKind.ACTIVATE_ABILITY.value:
            action = ActionV1(owner, ActionKind.ACTIVATE_ABILITY, source_entity=attempt['source_entity'],
                              ability_id=attempt['ability_id'], metadata=metadata)
        else:
            action = ActionV1.play(owner, attempt['hand_slot'], tuple(attempt['target_grid']),
                                   card_id=attempt['card'], metadata=metadata)
        yield PendingActionV1(action, attempt['requested_tick'], attempt['due'] + 1).to_dict()


class PublicSeatView:
    def __init__(self, owner):
        self.owner = owner
        self._attempt_cursor = 0
        self._own_unresolved = []
        self._seen_cards = set()
        self._seen_points = set()
        self._revealed = set()
        self._event_tick = None
        self._events = []

    def view(self, boundary):
        owner = self.owner
        match = boundary.match
        base = boundary.base_view(owner)
        schema = match.schema
        cards, objects, modes, timelines = load_catalog(match.tables)
        players = [dict(player) for player in base['players']]
        own = players[owner]
        deck = own['deck']
        preview = own['next_card']
        raw_hand = own['hand']
        mask = dict(boundary.action_mask(owner))
        own['metadata'], mask['placement_masks'] = _hands(match, owner, raw_hand, mask, cards)
        own['hand'] = tuple(card for card in own['hand'] if card is not None)
        own['cycle'] = () if preview is None else (preview,)
        active = tuple(_ability(state, match.tick) for state in boundary.public_abilities(owner))
        own['ability_runtime_states'] = active
        evolutions = _evolutions(match, owner, deck)
        own['evolution_runtime_states'] = evolutions
        observed = {}
        if active:
            observed['ability_runtime_states'] = 'crforge.ability_state'
        if evolutions:
            observed['evolution_runtime_states'] = 'crforge.deck_evolution'
        own['runtime_provenance'] = _evidence(PLAYER_RUNTIME_SEMANTIC_FIELDS, match.tick, observed)
        by_id = {row['entity_id']: row for row in (*base['towers'], *base['entities'])}
        towers, entities = [], []
        for row in match.observation_rows(owner):
            def read(name):
                return int(row[schema.entity[name]])

            item = dict(by_id[read('id')])
            side, name = item['owner'], item['name']
            flags, kind = read('flags'), read('kind')
            tower = kind == schema.kinds['tower']
            character = kind == schema.kinds['character']
            area = kind == schema.kinds['area']
            if (name is None or side not in (0, 1)
                    or character and side != owner and flags & (schema.flags['hidden'] | schema.flags['invisible'])):
                continue
            building = bool(flags & schema.flags['building'])
            table = ('buildings' if building else 'characters') if character or tower else (
                'area_effect_objects' if area else 'projectiles')
            asset, data = objects.get((table, name), (None, {}))
            if (character or tower) and asset is None:
                alternate = 'characters' if building else 'buildings'
                asset, data = objects.get((alternate, name), (None, {}))
            if area and not area_has_public_body(data):
                continue
            alive = bool(flags & schema.flags['alive'])
            item['native_data_global_id'] = asset
            if tower:
                king = bool(flags & schema.flags['king'])
                troop = match.payload['battle'][f'deck{side}']['sc'][0]['d']
                item.update(active=alive, hitpoints=item['hitpoints'] if alive else 0,
                            tower_kind='king' if king else ('princess_left' if item['position'][0] < schema.width_units // 2
                                                           else 'princess_right'),
                            tower_troop_id=None if king else troop)
                towers.append(item)
            elif alive:
                item['entity_kind'] = ('building' if building else 'character') if character else (
                    'area' if area else 'projectile')
                observed = {}
                if character and (remaining := read('deploy_ms')) >= 0:
                    item['deployment_runtime'] = dict(version='deployment-runtime.v1',
                        phase='deploying' if remaining else 'active', remaining_native_ms=remaining,
                        remaining_wall_ms=None, configured_deploy_time_ms=None, observed_step_native_ms=None,
                        observed_tick=match.tick, complete=False)
                    observed['deployment_runtime'] = 'crforge.entity.deploy_ms'
                shield = read('shield') if character else schema.unknown
                item['shield'] = shield if shield >= 0 else None
                if not character:
                    item.update(hitpoints=None, max_hitpoints=None)
                if not character and not area:
                    aim = read('aim_x'), read('aim_y')
                    if schema.unknown not in aim:
                        item['visible_aim'] = _point(schema, owner, *aim)
                item['runtime_provenance'] = _evidence(ENTITY_RUNTIME_SEMANTIC_FIELDS, match.tick, observed)
                entities.append(item)
        by_side = {side: tuple(row['entity_id'] for row in towers if row['owner'] == side) for side in (0, 1)}
        for side, player in enumerate(players):
            player['tower_ids'] = by_side[side]
        timeline = timelines[modes[match.payload['battle']['gamemode']]]
        bar = int(match.field(owner, 'full_bar_ms'))
        if not bar:
            bar = timeline['ElixirFullBarMS'][0]
        self._read_events(match, cards)
        elixir = int(match.field(owner, 'elixir'))
        reserved = int(match.field(owner, 'elixir_reserved'))
        scale = schema.scales['elixir_scale']
        mask['reasons'] = {'effective_elixir': max(0, elixir - reserved) / scale, 'reserved_elixir': reserved / scale}
        mask['kinds'] = {
            ActionKind.WAIT.value: True,
            ActionKind.PLAY_CARD.value: any(mask['hand_slots']),
            ActionKind.ACTIVATE_ABILITY.value: bool(mask['ability_sources']),
        }
        return dict(base, version=OBSERVATION_VERSION, players=players, towers=towers, entities=entities,
                           action_mask=mask, events=tuple(self._events), pending_actions=tuple(_pending(match, owner)),
                           phase='overtime' if match.field(owner, 'overtime') else 'normal',
                           time={'elapsed_ms': match.tick * schema.scales['ms_per_tick'],
                                 'remaining_ms': int(match.field(owner, 'section_left_ms')),
                                 'elixir_multiplier': timeline['ElixirFullBarMS'][0] / bar},
                    metadata={**base['metadata'], 'public_area_runtime': {}})

    def _read_events(self, match, cards):
        if self._event_tick == match.tick:
            return
        owner = self.owner
        schema = match.schema
        self._own_unresolved.extend(attempt for attempt in match.attempts[self._attempt_cursor:]
                                    if attempt['owner'] == owner)
        self._attempt_cursor = len(match.attempts)
        pending = []
        for attempt in self._own_unresolved:
            if 'status' not in attempt:
                pending.append(attempt)
                continue
            ability = attempt['kind'] == ActionKind.ACTIVATE_ABILITY.value
            point = attempt.get('submitted_point')
            executed = attempt['status'] == 'executed'
            source = attempt.get('source_entity') if ability else None
            ability_id = attempt.get('ability_id') if ability else None
            form = attempt.get('form_code')
            if executed:
                data = {'kind': attempt['kind']}
                if ability:
                    data['ability_id'] = ability_id
                elif form is not None:
                    data['form_code'] = form
                if attempt.get('mirror_root') in cards:
                    data.update(visible_card_id=attempt['card'], effective_card_id=cards[attempt['mirror_root']][0],
                                effective_cost=attempt['effective_cost'])
                self._events.append(dict(tick=attempt['due'] + 1, owner=owner, card_id=attempt['card'], position=point,
                    entity_id=source, event_type='ability_activation' if ability else 'action_executed',
                    data=data))
        self._own_unresolved = pending

        # Opponent orders become visible through the upstream seat export. A spell
        # can expose its card before the screen reveals the target.
        fields = ('enemy_play_card', 'enemy_play_cast', 'enemy_play_ticks', 'enemy_play_form',
                  'enemy_play_x', 'enemy_play_y',
                  'enemy_play_flags')
        rows = list(zip(*(match.field(owner, name) for name in fields), strict=True))
        count = int(match.field(owner, 'enemy_play_count'))
        for offset in reversed(range(min(count, len(rows)))):
            index = count - offset - 1
            card, cast, age, form, x, y, flags = map(int, rows[offset])
            if card == schema.unknown or not (flags & schema.play_flags['card_shown']):
                continue
            name = match.vector.vocabulary[card]
            spec = cards.get(name)
            if spec is None:
                continue
            card_id, _ = spec
            point = _point(schema, owner, x, y) if flags & schema.play_flags['point_shown'] else None
            first_reveal = index not in self._seen_cards
            if first_reveal:
                self._seen_cards.add(index)
                data = {'kind': ActionKind.PLAY_CARD.value, 'native_event_id': f'crforge.enemy.{index}'}
                if form >= 0:
                    data['form_code'] = form
                event_type = 'action_executed'
                if name == 'Mirror':
                    copied = cards.get(match.vector.vocabulary[cast]) if cast >= 0 else None
                    if copied is None or copied[0] not in self._revealed or copied[1] is None:
                        # The cast may disclose its visual variant instead of a
                        # proven base card and spend. Keep only the fact revealed.
                        event_type = 'card_revealed'
                    else:
                        data.update(visible_card_id=card_id, effective_card_id=copied[0],
                                    effective_cost=copied[1] + 1)
                self._revealed.add(card_id)
                self._events.append(dict(tick=match.tick, owner=1 - owner, card_id=card_id, position=point,
                                         event_type=event_type, data=data))
            if point is not None and index not in self._seen_points:
                self._seen_points.add(index)
                if not first_reveal:
                    self._events.append(dict(
                        tick=match.tick, owner=1 - owner, card_id=card_id, position=point,
                        event_type='action_position_revealed',
                        data={'native_event_id': f'crforge.enemy.{index}'},
                    ))
        self._event_tick = match.tick
