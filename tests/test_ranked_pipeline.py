"""Exercise the ranked fork-ref workflow and both formal ladders without live runners."""
from collections import Counter
from contextlib import chdir
import gzip
import hashlib
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile, ZipInfo

from referee import competition, history, packages, portal, records, release, replay
from referee.deckbuild import S1, S2


class RankedPipelineTests(unittest.TestCase):
    AUTHOR = "forker"
    SLUG = "forker__ladder-fixture"

    def setUp(self):
        temporary = self.enterContext(TemporaryDirectory(prefix="cr-bench-ranked-test-"))
        self.folder = Path(temporary)
        self.enterContext(chdir(temporary))
        self.git("init", "--bare", "-q", "origin.git")
        self.git("clone", "-q", "origin.git", "fork")
        self.git("-C", "fork", "config", "user.email", "fixture@localhost")
        self.git("-C", "fork", "config", "user.name", "Ranked fixture")
        self.git("-C", "fork", "switch", "-q", "-c", "main")
        self.git("-C", "fork", "commit", "-q", "--allow-empty", "-m", "Trusted base")
        self.git("-C", "fork", "push", "-q", "origin", "HEAD:refs/heads/main")
        self.git("clone", "-q", "-b", "main", "origin.git", "trusted")
        self.ledger = self.folder / "release-ledger"
        self.summary = self.folder / "step-summary.md"
        self.executed = []
        self.fail_once = None
        self.enterContext(patch.dict("os.environ", {"GITHUB_STEP_SUMMARY": str(self.summary)}))
        self.enterContext(patch("referee.competition.official_image", return_value="fixture:runner"))
        self.enterContext(patch("referee.evaluate.image_id", return_value="sha256:" + "0" * 64))
        self.enterContext(patch("referee.evaluate.compiler_identity", return_value="fixture:compiler"))
        self.enterContext(patch("referee.evaluate.compile_bot"))
        self.enterContext(patch("referee.evaluate.remove_container"))
        self.enterContext(patch("engine.runtime.runtime_identity", return_value={"fixture": True}))
        self.enterContext(patch("referee.evaluate.run_worker", side_effect=self.fake_worker))
        self.enterContext(patch("referee.competition.load_anchors", side_effect=self.anchor_config_fixture))
        self.enterContext(patch("referee.competition.cross_season_anchors", side_effect=self.cross_season_fixture))

    def git(self, *args):
        return subprocess.check_output(["git", *args], stderr=subprocess.STDOUT).decode().strip()

    def open_pr(self, pr, *, lineup=False, slug=SLUG):
        base = self.git("-C", "fork", "rev-parse", "main")
        self.git("-C", "fork", "switch", "-q", "-c", f"fixture-{pr}", base)
        folder = Path("fork", "submissions", "s2" if lineup else "s1", slug)
        folder.mkdir(parents=True, exist_ok=True)
        source = records.ROOT / "submissions/_example/s1/code"
        (folder / "bot.cpp").write_bytes((source / "bot.cpp").read_bytes())
        meta = json.loads((source / "meta.json").read_bytes())
        meta["name"] = "Ranked integration fixture"
        (folder / "meta.json").write_text(json.dumps(meta))
        (folder / "NOTES.md").write_text("Fixture player notes\n", encoding="utf-8")
        if lineup:
            (folder / "decks.json").write_bytes(
                (records.ROOT / "submissions/_example/s2/five-deck/decks.json").read_bytes()
            )
        self.git("-C", "fork", "add", "submissions")
        self.git("-C", "fork", "commit", "-qm", f"Submit fixture {pr}")
        head = self.git("-C", "fork", "rev-parse", "HEAD")
        ref = f"refs/pull/{pr}/head"
        self.git("-C", "fork", "push", "-q", "origin", f"HEAD:{ref}")
        self.git("-C", "trusted", "fetch", "-q", "--no-tags", "origin", ref)
        self.assertEqual(self.git("-C", "trusted", "rev-parse", "FETCH_HEAD"), head)
        return base, head

    def merge(self, pr, head, season):
        self.assertEqual(self.git("-C", "fork", "rev-parse", f"fixture-{pr}"), head)
        self.git("-C", "fork", "switch", "-q", "main")
        self.git("-C", "fork", "merge", "-q", "--no-ff", "--no-edit", head)
        merge = self.git("-C", "fork", "rev-parse", "HEAD")
        relative = f"submissions/{'s2' if season == S2 else 's1'}/{self.SLUG}"
        self.assertEqual(self.git("-C", "fork", "diff", head, merge, "--", relative), "")
        self.git("-C", "fork", "push", "-q", "origin", "HEAD:refs/heads/main")
        self.git("-C", "trusted", "fetch", "-q", "origin", "main")

    def anchor_config_fixture(self, season):
        from referee.anchors import anchor_opponent, load_anchors

        config = load_anchors(season)
        for entry in config["anchors"]:
            if entry["package"] == "bots/moonlight_ppo_basic_128":
                # Public CI installs the pinned model Release. The workflow mock
                # binds its local starter ONNX model to a new frozen test digest.
                entry["package"] = "submissions/_example/s1/model"
                entry.pop("sha256", None)
                files, _ = anchor_opponent(entry)
                entry["sha256"] = packages.inspect(files)["sha256"]
        return config

    def cross_season_fixture(self, config):
        scores = config["cross_season_ratings"]
        entries = {entry["id"]: entry for entry in self.anchor_config_fixture(S1)["anchors"]}
        return {name: {**entries[name], "rating": scores[name]} for name in config["cross_season_anchors"]}

    def fake_worker(self, attempt):
        spec = json.loads((attempt / "job.json").read_bytes())["spec"]
        row = spec["competition"]
        seat = row["challenger_seat"]
        key = (spec["season"], spec["bots"][seat]["commit"], row["schedule_id"])
        if key == self.fail_once:
            self.fail_once = None
            raise RuntimeError("injected referee infrastructure failure")
        self.executed.append(key)
        samples = [[i, 0, 100, 20, 30, 50000 + i, False] for i in (0, 1)]
        (attempt / "decisions.jsonl").write_text("".join(json.dumps(s) + "\n" for s in samples))
        metrics = [{"timeouts": 0, "decision_percentiles_ns": {"p50": 50000, "p95": 50000, "max": 50000}}
                   for _ in range(2)]
        if row["phase"] == "pr" and row["schedule_id"].endswith("00-00-0"):
            (attempt / f"compile-{seat}.log").write_text(
                "\x1b[31mexample compiler fault at /run/private/source/bot.cpp token=private-test-token\n"
            )
            (attempt / f"seat-{seat}.log").write_text("<fixture error>\n")
            return {"status": "bot_fault", "fault": {"seat": seat, "code": "compile_error", "tick": 0},
                    "metrics": metrics}

        winner = seat if spec["seed"] % 4 != 0 else 1 - seat
        result = {"complete": True, "winner": winner, "tick": 100,
                  "crowns": [int(winner == 0), int(winner == 1)], "finish": "fixture"}
        output = {"status": "completed", "result": result, "metrics": metrics}
        if spec["replay_public"]:
            value = {"schema": replay.SCHEMA, "match_id": records.digest(spec), "result": result.copy(),
                     "frames": [{"tick": 0}, {"tick": result["tick"], "crowns": result["crowns"]}],
                     "events": [], "card_names": {}}
            value["result"].pop("complete")
            compressed = gzip.compress(records.canonical(value), mtime=0)
            (attempt / replay.FILE).write_bytes(compressed)
            output["replay"] = {"schema": replay.SCHEMA, "sha256": hashlib.sha256(compressed).hexdigest()}
        return output

    def shard(self, pr, head, stage, plan, i, n, prior=()):
        runtime = self.folder / f"worker-{pr}-{stage}-{i}"
        for bundle in prior:
            history.restore_stage(runtime, bundle, pr, head, self.AUTHOR)
        competition.evaluate_shard(plan, f"{i}/{n}", 2, runtime)
        output = self.folder / "incoming" / f"pr-{pr}-{head}-{stage}-{i}-of-{n}.zip"
        kwargs = dict(stage=stage, plan=plan, shard=(i, n))
        manifest = history.pack_stage(runtime, output, pr, head, self.AUTHOR, **kwargs)
        self.assertEqual(history.restore_stage(self.ledger, output, pr, head, self.AUTHOR, **kwargs), manifest)
        return runtime, output

    def run_pr_stages(self, pr, season, pr_count, full_count):
        base, head = self.open_pr(pr, lineup=(season == S2))
        before = len(self.executed)
        with chdir(self.folder / "trusted"):
            with self.assertRaisesRegex(ValueError, "approved preview"):
                competition.plan(base, head, self.AUTHOR, pr, "merged", 43, self.ledger)
            preview_plan = competition.plan(base, head, self.AUTHOR, pr, "preview", 42, self.ledger)
            self.assertEqual(preview_plan["version"]["season"], season)
            relative = f"submissions/{'s2' if season == S2 else 's1'}/{self.SLUG}"
            self.assertEqual(preview_plan["version"]["submission_path"], relative)
            self.assertEqual(len(preview_plan["games"]), pr_count)
            previews = []
            if season == S1:
                self.fail_once = (season, head, preview_plan["games"][0]["schedule_id"])
                worker = self.folder / f"worker-{pr}-preview-0"
                with self.assertRaisesRegex(RuntimeError, "injected referee infrastructure failure"):
                    competition.evaluate_shard(preview_plan, "0/4", 2, worker)
                failed = [status.parent.parent for status in worker.glob("matches/*/attempt-*/status.json")
                          if json.loads(status.read_bytes())["status"] == "environment_fault"]
                interrupted, = failed
                self.assertFalse((interrupted / history.RECEIPT).exists())
            for index in range(4):
                runtime, archive = self.shard(pr, head, "preview", preview_plan, index, 4)
                previews.append(archive)
                if index == 0:
                    self.assertIsNone(history.stage_manifest(self.ledger, pr, head, "preview"))
                    if season == S1:
                        self.assertTrue((interrupted / history.RECEIPT).exists())
                        self.assertEqual(len(list(interrupted.glob("attempt-*"))), 2)
                    calls = len(self.executed)
                    competition.evaluate_shard(preview_plan, "0/4", 2, runtime)
                    self.assertEqual(len(self.executed), calls)
                    self.assertEqual(history.pack_stage(runtime, archive, pr, head, self.AUTHOR,
                                                       stage="preview", plan=preview_plan, shard=(0, 4)),
                                     history.restore_stage(self.ledger, archive, pr, head, self.AUTHOR))
            approved = history.stage_manifest(self.ledger, pr, head, "preview")
            self.assertEqual(len(approved["games"]), pr_count)
            self.assertEqual(len(self.executed) - before, pr_count)
            self.assertFalse(portal.leaderboard(self.ledger)["s1" if season == S1 else "s2"])
            approved_receipts = {
                row["match_id"]: (self.ledger / "matches" / row["match_id"] / history.RECEIPT).read_bytes()
                for row in approved["games"]
            }

        bundle = self.folder / f"pr-{pr}-{head}-preview.zip"
        release.pack(bundle, previews[0].parent)
        restored = self.folder / "atomic-release"
        release.restore(bundle, restored)
        self.assertEqual(history.stage_manifest(restored, pr, head, "preview"), approved)
        summary = competition.stage_summary(restored, pr, head, "preview", "https://example.org/arena")
        self.assertIn(f"{pr_count} games", summary)
        self.assertIn("P95 0.050", summary)
        self.assertIn("Featured replay", summary)
        if "First candidate fault" in summary:
            self.assertIn("[redacted]", summary)
            self.assertNotIn("private-test-token", summary)
            self.assertNotIn("/run/private", summary)

        self.merge(pr, head, season)
        with chdir(self.folder / "trusted"):
            merge_sha = self.git("rev-parse", "FETCH_HEAD")
            merged = competition.plan(base, head, self.AUTHOR, pr, "merged", 43, self.ledger, merged_commit=merge_sha)
            self.assertEqual(merged["games"][:pr_count], approved["games"])
            self.assertEqual(len(merged["games"]), full_count)
            for index in range(6):
                self.shard(pr, head, "merged", merged, index, 6, previews)
                if index == 0:
                    self.assertIsNone(history.stage_manifest(self.ledger, pr, head, "merged"))
            formal = history.stage_manifest(self.ledger, pr, head, "merged")
            self.assertEqual(formal["games"][:pr_count], approved["games"])
            self.assertEqual(competition.plan(base, head, self.AUTHOR, pr, "merged", 43, self.ledger), formal)
        self.assertEqual(len(self.executed) - before, full_count)
        self.assertEqual(len(set(self.executed[before:])), full_count)
        self.assertEqual(len({g["match_id"] for g in formal["games"]}), full_count)
        for match_id, blob in approved_receipts.items():
            self.assertEqual((self.ledger / "matches" / match_id / history.RECEIPT).read_bytes(), blob)
        return previews[0]

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_fork_pr_shards_reuse_and_s1_only_overall(self):
        archive = self.run_pr_stages(1, S1, 144, 600)
        self.run_pr_stages(2, S2, 120, 300)

        site = self.folder / "site"
        report = self.folder / "repository" / "LEADERBOARD.md"
        records.publish_site(self.ledger, site, leaderboard_path=report)
        boards = json.loads((site / "leaderboard.json").read_bytes())
        first, = boards["s1"]
        second, = boards["s2"]
        overall, = boards["overall"]
        self.assertEqual(first["rank"], 1)
        self.assertEqual(second["rank"], 1)
        self.assertEqual(overall["rank"], 1)
        self.assertEqual(overall, first)
        for board, games in ((first, 600), (second, 300), (overall, 600)):
            self.assertEqual(board["wins"] + board["losses"] + board["draws"], games)
        self.assertEqual(len(second["lineup"]), 5)
        self.assertEqual(len(second["archetypes"]), 24)
        version = second["version"]
        schedule = history.stage_manifest(self.ledger, version["pr"], version["commit"], "merged")
        duel_series = Counter(game["series"] for game in schedule["games"] if game["category"] == "duel")
        self.assertEqual({row["series"]: sum(row["games"]) for row in second["series"]}, duel_series)
        self.assertEqual(report.read_bytes(), (site / "LEADERBOARD.md").read_bytes())
        self.assertTrue((site / S2 / "index.html").is_file())
        self.assertTrue(list(site.rglob("*.json.gz")))
        summary = self.summary.read_text()
        self.assertIn("New games 76 · reused 24", summary)
        self.assertIn("New games 30 · reused 20", summary)
        self.assertIn("compile_error", summary)
        self.assertIn("tick 0", summary)
        self.assertIn("&lt;fixture error&gt;", summary)
        self.assertIn("[redacted]", summary)
        self.assertNotIn("private-test-token", summary)
        self.assertNotIn("/run/private", summary)

        tampered = self.folder / "tampered" / archive.name
        tampered.parent.mkdir()
        with ZipFile(archive) as original, ZipFile(tampered, "w") as forged:
            for name in original.namelist():
                blob = original.read(name)
                if name.endswith("/receipt.json"):
                    payload = json.loads(blob)
                    payload["spec"]["seed"] += 1
                    blob = records.canonical(payload)
                forged.writestr(ZipInfo(name), blob)
        with self.assertRaises(ValueError):
            history.restore_stage(self.folder / "reject", tampered)
        self.assertFalse(list((self.folder / "reject").glob("matches/*/receipt.json")))
