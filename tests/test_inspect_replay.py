import gzip
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from referee import records, replay
from workspace.inspect_replay import _load, summary


class ReplayInspectionTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.spec = {"decks": ["private-deck-A", "private-deck-B"]}
        self.result = dict(winner=0, tick=40, crowns=[1, 0], finish="terminal")
        tower = dict(owner=1, entity_id=8, tower_kind="princess_left", hitpoints=50)
        # Legacy v1 has no participants, card_stats or per-frame phase.
        self.doc = dict(schema=replay.SCHEMA, match_id=records.digest(self.spec), result=self.result,
                        frames=[dict(tick=0, towers=[tower], crowns=[0, 0]),
                                dict(tick=40, towers=[{**tower, "hitpoints": 0}], crowns=[1, 0])],
                        card_names={"11": "Knight"}, events=[
                            dict(kind="play", tick=i, card_id=11, owner=0, position=None) for i in range(1, 13)
                        ] + [dict(kind="position_revealed", tick=13, owner=0, card_id=11, position=[500, 1500]),
                             dict(kind="ability", tick=14, owner=1, card_id=22, ability_id="Dash", position=None)])
        self.path = self.root / replay.FILE
        self.path.write_bytes(gzip.compress(json.dumps(self.doc).encode()))

    def inspect(self, path, *, all_events=False):
        return "\n".join(summary(*_load(path), all_events=all_events))

    def test_standalone_legacy_and_compact_timeline(self):
        compact = self.inspect(self.path)
        full = self.inspect(self.path, all_events=True)
        self.assertIn("A 胜", compact)
        self.assertIn("A 已揭示 1 张：Knight", compact)
        self.assertIn("B 已揭示 1 张：22", compact)
        self.assertIn("14  B 技能 22 Dash", compact)
        self.assertIn("40  B 失塔 princess_left", compact)
        self.assertIn("出牌/揭牌 0 条、技能 1 次", compact)
        self.assertEqual(compact.count("A 出牌 Knight"), 6)
        self.assertEqual(full.count("A 出牌 Knight"), 12)
        self.assertIn("落点揭示 Knight @(500, 1500)", full)

    def test_verified_companion_receipt_adds_observed_decision_counts(self):
        metrics = [dict(practice=dict(decisions=10, at_elixir_cap=3, unused_ability_steps=2), timeouts=1), {}]
        info = dict(schema=replay.SCHEMA, sha256=hashlib.sha256(self.path.read_bytes()).hexdigest())
        receipt = records.seal(self.spec, dict(status="completed", result=self.result, replay=info, metrics=metrics))
        path = self.root / "receipt.json"
        records.write(path, receipt)
        text = self.inspect(path)
        self.assertEqual(text, self.inspect(self.path))
        self.assertIn("满 10 费 3/10 步", text)
        self.assertIn("A 决策超时 1 次", text)
        self.assertNotIn("private-deck", text)
        self.path.write_bytes(b"broken")
        with self.assertRaisesRegex(ValueError, "checksum"):
            self.inspect(self.path)

    def test_receipt_without_replay_reports_bot_fault(self):
        path = self.root / "receipt.json"
        receipt = records.seal(self.spec, dict(status="bot_fault", fault=dict(seat=0, code="timeout_limit", tick=95)))
        records.write(path, receipt)
        text = self.inspect(path)
        self.assertIn("A 判负，timeout_limit，tick 95", text)
        self.assertIn("无配套回放", text)
        self.assertNotIn("private-deck", text)

    def test_tick_and_window_render_board_frames_and_entities(self):
        rich = {
            **self.doc,
            "flying_names": ["Balloon"],
            "frames": [
                dict(tick=0, elapsed_ms=0, phase="normal", elixir_multiplier=1.0, crowns=[0, 0],
                     towers=[dict(owner=0, entity_id=1, tower_kind="princess_left", hitpoints=4858, max_hitpoints=4858),
                             dict(owner=1, entity_id=8, tower_kind="princess_left", hitpoints=500, max_hitpoints=4858)],
                     entities=[]),
                dict(tick=20, elapsed_ms=1000, phase="normal", elixir_multiplier=1.0, crowns=[0, 0],
                     towers=[dict(owner=0, entity_id=1, tower_kind="princess_left", hitpoints=4858, max_hitpoints=4858),
                             dict(owner=1, entity_id=8, tower_kind="princess_left", hitpoints=200, max_hitpoints=4858)],
                     entities=[dict(owner=0, entity_id=10, name="Balloon", position=[3500, 20000],
                                    hitpoints=2000, max_hitpoints=2678, entity_kind="character", shield=300),
                               dict(owner=1, entity_id=11, name="Cannon", position=[9000, 21000],
                                    hitpoints=800, max_hitpoints=1200, entity_kind="building")]),
                dict(tick=40, elapsed_ms=2000, phase="normal", elixir_multiplier=1.0, crowns=[1, 0],
                     towers=[dict(owner=0, entity_id=1, tower_kind="princess_left", hitpoints=4858, max_hitpoints=4858),
                             dict(owner=1, entity_id=8, tower_kind="princess_left", hitpoints=0, max_hitpoints=4858)],
                     entities=[]),
            ],
        }
        path = self.root / "rich.json.gz"
        path.write_bytes(gzip.compress(json.dumps(rich).encode()))
        doc, receipt = _load(path)
        at_25 = "\n".join(summary(doc, receipt, tick=25))
        self.assertIn("帧 tick 20（1.0s, normal, 1x）", at_25)
        self.assertIn("Balloon#10[空] @(3500,20000) 2000/2678+S300", at_25)
        self.assertIn("Cannon#11[建筑] @(9000,21000) 800/1200", at_25)
        self.assertIn("B 塔：L 200/4858", at_25)
        self.assertIn("附近事件（tick 0–45", at_25)

        win = "\n".join(summary(doc, receipt, window="10:40", step=20))
        self.assertIn("时间窗事件（tick 10–40", win)
        self.assertIn("40  B 失塔 princess_left", win)
        self.assertIn("帧 tick 20", win)
        self.assertIn("帧 tick 40", win)
        self.assertNotIn("帧 tick 0", win)

        with self.assertRaises(ValueError):
            list(summary(doc, receipt, window="50:10"))
        with self.assertRaises(ValueError):
            list(summary(doc, receipt, window="0:40", step=0))
