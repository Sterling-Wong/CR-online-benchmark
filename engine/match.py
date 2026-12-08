"""Translate MoonlightCR policy boundaries to CRForge's own environment API."""

from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path

from .contracts.action_contracts import ActionKind, ActionV1

from . import OBSERVATION_INTERVAL_TICKS
from .season import policy_decks
from .actions import action_mask, encode_action, legal_actions
from .runtime import (
    CONTENT_SHA, DATA_VERSION, check_version, env_path, tables_path, validate_bridge,
)


@dataclass(frozen=True, slots=True)
class MatchVector:
    vector: object
    tables: Path
    placed: object
    entity_rows: object


@contextmanager
def open_vector(ticks):
    tables, install = tables_path(), env_path()
    validate_bridge(install)
    try:
        from crforge_env import LadderConfig, VectorBattle
        from crforge_env.fields import Registry
    except ModuleNotFoundError as error:
        raise RuntimeError('Install requirements and build CRForge. See engine/README.md.') from error
    with VectorBattle(1, threads=1, install=install, tables=tables, fields=True,
                      config=LadderConfig(decision_ticks=1, max_ticks=ticks)) as vector:
        check_version(vector.data_version, vector.content_sha)
        if (vector.schema.cols, vector.schema.rows, vector.schema.hand_slots) != (18, 32, 4):
            raise ValueError('CRForge arena and hand dimensions differ from the MoonlightCR action contract')
        vector.set_autoreset(False)
        registry = Registry.from_metadata(vector.metadata['fields'])
        placed = registry.view(vector.fields, ('own.plays.count', 'own.plays.ticks', 'own.plays.card'))
        entity_rows = registry.view(vector.fields, ('entity.visible', 'entity.kind', 'entity.id', 'entity.battle_id'))
        yield MatchVector(vector, tables, placed, entity_rows)


class CRForgeMatch:
    def __init__(self, payload, *, seed, ticks, decision_ticks, episode_id):
        if payload.get('cmd') != []:
            raise ValueError('Policy matches need an empty opening command list. Use CRForge replay for recorded commands.')
        if type(seed) is not int or not -(2**31) <= seed < 2**31:
            raise ValueError('CRForge match seed must be a signed 32-bit integer')
        if type(ticks) is not int or ticks < 1:
            raise ValueError('CRForge match tick limit must be positive')
        self.payload = {**payload, 'rndSeed': seed, 'endTick': ticks}
        self.episode_id = episode_id
        self.ticks = ticks
        self.tick = 0
        self.ended = False
        self.pending = {}
        self.attempts = []
        self.index = 0
        self.decision_ticks = decision_ticks
        self.activity = [dict(plays=0, abilities=0, first_tick=None) for _ in range(2)]

    @contextmanager
    def open(self):
        with open_vector(self.ticks) as session:
            vector, self.tables = session.vector, session.tables
            self.vector = vector
            self.schema = vector.schema
            vector.start_from_replay(self.index, self.payload, 0)
            self.environment = vector._env.env(self.index)
            self.battle = self.environment.battle()
            self.logic_match = self.battle.getMatch()
            self.environment.moonlightObserveSpawns()
            self.placed = session.placed
            self.entity_rows = session.entity_rows
            self.own_deployments = [{}, {}]
            self.deployed_units = {}
            self._play_cursor = 0
            self.public_seats = {}
            self.deck_ids = tuple(tuple(card['d'] for card in deck) for deck in policy_decks(self.payload))
            self.card_ids = {
                int(vocabulary_id): card_id
                for owner, deck in enumerate(self.deck_ids)
                for vocabulary_id, card_id in zip(self.field(owner, 'deck'), deck, strict=True)
            }
            if len(self.card_ids) != len(set().union(*self.deck_ids)):
                raise ValueError('CRForge replay deck IDs could not be mapped to the policy deck')
            yield self

    def field(self, owner, name):
        return self.schema.field(self.vector.observations[self.index, owner], name)

    def observation_rows(self, owner):
        return self.schema.entities(self.vector.observations[self.index, owner])

    def index_deployed_units(self):
        """Bind direct creations to a play ordinal, without reading its card or deck."""
        plays = self.battle.getPlays()
        cursor = self._play_cursor
        while cursor < plays.size():
            play = plays.get(cursor)
            units = play.units()
            if any(unit.getId() == 0 for unit in units):
                break
            for unit in units:
                index = int(unit.getDeployIndex())
                if index >= 0:
                    self.deployed_units[int(unit.getId())] = int(play.side()), index
            cursor += 1
        self._play_cursor = cursor

    def index_own_plays(self, owner):
        history = self.own_deployments[owner]
        count = int(self.placed['own.plays.count'][self.index, owner])
        for offset, token in enumerate(self.placed['own.plays.card'][self.index, owner, :count]):
            if (card := self.card_ids.get(int(token))) is not None:
                history[count - offset - 1] = card
        return history

    def next_boundary(self):
        if self.ended or self.vector.dones[self.index] or self.tick >= self.ticks:
            return None
        return MatchBoundary(self)

    def _read_tick(self):
        if fault := self.vector.fault(self.index):
            raise RuntimeError(f'CRForge {fault.kind} at tick {self.tick}: {fault.message}')
        self.tick = self.vector.info(self.index)['tick']

    def read_idle_step(self, count):
        before = self.tick
        self._read_tick()
        self.ended = bool(self.logic_match.isEnded())
        stopped = self.ended or self.vector.dones[self.index]
        if not before < self.tick <= before + count or (not stopped and self.tick != before + count):
            raise RuntimeError(f'CRForge idle step advanced {self.tick - before} of {count} ticks at {before}')

    def advance(self, choices):
        for owner, (_, evidence) in choices.items():
            pending = (owner, evidence['due'])
            if pending in self.pending:
                raise ValueError('CRForge received two actions for the same seat and execution tick')
            self.attempts.append(evidence)
            self.pending[pending] = evidence
        steps = min(self.decision_ticks, self.ticks - self.tick)
        if steps > 1 and not self.pending:
            self.vector.actions[self.index] = self.schema.wait
            self.vector._env.moonlightIdleStep([self.index], steps)
            self.read_idle_step(steps)
            return
        for _ in range(steps):
            submitted = {}
            self.vector.actions[self.index] = self.schema.wait
            for owner, (action, evidence) in choices.items():
                if evidence['touch_tick'] != self.tick:
                    continue
                if evidence['kind'] == ActionKind.ACTIVATE_ABILITY.value:
                    source = int(self.field(owner, 'ability_unit')[evidence['controller_slot'] - 1])
                    if source != evidence['source_entity']:
                        self.resolve(owner, evidence['due'], 'ability_source_changed_before_touch')
                        continue
                else:
                    slot = evidence['hand_slot']
                    card = int(self.field(owner, 'hand_card')[slot])
                    if self.card_ids.get(card) != evidence['card']:
                        self.resolve(owner, evidence['due'], 'card_changed_before_touch')
                        continue
                    form = int(self.field(owner, 'hand_form')[slot])
                    if form >= 0:
                        evidence['form_code'] = form
                    if mirror := self.environment.moonlightMirror(owner, slot):
                        evidence.update(mirror_root=str(mirror.root()), form_code=int(mirror.form()),
                                        effective_cost=int(mirror.cost()))
                self.vector.actions[self.index, owner] = action
                submitted[owner] = evidence
            commands = self.battle.getCommands() if submitted else None
            start = commands.size() if commands is not None else 0
            self.vector.step()
            before = self.tick
            self._read_tick()
            if self.tick != before + 1:
                raise RuntimeError(f'CRForge did not advance exactly one tick at {before}')
            if commands is not None:
                for index in range(start, commands.size()):
                    command = commands.get(index)
                    evidence = submitted[int(command.side())]
                    if int(command.tick()) != evidence['due']:
                        raise RuntimeError('CRForge queued a command for a different execution tick')
                    evidence['submission_order'] = index
                    if evidence['kind'] == ActionKind.PLAY_CARD.value:
                        evidence['submitted_point'] = (int(command.x()), int(command.y()))
            for owner in (0, 1):
                placed = int(self.placed['own.plays.count'][self.index, owner])
                activity = self.activity[owner]
                if owner in submitted and (giving_refusal := self.field(owner, 'last_refusal')):
                    giving_due = submitted[owner]['due']
                    self.resolve(owner, giving_due, 'refused_at_giving', int(giving_refusal))
                due = before
                if (pending := self.pending.get((owner, due))) is not None:
                    if pending['kind'] == ActionKind.ACTIVATE_ABILITY.value:
                        self.resolve_ability(owner, due)
                    elif placed > activity['plays']:
                        self.resolve(owner, due, 'executed')
                    else:
                        reason = int(self.field(owner, 'last_run_refusal'))
                        status = 'refused_at_run' if reason else 'execution_unverified'
                        self.resolve(owner, due, status, reason)
                if placed > activity['plays'] and activity['first_tick'] is None:
                    activity['first_tick'] = self.tick - int(self.placed['own.plays.ticks'][self.index, owner, 0])
                activity['plays'] = placed
            self.ended = bool(self.logic_match.isEnded())
            if self.ended or self.vector.dones[self.index]:
                for owner, due in list(self.pending):
                    self.resolve(owner, due, 'episode_end_before_execution')
                break

    def resolve_ability(self, owner, due):
        for use in reversed(self.battle.getAbilityUses()):
            if use.tick() < due:
                break
            if use.tick() == due and use.side() == owner:
                reason = int(use.outcome().code())
                if reason:
                    return self.resolve(owner, due, 'refused_at_run', reason)
                self.activity[owner]['abilities'] += 1
                return self.resolve(owner, due, 'executed')
        return self.resolve(owner, due, 'execution_unverified')

    def resolve(self, owner, due, status, refusal=None):
        evidence = self.pending.pop((owner, due))
        evidence.update(status=status)
        if refusal:
            evidence['refusal_code'] = refusal

    def end(self):
        result = self.vector.info(self.index)
        winner = int(self.logic_match.getWinner()) if self.ended else None
        if self.ended and winner not in (-1, 0, 1):
            raise ValueError('Unknown CRForge match outcome')
        self.finished = dict(complete=self.ended, winner=winner,
                             tick=self.tick, duration_tick=self.tick, activity=self.activity,
                             crowns=[result['crowns_0'], result['crowns_1']],
                             finish='terminal' if self.ended else 'tick_limit',
                             command_attempts=self.attempts, content_version=DATA_VERSION,
                             content_sha=CONTENT_SHA)

    def result(self):
        return self.finished


class MatchBoundary:
    def __init__(self, match):
        self.match = match
        self.tick = match.tick
        self.choices = {}
        self.views = {}
        self._base_views = {}
        self._abilities = {}
        self.legals = {}
        self._observed = {}

    def observed_entities(self, owner):
        """Resolve entities with a row in the current seat projection to live records."""
        if owner not in self._observed:
            fields, index = self.match.entity_rows, self.match.index
            # Visibility alone also covers entities beyond the seat buffer's cap.
            visible = (fields['entity.visible'][index, owner] != 0) & (fields['entity.kind'][index, owner] != 0)
            local_ids = fields['entity.id'][index, owner, visible]
            battle_ids = fields['entity.battle_id'][index, visible]
            entities = self.match.environment.moonlightEntities(battle_ids.tolist())
            self._observed[owner] = {int(local): entity
                                     for local, entity in zip(local_ids, entities, strict=True) if entity is not None}
        return self._observed[owner]

    def ability_runtime(self, owner):
        if owner not in self._abilities:
            from .abilities import ability_runtime

            if not self._abilities:
                self.match.index_deployed_units()
            self.match.index_own_plays(owner)
            self._abilities[owner] = ability_runtime(self, owner)
        return self._abilities[owner]

    def public_abilities(self, owner):
        return self.ability_runtime(owner)[0]

    def turn(self, owner):
        if owner not in self.views:
            from .public_view import PublicSeatView

            if owner not in self.match.public_seats:
                self.match.public_seats[owner] = PublicSeatView(owner)
            self.views[owner] = self.match.public_seats[owner].view(self)
        return self.views[owner]

    def base_view(self, owner):
        if owner in self._base_views:
            return self._base_views[owner]
        match = self.match
        schema = match.schema

        def read(name):
            return match.field(owner, name)

        own = dict(owner=owner, crowns=int(read('crowns')), private_state_visible=True,
                   elixir_exact=int(read('elixir')) / schema.scales['elixir_scale'],
                   hand=tuple(match.card_ids.get(int(card)) for card in read('hand_card')),
                   next_card=match.card_ids.get(int(read('next_card'))), deck=match.deck_ids[owner])
        own['cycle'] = (own['next_card'], None, None, None)
        players = [{}, {}]
        players[owner] = own
        players[1 - owner] = dict(owner=1 - owner, crowns=int(read('crowns_enemy')), private_state_visible=False)
        towers, entities = [], []
        for row in match.observation_rows(owner):
            def value(name):
                return int(row[schema.entity[name]])

            side = value('side')
            row_id = value('row')
            x, y = value('x'), value('y')
            hp, max_hp = value('hp'), value('max_hp')
            unit = dict(entity_id=value('id'), owner=owner ^ side if side < 2 else None,
                        name=match.vector.vocabulary[row_id] if row_id >= 0 else None,
                        position=(schema.width_units - x if owner == 0 else x,
                                  schema.height_units - y if owner == 1 else y),
                        hitpoints=hp if hp != schema.unknown else None,
                        max_hitpoints=max_hp if max_hp != schema.unknown else None, visible=True)
            if value('kind') == schema.kinds['tower']:
                towers.append(unit)
            else:
                entities.append(unit)
        self._base_views[owner] = dict(
            owner=owner, tick=self.tick, episode_id=match.episode_id, tier='fair', players=players,
            towers=towers, entities=entities,
            metadata={'backend': 'crforge', 'content_version': DATA_VERSION},
        )
        return self._base_views[owner]

    def legal(self, owner):
        if owner not in self.legals:
            self.legals[owner] = legal_actions(self.match, owner, self.public_abilities(owner))
        return self.legals[owner]

    def action_mask(self, owner):
        return action_mask(self.legal(owner))

    def encode(self, owner, action):
        legal = self.legal(owner)
        ability = (self._ability(owner, action.source_entity)
                   if action.kind is ActionKind.ACTIVATE_ABILITY else None)
        return encode_action(self.match, owner, action, legal, ability_state=ability)

    def _ability(self, owner, source):
        return next((state for state in self.public_abilities(owner) if state['source_entity'] == source), None)

    def schedule(self, encoded):
        owner, command, action = encoded
        if command == self.match.schema.wait:
            return self.tick
        touch = self.tick + max(0, action.execute_offset_ticks - 1)
        due = max(touch, 1) + self.match.schema.play_delay_ticks
        evidence = dict(owner=owner, kind=action.kind.value, due=due, requested_tick=self.tick, touch_tick=touch)
        if action.kind == ActionKind.ACTIVATE_ABILITY:
            ability = self._ability(owner, action.source_entity)
            evidence.update(source_entity=action.source_entity, ability_id=action.ability_id,
                            controller_slot=ability['attributes']['controller_slot'],
                            card=ability['attributes']['source_card_id'], effective_cost=ability['elixir_cost'])
        else:
            legal = self.legal(owner)
            placement = legal.placements[action.hand_slot]
            evidence.update(hand_slot=action.hand_slot, card=placement.card_id, target_grid=action.target_grid,
                            effective_cost=placement.elixir_cost)
        self.choices[owner] = command, evidence
        return due

    def advance(self):
        self.match.advance(self.choices)


class GameIllegalAction(ValueError):
    """A bot decision was rejected by the acting seat's legal action mask."""

    def __init__(self, owner, detail):
        self.owner = owner
        super().__init__(detail)


class Game:
    """Play one seeded match with two public-policy seats."""

    def __init__(self, deck_a, deck_b, seed, *, max_ticks=None, decision_ticks=None, episode_id=None):
        from .season import load_season, opening

        season = load_season()
        settings = season['settings']
        deck_a, deck_b = tuple(season['decks'][deck] if isinstance(deck, str) else deck
                               for deck in (deck_a, deck_b))
        if decision_ticks is None:
            decision_ticks = settings['decision_ticks']
        if type(decision_ticks) is not int or not 1 <= decision_ticks <= OBSERVATION_INTERVAL_TICKS:
            raise ValueError('Preview decision interval must be 1..5 ticks')
        self._match = CRForgeMatch(
            opening(deck_a, deck_b, settings),
            seed=seed, ticks=settings['max_ticks'] if max_ticks is None else max_ticks,
            decision_ticks=decision_ticks, episode_id=str(seed) if episode_id is None else episode_id,
        )
        self._session = None
        self._boundary = None
        self._finished = None

    def __enter__(self):
        if self._session is not None:
            raise RuntimeError('Game has already been opened')
        session = self._match.open()
        session.__enter__()
        self._session = session
        try:
            self._refresh()
        except BaseException:
            import sys

            session.__exit__(*sys.exc_info())
            raise
        return self

    def __exit__(self, *exception):
        return self._session.__exit__(*exception)

    def _refresh(self):
        self._boundary = self._match.next_boundary()
        if self._boundary is None:
            self._match.end()
            self._finished = self._match.result()
            if self._finished['winner'] == -1:
                self._finished['winner'] = None

    def _require_boundary(self):
        if self._boundary is None:
            raise RuntimeError('Game has no active decision window')

    def views(self):
        self._require_boundary()
        return tuple(self._boundary.turn(owner) for owner in (0, 1))

    def _decode(self, owner, message):
        if not isinstance(message, dict):
            raise GameIllegalAction(owner, 'decision must be an object')
        kind = message.get('kind')
        if kind == 'wait' and set(message) == {'kind'}:
            return ActionV1.wait(owner)
        if kind == 'play_card' and set(message) == {'kind', 'hand_slot', 'target_grid'}:
            slot, position = message['hand_slot'], message['target_grid']
            if (type(slot) is int and 0 <= slot < 4 and isinstance(position, (tuple, list))
                    and len(position) == 2 and all(type(cell) is int for cell in position)
                    and 0 <= position[0] < 18 and 0 <= position[1] < 32):
                return ActionV1.play(owner, slot, tuple(position), execute_offset_ticks=1)
        if kind == 'activate_ability' and set(message) == {'kind', 'source_entity', 'ability_id'}:
            source, ability = message['source_entity'], message['ability_id']
            if type(source) is int and source >= 0 and isinstance(ability, str) and ability:
                return ActionV1(owner, ActionKind.ACTIVATE_ABILITY, source_entity=source,
                                ability_id=ability, execute_offset_ticks=1)
        raise GameIllegalAction(owner, 'invalid decision fields')

    def step(self, action_a, action_b):
        self._require_boundary()
        boundary = self._boundary
        decisions = []
        for owner, message in enumerate((action_a, action_b)):
            action = self._decode(owner, message)
            try:
                decisions.append(boundary.encode(owner, action))
            except ValueError as error:
                raise GameIllegalAction(owner, str(error)) from error
        for decision in decisions:
            boundary.schedule(decision)
        receipts = []
        for owner in (0, 1):
            if owner in boundary.choices:
                receipts.append(boundary.choices[owner][1])
            else:
                receipts.append(dict(owner=owner, kind='wait', requested_tick=boundary.tick, status='wait'))
        boundary.advance()
        self._refresh()
        return tuple({'status': 'queued', **entry} for entry in receipts)

    def result(self):
        return self._finished


__all__ = ['Game', 'GameIllegalAction']
