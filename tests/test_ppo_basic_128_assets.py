import json
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
import unittest

import numpy as np

from bots.moonlight_ppo_basic_128.static_resources import STATIC_DIR, load_static_assets


class PpoBasic128StaticAssetTest(unittest.TestCase):
    def test_frozen_assets(self):
        vocab, costs = load_static_assets()
        self.assertEqual(len(vocab), 1666)
        self.assertEqual(len(set(vocab)), len(vocab))
        self.assertEqual(costs['28000001'], 3)

    def test_tampered_assets(self):
        with TemporaryDirectory() as temp:
            directory = Path(temp) / 'assets'
            shutil.copytree(STATIC_DIR, directory)
            for asset, label in (('vocab.json', '词表'), ('card_costs.json', '费用')):
                with self.subTest(asset=asset):
                    path = directory / asset
                    data = json.loads(path.read_bytes())
                    if asset == 'vocab.json':
                        data[:2] = reversed(data[:2])
                    else:
                        data['28000001'] += 1
                    path.write_text(json.dumps(data), encoding='utf-8')
                    with self.assertRaisesRegex(ValueError, label):
                        load_static_assets(directory)
                    shutil.copyfile(STATIC_DIR / asset, path)
            path = directory / 'features.npz'
            with np.load(path, allow_pickle=False) as source:
                arrays = dict(source)
            for name in ('cards', 'effects'):
                with self.subTest(matrix=name):
                    changed = arrays[name].copy()
                    changed[-1, -1] += 1
                    np.savez_compressed(path, **{**arrays, name: changed})
                    with self.assertRaisesRegex(ValueError, '静态特征'):
                        load_static_assets(directory)
