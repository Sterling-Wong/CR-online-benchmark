"""Build a portable, versioned B128 CPU inference bundle from a trusted checkpoint."""
import argparse
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

import numpy as np
import onnx
import torch
from torch import nn

from encode import HEADS_INPUTS, OBJECT_KEYS, empty_inputs
from policy import MODEL_FILES
from static_resources import LOCK, STATIC_DIR, STATIC_FILES, digest, file_record, load_static_assets

HEADS_OUTPUTS = ('what', 'which', 'core', 'tokens', 'xy', 'known', 'present', 'next_h', 'next_c')
MEMORY_KEYS = HEADS_OUTPUTS[2:7]


class Heads(nn.Module):
    def __init__(self, model):
        super().__init__()
        self.model = model

    def forward(self, *args):
        features = dict(zip(HEADS_INPUTS, args[:-2], strict=True))
        result = self.model(features, args[-2:])
        return tuple(result[name] for name in HEADS_OUTPUTS[:-2]) + result['state']


class Tiles(nn.Module):
    def __init__(self, model):
        super().__init__()
        self.model = model

    def forward(self, *args):
        return self.model.tiles(dict(zip(MEMORY_KEYS, args[:-2], strict=True)), {'legal': args[-2]}, args[-1])


def load_source(moonlight, checkpoint, checkpoint_sha):
    sys.path.insert(0, str(moonlight))
    from core.model.actor_checkpoint import load_actor

    actor, vocab, saved = load_actor(checkpoint, mmap=True, load_tower=False, expected_sha256=checkpoint_sha)
    if actor.input_version != LOCK['input_version']:
        raise ValueError('B128 ONNX 导出要求冻结的 Full Fair V3 输入')
    return actor.to('cpu').eval(), list(vocab.index), saved


@torch.no_grad()
def export_outputs(actor, staging):
    heads = Heads(actor).eval()
    tiles = Tiles(actor).eval()
    arrays = empty_inputs(8)
    arrays['hand_card'][:] = [2, 3, 4, 5]
    state = tuple(torch.zeros((1, 1, actor.lstm.hidden_size), dtype=torch.float32) for _ in range(2))
    args = tuple(torch.from_numpy(arrays[name][None, None]) for name in HEADS_INPUTS) + state
    options = dict(opset_version=LOCK['onnx_opset'], dynamo=False)
    token_axes = {name: {1: 'tokens'} for name in ('tokens', 'xy', 'known', 'present')}
    torch.onnx.export(heads, args, staging / 'heads.onnx',
                      input_names=(*HEADS_INPUTS, 'h', 'c'), output_names=HEADS_OUTPUTS,
                      dynamic_axes={**{name: {2: 'objects'} for name in OBJECT_KEYS}, **token_axes}, **options)
    memory = heads(*args)[2:7]
    torch.onnx.export(tiles, (*memory, torch.from_numpy(arrays['legal'][None]),
                             torch.zeros((1,), dtype=torch.int64)), staging / 'tiles.onnx',
                      input_names=(*MEMORY_KEYS, 'legal', 'slot'), output_names=('tile_logits',),
                      dynamic_axes=token_axes, **options)
    for name in ('heads.onnx', 'tiles.onnx'):
        onnx.checker.check_model(str(staging / name))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--moonlight', type=Path, required=True, help='准备好 Full Fair V3 冻结资源的 MoonlightCR checkout')
    parser.add_argument('--checkpoint', type=Path, required=True, help='本机受信任的原始 PPO_B_128.pt')
    parser.add_argument('--output', type=Path, required=True, help='输出目录，必须尚不存在')
    parser.add_argument('--development-checkpoint', action='store_true', help='使用同构权重验证工具，标记为开发包')
    args = parser.parse_args()
    if args.output.exists():
        parser.error('输出目录已存在')
    checkpoint_sha = digest(args.checkpoint)
    is_b128 = checkpoint_sha == LOCK['source_sha256']
    if not is_b128 and not args.development_checkpoint:
        parser.error(f'B128 原始权重摘要不符，实际为 {checkpoint_sha}')
    torch.set_num_threads(1)
    torch.set_num_interop_threads(1)
    actor, vocab, saved = load_source(args.moonlight.resolve(), args.checkpoint, checkpoint_sha)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    frozen_vocab, _ = load_static_assets()
    if saved['input_binding'] != LOCK['source_binding'] or vocab != frozen_vocab:
        raise ValueError('B128 模型的词表与冻结静态资源不符')
    with TemporaryDirectory(prefix='b128-build-', dir=args.output.parent) as temporary:
        staging = Path(temporary) / 'model'
        staging.mkdir()
        export_outputs(actor, staging)
        manifest = {
            'format': LOCK['release_format'],
            'projection': LOCK['projection'],
            'input_version': LOCK['input_version'],
            'onnx_opset': LOCK['onnx_opset'],
            'checkpoint': {'policy': LOCK['policy'] if is_b128 else 'development-checkpoint',
                           'name': args.checkpoint.name, 'sha256': checkpoint_sha,
                           'bytes': args.checkpoint.stat().st_size},
            'source_binding': saved['input_binding'],
            'source_binding_sha256': LOCK['source_binding_sha256'],
            'hidden_size': actor.lstm.hidden_size,
            'exporter': {'torch': torch.__version__, 'onnx': onnx.__version__, 'numpy': np.__version__},
            'files': {name: file_record(staging / name) for name in MODEL_FILES},
            'static_files': {name: file_record(STATIC_DIR / name) for name in STATIC_FILES},
        }
        (staging / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
        staging.rename(args.output)


if __name__ == '__main__':
    main()
