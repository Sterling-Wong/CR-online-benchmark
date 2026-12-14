"""Contestant package checks and protocol examples."""

import io
import json
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from shutil import copytree
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from engine.runtime import distribution_path
from engine.season import load_decks
from referee.packages import check_submission_slug
from referee.protocol import PROTOCOL, SeatProtocol, validate_action
from tests.test_engine_crforge import FIXTURE, FIXTURE_STEP, WAIT
from workspace import check
from workspace.sdk.cr_benchmark import events_since, legal_cells


ROOT = Path(__file__).resolve().parents[1]


def protocol_example():
    return json.loads((ROOT / "tests/fixtures/protocol-example.json").read_text(encoding="utf-8"))


class ContestantCheckTests(unittest.TestCase):
    def setUp(self):
        self.tmp = TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()
        self.package = self.root / "submissions/s1/Alice__first-v2"
        copytree(ROOT / "workspace/templates/onnx", self.package)
        copytree(ROOT / "bots/weak", self.root / "bots/weak")
        self.stdout = io.StringIO()
        self.stderr = io.StringIO()
        self.enterContext(redirect_stdout(self.stdout))
        self.enterContext(redirect_stderr(self.stderr))
        self.enterContext(patch.object(check, "ROOT", self.root))

    def test_invalid_github_login_is_rejected_without_author_override(self):
        for login in ("-alice", "alice-", "ali--ce"):
            with self.subTest(login=login), self.assertRaises(ValueError):
                check_submission_slug(login + "__first")

    def test_valid_package_and_author(self):
        self.assertEqual(check.main([str(self.package), "--author", "alice"]), 0)
        self.assertEqual(json.loads(self.stdout.getvalue())["entrypoint"], "bot.py")

    def test_rejects_paths_outside_submission_or_invalid_login(self):
        alias = self.root / "submissions/s1/alice__alias"
        alias.symlink_to(self.package, target_is_directory=True)
        for package, flags in (
            (self.root / "Alice__first-v2", []),
            (self.root / "submissions/Alice__first-v2", []),
            (self.package / "nested", []),
            (self.package.with_name("alice__-bad"), []),
            (self.package.with_name("alice_first"), []),
            (self.package, ["--author", "bob"]),
            (self.package, ["--author", "alice_name"]),
            (self.package, ["--local"]),
            (alias, []),
        ):
            with self.subTest(package=package, flags=flags), self.assertRaises(SystemExit) as raised:
                check.main([str(package), *flags])
            self.assertEqual(raised.exception.code, 2)

    def test_smoke_prefers_docker_and_can_use_host_python(self):
        for local in (False, True):
            with self.subTest(local=local), patch.object(
                check, "evaluate_many", return_value=[{"match_id": "example", "status": "completed"}] * 4
            ) as evaluate:
                flags = ["--smoke", "--local"] if local else ["--smoke"]
                self.assertEqual(check.main([str(self.package), *flags]), 0)
                self.assertEqual(evaluate.call_args.kwargs, {"local": local, "season": "s1-preview"})
                jobs = list(evaluate.call_args.args[0])
                self.assertEqual(len(jobs), 4)
                self.assertEqual([job[3]["competition"]["challenger_seat"] for job in jobs], [0, 1, 0, 1])

    def test_s2_package_uses_deckbuild_for_smoke(self):
        s2_package = self.root / "submissions/s2" / self.package.name
        copytree(self.package, s2_package)
        example = (ROOT / "submissions/_example/s2/one-trick/deck.json").read_bytes()
        (s2_package / "deck.json").write_bytes(example)
        result = [{"match_id": "example", "status": "completed"}] * 4
        with patch.object(check, "evaluate_many", return_value=result) as evaluate:
            self.assertEqual(check.main([str(s2_package), "--smoke", "--local"]), 0)
            self.assertEqual(evaluate.call_args.kwargs, {"local": True, "season": "s2-deckbuild"})
            self.assertTrue(all(any(type(choice) is int for choice in job[1])
                                for job in evaluate.call_args.args[0]))

    def test_smoke_reports_bot_fault_code(self):
        result = {"match_id": "example", "status": "bot_fault", "fault": {"seat": 0, "code": "illegal_action"}}
        with patch.object(check, "evaluate_many", return_value=[result]):
            self.assertEqual(check.main([str(self.package), "--smoke"]), 1)
        self.assertIn("seat 0: illegal_action", self.stderr.getvalue())

    def test_smoke_prints_outcome_latency_and_replay_path(self):
        receipts = [
            {
                "match_id": f"m{i}",
                "status": "completed",
                "spec": {"competition": {"challenger_seat": i % 2}},
                "result": {"winner": i % 2 if i < 3 else 1 - (i % 2), "crowns": [2, 1] if i % 2 == 0 else [1, 2], "tick": 1200},
                "metrics": [{"decision_percentiles_ns": {"p95": 1_500_000}, "timeouts": 0}] * 2,
                "replay": {"schema": "cr-benchmark.replay.v1", "sha256": "0" * 64},
            }
            for i in range(4)
        ]
        with patch.object(check, "evaluate_many", return_value=receipts):
            self.assertEqual(check.main([str(self.package), "--smoke", "--local"]), 0)
        out = self.stdout.getvalue()
        self.assertIn("P95 1.50ms", out)
        self.assertIn("matches/m0/replay.json.gz", out)
        self.assertIn("四局体检汇总：胜 3 / 平 0 / 负 1（对 mid）", out)


class ContestantDocumentationTests(unittest.TestCase):
    def test_example_is_complete_and_action_is_legal(self):
        example = protocol_example()
        payload = example["observe"]
        self.assertEqual((payload["type"], payload["protocol"]), ("observe", PROTOCOL))
        obs = payload["observation"]
        self.assertEqual(len(obs["towers"]), 6)
        self.assertSetEqual({entity["name"] for entity in obs["entities"]}, {"KnightHero", "HogRider"})
        self.assertEqual([event["seq"] for event in events_since(obs)], [1, 2])
        self.assertTrue(all(list(legal_cells(obs, slot)) for slot in range(4)))
        action = example["reply"]["action"]
        self.assertEqual(validate_action(action, obs), action)

    def test_card_reference_covers_the_whole_s1_pool(self):
        reference = (ROOT / "seasons/s1-preview/CARDS.md").read_text()
        rows = {
            int(row.split("|")[1].strip()): [field.strip() for field in row.split("|")[2:-1]]
            for row in reference.splitlines()
            if row.startswith(("| 26", "| 27", "| 28"))
        }
        decks = load_decks()
        cards = {entry["d"] for deck in decks.values() for entry in deck["sp"]}
        self.assertSetEqual(set(rows), cards)
        for deck in decks.values():
            for entry in deck["sp"]:
                _, _, _, evolution, ability, *_ = rows[entry["d"]]
                if entry.get("el") == 1:
                    self.assertEqual(evolution, "有")
                if entry.get("el") == 2:
                    self.assertTrue(ability.startswith("英雄形态 "))

    @unittest.skipUnless((distribution_path() / "build.json").is_file(), "Build the pinned CRForge runtime first")
    def test_example_matches_a_real_fixed_game(self):
        from engine.match import Game

        protocol = SeatProtocol(1)
        with Game(*FIXTURE["opening_decks"], 160635801, episode_id="fixed-seed") as game:
            while True:
                observation = protocol.observation(game.views()[1])
                tick = observation["tick"]
                if tick == 125:
                    break
                game.step(*FIXTURE_STEP.get(tick, (WAIT, WAIT)))
        self.assertEqual(json.loads(json.dumps(observation)), protocol_example()["observe"]["observation"])


if __name__ == "__main__":
    unittest.main()
