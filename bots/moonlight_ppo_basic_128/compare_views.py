"""Compare the two CRForge observation paths using one frozen ORT CPU model."""
import argparse
from collections import Counter
from contextlib import ExitStack
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from time import perf_counter, perf_counter_ns

import numpy as np

from engine.runtime import distribution_path, runtime_identity
from engine.season import load_season, opening
from referee.protocol import SeatProtocol, validate_action
from workspace.baselines import baseline_policy, compiled_baseline

from encode import OBJECT_KEYS, PublicEncoder
from policy import OnnxPolicy, decode

BOTS = ('weak', 'mid', 'strong')
WAIT = {'kind': 'wait'}


def native_command(owner, message, actions):
    kind = message['kind']
    if kind == 'wait':
        return actions.ActionV1.wait(owner)
    if kind == 'play_card':
        return actions.ActionV1.play(owner, message['hand_slot'], tuple(message['target_grid']),
                                     execute_offset_ticks=1)
    return actions.ActionV1(owner, actions.ActionKind.ACTIVATE_ABILITY,
                            source_entity=message['source_entity'], ability_id=message['ability_id'],
                            execute_offset_ticks=1)


def runtime(moonlight):
    distribution = distribution_path()
    runtime_identity(distribution)
    os.environ['MOONLIGHTCR_CRFORGE_ENV'] = str(distribution / 'env')
    os.environ['MOONLIGHTCR_CRFORGE_TABLES'] = str(distribution / 'tables')
    sys.path[:0] = [str(moonlight.resolve()), str(distribution / 'python')]
    from core.environment.crforge.match import CRForgeMatch
    from core.environment.views import ObservationRequest
    from core.model.actor_seat import TokenSamplingSeat
    from core.model.full_adapter import FullObservationEncoder
    from core.network.observation import Vocab
    from core.rules import action_contracts

    return CRForgeMatch, ObservationRequest, TokenSamplingSeat, FullObservationEncoder, Vocab, action_contracts


def outcome(result, seat, latencies):
    winner = result['winner']
    return {
        'complete': result['complete'],
        'winner': winner if winner in (0, 1) else None,
        'result': 'incomplete' if not result['complete'] else (
            'draw' if winner not in (0, 1) else 'win' if winner == seat else 'loss'),
        'tick': result['tick'], 'decisions': len(latencies),
        'decision_ms': dict(zip(('p50', 'p95', 'max'), np.percentile(latencies, (50, 95, 100)) / 1e6, strict=True)),
    }


def run_game(runtime_parts, model, config, decks, seed, seat, baseline, drive, ticks, *, local):
    match_type, requests, projector, adapter, vocab_type, actions = runtime_parts
    if config['settings']['decision_ticks'] != 5:
        raise ValueError('Full Fair V3 对照要求 5 tick 决策间隔')
    payload = opening(*(config['decks'][deck] for deck in decks), config['settings'])
    encoders = [SeatProtocol(owner) for owner in (0, 1)]
    public = PublicEncoder(model.vocab, model.costs, seat)
    full = None
    if drive in ('fixed', 'full'):
        full = projector(None, adapter(vocab_type(model.vocab), seat), 'moonlightcr-full-fair-v3')
    states = {kind: model.initial_state() for kind in ('public', 'full')}
    latencies = {kind: [] for kind in states}
    decisions = []
    fixed = drive == 'fixed'
    with ExitStack() as stack:
        directory = stack.enter_context(TemporaryDirectory(prefix='ppo-basic-128-views-'))
        trainers = [stack.enter_context(baseline_policy(baseline, owner, local=local)) for owner in (0, 1)]
        match = match_type(payload, directory, seed=seed, ticks=ticks, timings=Counter(),
                           observation_requests={0: requests.PUBLIC, 1: requests.PUBLIC})
        with match.open(started=perf_counter()):
            while (boundary := match.next_boundary()) is not None:
                obs = [encoders[owner].observation(boundary.turn(owner, requests.PUBLIC).observation)
                       for owner in (0, 1)]
                selection = [trainer(view) for trainer, view in zip(trainers, obs, strict=True)]
                if boundary.tick < 90:
                    if full is not None:
                        full.warmup(boundary.warmup_view(seat, requests.FULL_ENCODER))
                    selection = [WAIT, WAIT]
                    public.encode(obs[seat])
                else:
                    wire = obs[seat]
                    public_started = perf_counter_ns()
                    public_arrays, bindings = public.encode(wire)
                    candidates = {}
                    if drive in ('public', 'fixed'):
                        heads, states['public'] = model.heads_step(public_arrays, states['public'])
                        candidates['public'] = validate_action(decode(model, heads, public_arrays, wire, bindings), wire)
                        latencies['public'].append(perf_counter_ns() - public_started)
                    if full is not None:
                        started = perf_counter_ns()
                        full_view = boundary.turn(seat, requests.FULL_ENCODER)
                        full_arrays = full.prepare_projection(full_view).inputs
                        count = int(np.flatnonzero(full_arrays['obj_side'])[-1]) + 1 if full_arrays['obj_side'].any() else 1
                        for name in OBJECT_KEYS:
                            full_arrays[name] = full_arrays[name][:count]
                        # The paired experiment holds the PUBLIC action window constant.
                        for mask in ('legal', 'live_playable', 'live_abilities'):
                            full_arrays[mask] = public_arrays[mask]
                        heads, states['full'] = model.heads_step(full_arrays, states['full'])
                        candidates['full'] = validate_action(decode(model, heads, full_arrays, wire, bindings), wire)
                        latencies['full'].append(perf_counter_ns() - started)
                    if fixed:
                        decisions.append({'tick': boundary.tick, **candidates, 'advanced_by': selection})
                    else:
                        selection[seat] = candidates[drive]
                for owner, message in enumerate(selection):
                    validate_action(message, obs[owner])
                    boundary.schedule(boundary.encode(owner, native_command(owner, message, actions)), None)
                boundary.advance()
            match.end()
    result = match.result()
    gaps = {'public_gaps': dict(public.gaps), 'public_unknown_ids': sorted(public.unknown_ids)}
    if full is not None:
        gaps.update(full_unavailable=dict(full.unavailable_features))
    if fixed:
        mismatches = [row for row in decisions if row['public'] != row['full']]
        return {
            'steps': len(decisions), 'agree': len(decisions) - len(mismatches),
            'first_difference': mismatches[0] if mismatches else None, 'decisions': decisions, **gaps,
        }
    return {**outcome(result, seat, latencies[drive]), **gaps}


def run(args):
    model = OnnxPolicy(args.model)
    moonlight_runtime = runtime(args.moonlight)
    config = load_season()
    common = moonlight_runtime, model, config, args.decks, args.seed, args.seat
    with ExitStack() as stack:
        strong = stack.enter_context(compiled_baseline('strong', local=args.local))
        result = {
            'checkpoint': model.manifest['checkpoint'], 'source_binding': model.manifest['source_binding'],
            'decks': args.decks, 'seed': args.seed, 'seat': args.seat,
            'fixed': run_game(*common, strong, 'fixed', args.fixed_ticks, local=args.local), 'sparring': {},
        }
        if not args.fixed_only:
            for level in BOTS:
                baseline = strong if level == 'strong' else stack.enter_context(compiled_baseline(level, local=args.local))
                result['sparring'][level] = {
                    kind: run_game(*common, baseline, kind, config['settings']['max_ticks'], local=args.local)
                    for kind in ('public', 'full')
                }
    return result


def main():
    config = load_season()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--moonlight', required=True, type=Path)
    parser.add_argument('--model', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--local', action='store_true', help='compile and run the trusted C++ baselines on the host')
    parser.add_argument('--fixed-only', action='store_true')
    parser.add_argument('--decks', default=('p01', 'p02'), choices=config['decks'], nargs=2)
    parser.add_argument('--seed', default=config['seeds'][0], type=int)
    parser.add_argument('--seat', type=int, choices=(0, 1), default=0)
    parser.add_argument('--fixed-ticks', default=600, type=int)
    args = parser.parse_args()
    if args.fixed_ticks <= 90:
        parser.error('--fixed-ticks 必须覆盖决策阶段')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(run(args), indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
