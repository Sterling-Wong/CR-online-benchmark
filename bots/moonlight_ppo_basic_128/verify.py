"""Prove PyTorch CPU / ORT CPU equivalence on a fixed CRForge PUBLIC trajectory."""
import argparse
from collections import Counter
import json
from pathlib import Path
from time import perf_counter_ns

import numpy as np
import torch

from cr_benchmark import legal_cells, play
from engine.match import Game
from engine.season import load_season
from referee.protocol import SeatProtocol, validate_action
from workspace.baselines import baseline_policy, compiled_baseline

from encode import HEADS_INPUTS, PublicEncoder
from export import HEADS_OUTPUTS, MEMORY_KEYS, Heads, Tiles, load_source
from policy import OnnxPolicy, decode
from static_resources import digest

TOLERANCE = {'atol': 2e-4, 'rtol': 2e-4}


class TorchPolicy:
    def __init__(self, actor):
        self.actor, self.head, self.tile = actor, Heads(actor), Tiles(actor)

    @torch.no_grad()
    def heads_step(self, inputs, state):
        args = tuple(torch.from_numpy(inputs[name][None, None]) for name in HEADS_INPUTS)
        state = tuple(torch.from_numpy(s) for s in state)
        values = self.head(*args, *state)
        return dict(zip(HEADS_OUTPUTS[:-2], values[:-2], strict=True)), tuple(s.numpy() for s in values[-2:])

    @torch.no_grad()
    def tile_logits(self, heads, legal, slot):
        return self.tile(*(heads[name] for name in MEMORY_KEYS),
                         torch.from_numpy(legal[None]), torch.tensor([slot]))[0].numpy()


def compare(name, left, right, errors):
    left, right = np.asarray(left), np.asarray(right)
    np.testing.assert_array_equal(left == -np.inf, right == -np.inf, err_msg=name)
    valid = left != -np.inf
    lvalue, rvalue = left[valid], right[valid]
    if not np.isfinite(lvalue).all() or not np.isfinite(rvalue).all():
        raise ValueError(f'{name} 产生了非有限模型结果')
    np.testing.assert_allclose(lvalue, rvalue, **TOLERANCE, err_msg=name)
    if lvalue.size:
        errors[name] = max(errors.get(name, 0), float(np.max(np.abs(lvalue - rvalue))))


def opening_action(obs, trainer):
    own = obs['players'][obs['owner']]
    # Prefer a champion or an equipped hero to cover an active ability window.
    for key, entry in own['metadata']['hand_runtime_by_slot'].items():
        if entry['visible_card_id'] not in (26000065, 26000069, 26000072, 26000074, 26000077, 26000093, 26000099) and not (max(0, entry.get('form_code') or 0) & 2):
            continue
        slot = int(key)
        cells = list(legal_cells(obs, slot))
        if cells:
            col, row = min(cells, key=lambda cell: abs(cell[0] - 11) + abs(cell[1] - (7 if obs['owner'] == 0 else 24)))
            return play(slot, col, row)
    return trainer(obs)


def run(args):
    torch.set_num_threads(1)
    torch.set_num_interop_threads(1)
    ort = OnnxPolicy(args.model)
    source_sha = digest(args.checkpoint)
    if source_sha != ort.manifest['checkpoint']['sha256']:
        raise ValueError('验收权重与 ONNX 导出来源摘要不符')
    actor, vocab, _ = load_source(args.moonlight.resolve(), args.checkpoint, source_sha)
    if vocab != ort.vocab:
        raise ValueError('验收词表与权重不符')
    pytorch = TorchPolicy(actor)
    encoders = [SeatProtocol(i) for i in (0, 1)]
    public = PublicEncoder(vocab, ort.costs, args.seat)
    errors, coverage = {}, Counter()
    state_left = state_right = ort.initial_state()
    started_steps = []
    with (
        compiled_baseline('strong', local=args.local) as baseline,
        baseline_policy(baseline, args.seat, local=args.local) as trainer,
        baseline_policy(baseline, 1 - args.seat, local=args.local) as foe_trainer,
        Game(*args.decks, args.seed, max_ticks=args.ticks) as game,
    ):
        while game.result() is None:
            views = game.views()
            obs, foe = [encoders[seat].observation(views[seat]) for seat in (args.seat, 1 - args.seat)]
            inputs, bindings = public.encode(obs)
            heads_left, state_left = pytorch.heads_step(inputs, state_left)
            started = perf_counter_ns()
            heads_right, state_right = ort.heads_step(inputs, state_right)
            ort_action = decode(ort, heads_right, inputs, obs, bindings)
            started_steps.append(perf_counter_ns() - started)
            left_action = decode(pytorch, heads_left, inputs, obs, bindings)
            if left_action != ort_action:
                raise AssertionError(f"解码结果在 tick {obs['tick']} 分歧: {left_action} != {ort_action}")
            validate_action(ort_action, obs)
            for name in ('what', 'which'):
                compare(name, heads_left[name], heads_right[name], errors)
            for name, left, right in zip(('h', 'c'), state_left, state_right, strict=True):
                compare(name, left, right, errors)
            slot = ort_action.get('hand_slot', coverage['decisions'] % 4)
            slots = range(4) if coverage['decisions'] % 20 == 0 else (slot,)
            for slot in slots:
                expected = np.asarray(views[args.seat]['action_mask']['placement_masks'].get(str(slot), {})
                                      .get('row_major', np.zeros((32, 18), dtype=bool)))
                if args.seat:
                    expected = expected[::-1, ::-1]
                np.testing.assert_array_equal(expected, inputs['legal'][slot])
                tile_a = pytorch.tile_logits(heads_left, inputs['legal'], slot)
                tile_b = ort.tile_logits(heads_right, inputs['legal'], slot)
                compare('tile', tile_a, tile_b, errors)
                np.testing.assert_array_equal(inputs['legal'][slot].flatten(), np.isfinite(tile_b))
                coverage['tile_checks'] += 1
            coverage['decisions'] += 1
            coverage['nonempty_entities'] += bool(obs['entities'])
            coverage['available_abilities'] += bool(obs['action_mask']['ability_sources'])
            coverage[f"decoded_{ort_action['kind']}"] += 1
            actions = [None, None]
            actions[args.seat] = opening_action(obs, trainer)
            actions[1 - args.seat] = opening_action(foe, foe_trainer)
            game.step(*actions)
    if not coverage['nonempty_entities'] or (args.require_ability and not coverage['available_abilities']):
        raise ValueError(f'CRForge 轨迹未覆盖指定场景: {coverage}')
    return {
        'checkpoint_sha256': source_sha, 'exported_files': ort.manifest['files'],
        'static_files': ort.manifest['static_files'], 'source_binding_sha256': ort.manifest['source_binding_sha256'],
        'seed': args.seed, 'decks': args.decks, 'seat': args.seat, 'tick_limit': args.ticks,
        'tolerance': TOLERANCE, 'maximum_absolute_error': errors,
        'coverage': dict(coverage), 'public_feature_gaps': dict(public.gaps),
        'unknown_ids': sorted(public.unknown_ids), 'torch': torch.__version__,
        'onnxruntime': __import__('onnxruntime').__version__,
        'ort_decision_ms': dict(zip(('p50', 'p95', 'max'), np.percentile(started_steps, (50, 95, 100)) / 1e6)),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--moonlight', type=Path, required=True)
    parser.add_argument('--checkpoint', type=Path, required=True)
    parser.add_argument('--model', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--local', action='store_true', help='compile and run the trusted C++ baselines on the host')
    parser.add_argument('--require-ability', action='store_true')
    season = load_season()
    parser.add_argument('--decks', nargs=2, choices=season['decks'], default=('p01', 'p02'))
    parser.add_argument('--seed', type=int, default=season['seeds'][0])
    parser.add_argument('--seat', type=int, choices=(0, 1), default=0)
    parser.add_argument('--ticks', type=int, default=1000)
    args = parser.parse_args()
    report = run(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
