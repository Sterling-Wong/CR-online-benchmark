"""Openings for the S1 preview deck pool."""

from copy import deepcopy
import json

from .runtime import ENGINE, ROOT


SEASON_PATH = ROOT / 'seasons/s1-preview/decks.json'
RANKED_MODE = (72000464, 54000163)


def load_season():
    config = json.loads(SEASON_PATH.read_bytes())
    if config['schema'] != 'cr-arena.decks.v1' or not config['decks']:
        raise ValueError(f'Expected a nonempty cr-arena.decks.v1 configuration at {SEASON_PATH}')
    return config


def load_decks():
    return load_season()['decks']


def is_ranked_mode(battle):
    return (battle['gamemode'], battle['arena']) == RANKED_MODE


def policy_decks(payload):
    battle = payload['battle']
    return battle['deck0']['sp'], battle['deck1']['sp']


def _deck_entry(deck):
    cards, towers = deck['sp'], deck['sc']
    if len(cards) != 8 or len({card['d'] for card in cards}) != 8 or len(towers) != 1:
        raise ValueError('Each deck needs eight unique cards and one tower troop')
    if any(type(row['d']) is not int or type(row['l']) is not int
           or not 0 <= row['l'] < 16 for row in (*cards, *towers)):
        raise ValueError('Invalid CRForge card identity or relative level')
    tower = {'c': 0, 't': 0, 'newf': False, 'newu': False, **towers[0]}
    return {'sp': deepcopy(cards), 'sc': [tower], 'hdr': 'BD01'}


def opening(deck_a, deck_b, settings):
    if settings['mode'] != 'ranked':
        raise ValueError('S1 preview requires the ranked timeline and mode')
    document = json.loads((ENGINE / 'ranked-opening.json').read_bytes())
    battle = document['battle']
    battle['lvlcap'] = settings['card_level']
    for owner, deck in enumerate((deck_a, deck_b)):
        battle[f'deck{owner}'] = _deck_entry(deck)
        battle['hbd'][owner]['kt'] = settings['king_level']
    return document
