"""Verify the frozen Full Fair V3 resources shipped with the Python package."""
import hashlib
import json
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
STATIC_DIR = HERE / 'assets'
STATIC_FILES = ('vocab.json', 'features.npz', 'card_costs.json')
LOCK = json.loads((HERE / 'model_lock.json').read_bytes())


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def canonical_digest(value):
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True,
                                     separators=(',', ':')).encode()).hexdigest()


def file_record(path):
    return {'sha256': digest(path), 'bytes': path.stat().st_size}


def load_static_assets(directory=STATIC_DIR):
    binding = LOCK['source_binding']
    if canonical_digest(binding) != LOCK['source_binding_sha256']:
        raise ValueError('PPO Basic 128 输入合同摘要不符')
    vocabulary = json.loads((directory / 'vocab.json').read_bytes())
    if canonical_digest(vocabulary) != binding['vocab_sha256']:
        raise ValueError('PPO Basic 128 冻结词表摘要不符')
    with np.load(directory / 'features.npz', allow_pickle=False) as features:
        for name, width in (('card', 28), ('effect', 27)):
            array = features[name + 's']
            if (array.shape != (len(vocabulary) + 2, width) or array.dtype != np.float32
                    or hashlib.sha256(array.tobytes()).hexdigest() != binding[name + '_sha256']):
                raise ValueError(f'PPO Basic 128 静态特征摘要不符: {name}')
    costs_path = directory / 'card_costs.json'
    if digest(costs_path) != LOCK['card_costs_sha256']:
        raise ValueError('PPO Basic 128 卡牌费用清单摘要不符')
    return vocabulary, json.loads(costs_path.read_bytes())


if __name__ == '__main__':
    vocab, costs = load_static_assets()
    print(f"{len(vocab)} vocabulary IDs; {len(costs)} card costs; input binding {LOCK['source_binding_sha256']}")
