import gzip
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from referee import records
from referee.replay import FILE, Replay, finalize_replay, publish_replay


def entity(owner, entity_id, **extra):
    return dict(owner=owner, entity_id=entity_id, name="Fixture", position=[9000, 13000],
                hitpoints=50, max_hitpoints=50, runtime_provenance={"private": True}, **extra)


def views(tick, *, events=(), terminal=False):
    towers = [entity(0, 0, active=True, tower_kind="king"),
              entity(1, 1, active=True, tower_kind="king")]
    visible = entity(0, 20, entity_kind="character")
    hidden = entity(1, 99, entity_kind="character")
    players = [{"owner": owner, "crowns": int(terminal and owner == 0), "hand": [7],
                "deck": [7], "elixir_exact": 5.0} for owner in (0, 1)]
    own_play = dict(event_type="action_executed", owner=0, card_id=11, position=[1, 2],
                    tick=1, data={"hidden_internal_id": 922})
    root = dict(tick=tick, time={"elapsed_ms": tick * 50}, players=players,
                towers=towers[:1] if terminal else towers, action_mask={"private": True},
                pending_actions=[{"private": True}])
    return [{**root, "owner": 0, "entities": [visible], "events": [own_play] if tick else []},
            {**root, "owner": 1, "entities": [visible, hidden], "events": list(events)}]


class ReplayTests(unittest.TestCase):
    def test_projection_and_publication(self):
        spec = {"replay_public": True}
        match_id = records.digest(spec)
        collector = Replay(match_id)
        collector.capture(views(0))
        collector.capture(views(1))
        seen = dict(event_type="action_executed", owner=0, card_id=11, position=None, tick=4)
        point = dict(event_type="action_position_revealed", owner=0, card_id=11, position=[1, 2], tick=10)
        collector.capture(views(5, events=(seen,)))
        collector.capture(views(10, events=(seen, point), terminal=True), terminal=True)
        result = dict(complete=True, winner=0, tick=10, crowns=[1, 0], finish="terminal")
        used = dict(kind="activate_ability", status="executed", owner=1, card=12, due=7,
                    ability_id="ability", source_entity=37, hand_slot=2)
        refused = {**used, "status": "refused_at_run", "ability_id": "refused"}
        with (tempfile.TemporaryDirectory() as tmp,
              patch("engine.runtime.tables_path", return_value=None),
              patch("engine.catalog.load_catalog", return_value=({"First": (11, 2), "Second": (12, 2)}, {}, {}, {}))):
            runtime = Path(tmp) / "runtime"
            match = runtime / "matches" / match_id
            attempt = match / "attempt-00001"
            output = Path(tmp) / "public"
            info = collector.export(attempt, result, [used, refused])
            receipt = records.seal(spec, dict(status="completed", result=result, replay=info))
            finalize_replay(attempt, match, receipt)
            relative = publish_replay(runtime, output, receipt)
            self.assertEqual(relative, f"replays/{match_id}.json.gz")
            self.assertEqual((match / FILE).read_bytes(), (output / relative).read_bytes())
            data = json.loads(gzip.decompress((output / relative).read_bytes()))
            self.assertEqual([frame["tick"] for frame in data["frames"]], [0, 5, 10])
            self.assertEqual(data["frames"][-1]["towers"][-1]["hitpoints"], 0)
            self.assertTrue(all([row["entity_id"] for row in frame["entities"]] == [20]
                                for frame in data["frames"]))
            self.assertEqual(data["events"], [
                dict(kind="play", owner=0, card_id=11, position=None, tick=4),
                dict(kind="ability", owner=1, card_id=12, position=None, tick=8, ability_id="ability"),
                dict(kind="position_revealed", owner=0, card_id=11, position=[1, 2], tick=10),
            ])
            self.assertEqual(data["card_names"], {"11": "First", "12": "Second"})
            compact = records.canonical(data)
            for key in (b"hand", b"deck", b"elixir_exact", b"action_mask", b"source_entity",
                        b"pending_actions", b"runtime_provenance", b"hidden_internal_id"):
                self.assertNotIn(key, compact)
            self.assertIsNone(publish_replay(runtime, output, {**receipt, "spec": {}}))
            self.assertIsNone(publish_replay(runtime, output, {**receipt, "status": "bot_fault"}))
            (match / FILE).write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "checksum"):
                publish_replay(runtime, output, receipt)


if __name__ == "__main__":
    unittest.main()
