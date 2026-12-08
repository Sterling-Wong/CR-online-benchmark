"""Run real CRForge PUBLIC parity and the local rule-bot grading matrix.

Run from the repository root with `python -m tests.preview_validation`.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
from pathlib import Path
from statistics import mean
from time import perf_counter_ns

from engine.match import Game
from engine.season import load_season
from referee.evaluate import evaluate
from referee.packages import directory
from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from workspace.sdk.cr_benchmark import bitmap_cells, encode_message, events_since, legal_cells, play, wait


ROOT = Path(__file__).resolve().parents[1]


def summary(values):
    ordered = sorted(values)
    return {'mean': mean(ordered), 'p95': ordered[int(0.95 * (len(values) - 1))], 'max': ordered[-1]}


def protocol_run(config):
    """Inspect the actual seat view and wire encoding throughout one match."""
    deck = tuple(config['decks'])[:2]
    seed = config['seeds'][0]
    timings = {key: [] for key in ('wire_bytes', 'project_ns', 'encode_ns', 'decode_ns')}
    total_cells, unknown_values, delayed_reveals = 0, 0, 0
    digest = sha256()
    seats = [SeatProtocol(i) for i in range(2)]
    events = [[], []]
    with Game(*deck, seed=seed) as game:
        while game.result() is None:
            actions = []
            for owner, raw in enumerate(game.views()):
                begin = perf_counter_ns()
                compact = seats[owner].observation(raw)
                projected = perf_counter_ns()
                wire = encode_message({'type': 'observe', 'protocol': PROTOCOL, 'observation': compact})
                encoded = perf_counter_ns()
                read = json.loads(wire)['observation']
                decoded = perf_counter_ns()
                timings['wire_bytes'].append(len(wire))
                timings['project_ns'].append(projected - begin)
                timings['encode_ns'].append(encoded - projected)
                timings['decode_ns'].append(decoded - encoded)
                digest.update(wire)

                placements = raw['action_mask']['placement_masks']
                for slot, entry in read['action_mask']['placement_masks'].items():
                    cells = bitmap_cells(entry['bitmap'])
                    assert cells == placements[slot]['row_major'], (owner, raw['tick'], slot)
                    total_cells += sum(len(row) for row in cells)
                for source, projected_entity in zip(raw['towers'] + raw['entities'],
                                                    read['towers'] + read['entities'], strict=True):
                    assert projected_entity['entity_id'] == source['entity_id']
                    assert tuple(projected_entity['position']) == source['position']
                    for field in ('hitpoints', 'max_hitpoints'):
                        assert projected_entity[field] == source[field]
                        unknown_values += projected_entity[field] is None
                new_events = list(events_since(read, len(events[owner])))
                for event in new_events:
                    assert event['seq'] == len(events[owner]) + 1
                    original = raw['events'][event['seq'] - 1]
                    for key in ('tick', 'event_type', 'owner', 'card_id'):
                        assert event[key] == original[key]
                    assert event.get('position') == (
                        list(original['position']) if original['position'] is not None else None)
                    if event['event_type'] == 'action_position_revealed':
                        event_id = event['data']['native_event_id']
                        assert any(previous['data'].get('native_event_id') == event_id
                                   and previous['position'] is None for previous in events[owner])
                        delayed_reveals += 1
                    events[owner].append(event)
                assert len(raw['events']) == len(events[owner])
                action = wait()
                for slot in range(4):
                    cells = list(legal_cells(read, slot))
                    if cells:
                        col, row = min(cells, key=lambda pos: abs(pos[0] - 4) + abs(pos[1] - 15))
                        action = play(slot, col, row)
                        break
                actions.append(validate_action(action, read))
            game.step(*actions)
        result = game.result()
        assert result['complete'], result
    return {'deck_ids': deck, 'seed': seed, 'messages': len(timings['wire_bytes']),
            'checked_bitmap_cells': total_cells, 'unknown_hp_values': unknown_values,
            'events': [len(log) for log in events], 'delayed_reveals': delayed_reveals,
            'result': {key: result[key] for key in ('winner', 'tick', 'crowns')},
            'wire_sha256': digest.hexdigest(), **{key: summary(values) for key, values in timings.items()}}


def grading_match(case):
    bots, decks, seed = case
    packages = [(directory(ROOT / 'bots' / bot), {}) for bot in bots]
    receipt = evaluate(packages, decks, seed, local=True)
    return {'bots': [bot['name'] for bot in receipt['spec']['bots']],
            'decks': decks, 'seed': seed, 'status': receipt['status'],
            'result': {key: receipt.get('result', {}).get(key) for key in ('winner', 'tick', 'crowns')},
            'metrics': receipt.get('metrics'), 'fault': receipt.get('fault')}


def grading_run(config, workers, deck_ids):
    cases = []
    for bots in (('mid', 'weak'), ('strong', 'mid')):
        for deck in deck_ids:
            for seed in config['seeds']:
                cases.extend((seat_order, [deck, deck], seed) for seat_order in (bots, tuple(reversed(bots))))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(grading_match, cases))


def coverage_run(config, workers):
    deck_ids = tuple(config['decks'])
    if len(deck_ids) % 2:
        raise ValueError('coverage needs an even number of deck IDs')
    cases = []
    for index, pair in enumerate(zip(deck_ids[::2], deck_ids[1::2], strict=True)):
        decks = pair if index % 2 == 0 else pair[::-1]
        seed = config['seeds'][index % len(config['seeds'])]
        for bots in (('weak', 'mid'), ('mid', 'strong'), ('strong', 'weak')):
            cases.append((bots, decks, seed))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(grading_match, cases))


def network_run(config, workers, network_package):
    decks = tuple(config['decks'])
    seeds = config['seeds']
    cases = []
    for index, deck in enumerate(decks):
        bots = (network_package.resolve(), 'weak')
        seats = (deck, decks[(index + 1) % len(decks)])
        if index % 2:
            bots, seats = bots[::-1], seats[::-1]
        cases.append((bots, seats, seeds[index % len(seeds)]))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(grading_match, cases))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--only', choices=('protocol', 'grading', 'coverage', 'network'))
    parser.add_argument('--workers', default=2, type=int)
    parser.add_argument('--decks', nargs='+', default=('p01', 'p02'), help='deck IDs to mirror and swap seats')

    parser.add_argument('--network-package', type=Path, default=ROOT / 'bots/moonlight_ppo_basic_128')
    args = parser.parse_args()
    config = load_season()
    validation = {}
    if args.only in (None, 'protocol'):
        validation['protocol'] = protocol_run(config)
    if args.only in (None, 'grading'):
        validation['grading'] = grading_run(config, args.workers, args.decks)
    if args.only == 'coverage':
        validation['coverage'] = coverage_run(config, args.workers)
    if args.only == 'network':
        validation['network'] = network_run(config, args.workers, args.network_package)
    print(json.dumps(validation, indent=2, ensure_ascii=False))
    return int(any(row['status'] != 'completed'
                   for key in ('grading', 'coverage', 'network') for row in validation.get(key, ())))


if __name__ == '__main__':
    raise SystemExit(main())
