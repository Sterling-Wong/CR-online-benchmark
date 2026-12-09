"""Fixed-input and seat visibility regressions against the real CRForge runtime."""

import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from engine.match import Game, GameIllegalAction
from engine.runtime import DATA_VERSION, distribution_path
from engine.season import load_season


FIXTURE = json.loads(Path(__file__).with_name('crforge-regression.json').read_bytes())
WAIT = {'kind': 'wait'}
FIXTURE_STEP = {
    100: (
        {'kind': 'play_card', 'hand_slot': 1, 'target_grid': [6, 11]},
        {'kind': 'play_card', 'hand_slot': 2, 'target_grid': [11, 20]},
    ),
    125: (WAIT, {'kind': 'activate_ability', 'source_entity': 6, 'ability_id': 'Knight_hero_Ability'}),
}


def fixed_replay():
    digest = hashlib.sha256()
    with Game(*FIXTURE['opening_decks'], 160635801, episode_id='fixed-seed') as game:
        while game.result() is None:
            left, right = game.views()
            if left['tick'] <= 450:
                payload = json.dumps((left, right), sort_keys=True, separators=(',', ':'), allow_nan=False)
                digest.update(payload.encode('utf-8') + b'\n')
            game.step(*FIXTURE_STEP.get(left['tick'], (WAIT, WAIT)))
        result = game.result()
    return digest.hexdigest(), result


@unittest.skipUnless((distribution_path() / 'build.json').is_file(), 'Build the pinned CRForge runtime first')
class CRForgeRegression(unittest.TestCase):
    def test_two_sides_and_short_tick_limit(self):
        with Game('p01', 'p02', 42, max_ticks=12) as game:
            left, right = game.views()
            self.assertEqual((left['version'], right['version']), ('observation.v1', 'observation.v1'))
            self.assertEqual([len(view['towers']) for view in (left, right)], [6, 6])
            self.assertEqual([tower['position'] for tower in left['towers']],
                             [tower['position'] for tower in right['towers']])
            self.assertNotIn('hand', left['players'][1])
            self.assertNotIn('deck', right['players'][0])
            with self.assertRaises(GameIllegalAction) as fault:
                game.step(WAIT, {'kind': 'play_card', 'hand_slot': True, 'target_grid': [0, 0]})
            self.assertEqual(fault.exception.owner, 1)
            self.assertEqual(game.views()[0]['tick'], 0)
            for _ in range(3):
                game.step(WAIT, WAIT)
            self.assertEqual(game.result()['tick'], 12)
            self.assertEqual(game.result()['finish'], 'tick_limit')
            self.assertFalse(game.result()['complete'])

    def test_worker_uses_frozen_decks_and_settings(self):
        from referee.battle import PROTOCOL, run

        season = load_season()
        frozen_decks = [season['decks'][name] for name in ('p08', 'p12')]
        spec = {
            'deck_ids': ['p01', 'p02'],
            'decks': frozen_decks,
            'seed': 42,
            'settings': {**season['settings'], 'decision_ticks': 3, 'max_ticks': 7},
            'bots': [{'entrypoint': 'bot.py'}, {'entrypoint': 'bot.py'}],
        }
        job = {'spec': spec, 'image': None, 'packages': ['a', 'b'], 'containers': ['a', 'b']}
        observed = [[], []]

        class WaitSeat:
            diagnostics = b''

            def __init__(self, owner, *_, **kwargs):
                self.owner = owner

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

            def exchange(self, request, *_timeouts, **_options):
                if request['type'] == 'start':
                    return {'type': 'ready', 'protocol': PROTOCOL}
                observation = request['observation']
                player = observation['players'][self.owner]
                observed[self.owner].append((observation['tick'], tuple(player['deck'])))
                return {'type': 'action', 'protocol': PROTOCOL, 'action': WAIT}

        with TemporaryDirectory() as folder, patch('referee.battle.Seat', WaitSeat), patch(
            'engine.season.load_season', side_effect=AssertionError('worker read live season')
        ):
            with self.assertRaisesRegex(RuntimeError, 'engine stopped before a terminal outcome'):
                run(job, Path(folder))

        for seat, deck in enumerate(frozen_decks):
            expected_cards = tuple(card['d'] for card in deck['sp'])
            self.assertEqual(observed[seat], [(tick, expected_cards) for tick in (0, 3, 6)])

    def test_s1_openings(self):
        season = load_season()
        panel = list(season['decks'])
        self.assertEqual(panel, [f'p{rank:02d}' for rank in range(1, 25)])
        from itertools import combinations
        from referee.deckbuild import load_rules

        bases = [{card['d'] for card in deck['sp']} for deck in season['decks'].values()]
        self.assertEqual(len(set.union(*bases)), 106)
        self.assertEqual(len(set.union(*bases).intersection(load_rules()['champions'])), 5)
        self.assertEqual(max(len(left & right) for left, right in combinations(bases, 2)), 4)
        self.assertEqual(len({(r['d'], r.get('el', 0)) for d in season['decks'].values() for r in d['sp']}), 122)
        for deck_a, deck_b in zip(panel, panel[::-1], strict=True):
            with self.subTest(deck_a=deck_a, deck_b=deck_b), Game(deck_a, deck_b, 42, max_ticks=5) as game:
                for seat, view in enumerate(game.views()):
                    own = view['players'][seat]
                    entries = season['decks'][(deck_a, deck_b)[seat]]['sp']
                    self.assertEqual(own['deck'], tuple(card['d'] for card in entries))
                    self.assertTrue(all(tower['tower_troop_id'] == 159000000 for tower in view['towers']
                                        if tower['tower_kind'] != 'king'))
                    self.assertEqual({state['card_id'] for state in own['evolution_runtime_states']},
                                     {card['d'] for card in entries if card.get('el') == 1})
                game.step(WAIT, WAIT)

    def test_projectile_spawned_hero_keeps_its_own_ability(self):
        plays = {100: 0, 120: 1, 140: 0, 180: 0}
        with Game('p17', 'p17', 160635801, max_ticks=270) as game:
            while game.result() is None:
                own, opponent = game.views()
                tick = own['tick']
                action = WAIT
                if tick in plays:
                    action = {'kind': 'play_card', 'hand_slot': plays[tick], 'target_grid': [2, 3]}
                if tick == 240:
                    ability, = own['players'][0]['ability_runtime_states']
                    source = ability['source_entity']
                    self.assertEqual(ability['ability_id'], 'BarbLogHeroAbility')
                    self.assertEqual(ability['attributes']['source_card_id'], 28000015)
                    self.assertIn(source, own['action_mask']['ability_sources'])
                    self.assertNotIn('ability_runtime_states', opponent['players'][0])
                    action = {'kind': 'activate_ability', 'source_entity': source, 'ability_id': ability['ability_id']}
                game.step(action, WAIT)
            receipt = game.result()['command_attempts'][-1]
            self.assertEqual((receipt['kind'], receipt['due'], receipt['status']),
                             ('activate_ability', 260, 'executed'))

    def test_fixed_sequence_public_views_actions_and_terminal(self):
        trace_sha256, result = fixed_replay()
        self.assertEqual(result['content_version'], DATA_VERSION)
        self.assertTrue(result['complete'])
        self.assertEqual(result['finish'], 'terminal')
        self.assertEqual([(item['kind'], item['owner'], item['due'], item['status'])
                          for item in result['command_attempts']],
                         [('play_card', 0, 120, 'executed'),
                          ('play_card', 1, 120, 'executed'),
                          ('activate_ability', 1, 145, 'executed')])
        expected = json.loads(Path(__file__).with_name('crforge-regression.json').read_bytes())
        self.assertEqual(trace_sha256, expected['public_trace_sha256'])
        self.assertEqual({key: result[key] for key in ('tick', 'winner', 'crowns')}, expected['terminal'])


if __name__ == '__main__':
    unittest.main()
