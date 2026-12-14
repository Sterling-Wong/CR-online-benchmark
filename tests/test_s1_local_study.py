"""Each local development split stays reproducible and independent."""
import unittest

from engine.season import load_decks
from workspace.s1_local_study import BLOCKS, openings


class LocalStudyTests(unittest.TestCase):
    def test_schedules_are_disjoint_and_each_batch_mixes_mirror_and_cross(self):
        used = set()
        for split in BLOCKS:
            rows = list(openings(split))
            self.assertEqual(rows, list(openings(split)))
            self.assertEqual(len(rows), 24)
            self.assertEqual({d for decks, _ in rows for d in decks}, set(load_decks()))
            for i, ((left, right), seed) in enumerate(rows):
                self.assertEqual(left == right, i % 2 == 0)
                self.assertNotIn(seed, used)
                self.assertTrue(0 < seed < 9001)
                used.add(seed)

    def test_additional_series_do_not_reuse_seeds(self):
        used = set()
        for split in BLOCKS:
            self.assertEqual(list(openings(split)), list(openings(split, 0)))
            for series in range(37):
                rows = list(openings(split, series))
                self.assertEqual(len(rows), 24)
                seeds = {seed for _, seed in rows}
                self.assertEqual(len(seeds), len(rows))
                self.assertTrue(used.isdisjoint(seeds))
                used.update(seeds)
            with self.assertRaises(ValueError):
                list(openings(split, 37))
