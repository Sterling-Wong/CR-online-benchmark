"""Read public CRForge row identities and the static facts used by the observation."""

from functools import lru_cache
import json
from pathlib import Path


@lru_cache(maxsize=1)
def public_identities():
    return json.loads(Path(__file__).with_name('public-identities.json').read_bytes())


@lru_cache(maxsize=4)
def load_catalog(tables):
    def read(name):
        return json.loads((tables / (name + '.json')).read_bytes())

    cards = {}
    for name in ('spells_characters', 'spells_buildings', 'spells_other'):
        table = read(name)
        for row_name, row in table['rows'].items():
            identity = int(table['id']) * 1_000_000 + row['index']
            cards[row_name] = identity, row['columns'].get('ManaCost')
    projectile_ids = public_identities()['projectile']
    objects = {}
    for name in ('characters', 'buildings', 'projectiles', 'area_effect_objects'):
        for row_name, row in read(name)['rows'].items():
            identity = projectile_ids.get(row_name) if name == 'projectiles' else row.get('global_id')
            objects[name, row_name] = identity, row['columns']
    modes_table = read('game_modes')
    modes = {int(modes_table['id']) * 1_000_000 + row['index']: row['columns']['BattleTimeline']
             for row in modes_table['rows'].values()}
    timelines = {name: row['columns'] for name, row in read('battle_timelines')['rows'].items()}
    return cards, objects, modes, timelines


def evolution_states(match, owner):
    deck = match.deck_ids[owner]
    requirements = match.environment.moonlightEvolutionRequirements(owner)
    counts = match.field(owner, 'deck_evolution')
    return tuple(dict(card_id=card, ready=int(count) >= int(need), deployments_in_cycle=int(count), cycle_required=int(need))
                 for card, need, count in zip(deck, requirements, counts, strict=True) if need > 0 and count >= 0)


def area_has_public_body(record):
    """Identify area effects with their own world effect or sprite."""
    return (any(record.get(key) for key in ('ScaledEffect', 'OneShotEffect', 'LoopingEffect'))
            or bool(record.get('FileName') and record.get('ExportName')))
