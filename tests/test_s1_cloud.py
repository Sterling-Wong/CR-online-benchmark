import base64
import hashlib
from collections import Counter
from io import StringIO
import json
from pathlib import Path
from subprocess import CalledProcessError
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest import TestCase, mock

from engine.runtime import LOCK
from engine.season import load_season
from referee import records, s1_cloud
from referee.runner import LIMITS, limits_for
from referee.s1_cloud import STANDARD_SEEDS, partition, trial_jobs
from workspace.s1_evidence import main as recover


class HostedTrialTests(TestCase):
    def test_training_pairs_and_shards(self):
        entries = {name: name for name in ("expert", "master")}
        with self.assertRaisesRegex(ValueError, "event ID"):
            trial_jobs(entries, "expert/master", "bad_id")
        games = trial_jobs(entries, "expert/master", "first-pilot")
        self.assertEqual(games, trial_jobs(entries, "expert/master", "first-pilot"))
        self.assertEqual(len(games), 4)
        self.assertEqual([(g[1], g[2]) for g in games],
                         [(["p19", "p19"], 932)] * 2 + [(["p15", "p13"], 480)] * 2)
        shards = [partition(games, f"{i}/2") for i in range(2)]
        self.assertEqual(shards[0] + shards[1], games)
        self.assertEqual({shard[0][3]["competition"]["category"] for shard in shards}, {"cross", "mirror"})
        for left, right in shards:
            self.assertEqual(left[0], right[0][::-1])
            self.assertEqual(left[1:3], right[1:3])
            self.assertIn(left[2], range(1, 10001))

    def test_standard_training_covers_all_decks_and_preserves_openings(self):
        entries = {name: name for name in ("expert", "master", "master_previous")}
        games = trial_jobs(entries, "expert/master", "sweep", suite="standard")
        other = trial_jobs(entries, "master_previous/master", "sweep", suite="standard")
        self.assertEqual([g[1:3] for g in games], [g[1:3] for g in other])
        self.assertEqual(len(games), 144)
        pilot_seeds = {g[2] for g in trial_jobs(entries, "expert/master", "sweep")}
        self.assertTrue(all(g[2] in STANDARD_SEEDS and g[2] not in pilot_seeds for g in games))
        self.assertEqual(len({g[2] for g in games}), 72)

        rows = [g[3]["competition"] for g in games]
        self.assertEqual(Counter(r["category"] for r in rows), {"mirror": 48, "cross": 96})
        self.assertEqual(sum(g[3]["replay_public"] for g in games), 12)
        self.assertEqual(len({tuple(sorted(g[1])) for g in games}), 72)
        for left, right in zip(games[::2], games[1::2], strict=True):
            self.assertEqual(left[0], right[0][::-1])
            self.assertEqual(left[1:3], right[1:3])
            self.assertEqual(left[3]["replay_public"], right[3]["replay_public"])

        for count in (1, 2, 3, 4, 6, 8, 13, 72):
            shards = [partition(games, f"{i}/{count}") for i in range(count)]
            received = Counter(g[3]["competition"]["schedule_id"] for shard in shards for g in shard)
            self.assertEqual(received, {r["schedule_id"]: 1 for r in rows})
            self.assertLessEqual(max(map(len, shards)) - min(map(len, shards)), 2)
            for shard in shards:
                paired = Counter(g[2] for g in shard)
                self.assertTrue(all(n == 2 for n in paired.values()))
                if count <= 4:
                    self.assertEqual(len({deck for g in shard for deck in g[1]}), 24)

    def test_baseline_reads_only_official_tracked_source(self):
        commit = "a" * 40
        with (mock.patch.object(s1_cloud.packages, "git", side_effect=[b"commit\n", b""]) as git,
              mock.patch.object(s1_cloud.packages, "read_git_package",
                                return_value=({"bot.cpp": b"source"}, {"track": "code"})) as read):
            baseline = s1_cloud._baseline("master_previous/master", commit)
        git.assert_has_calls([mock.call("cat-file", "-t", commit), mock.call("merge-base", "--is-ancestor", commit, "HEAD")])
        read.assert_called_once_with(commit, "bots/master", season="s1-preview")
        self.assertEqual(baseline["master_previous"][1], {"official": "master_previous", "baseline_commit": commit})
        with (mock.patch.object(s1_cloud.packages, "git", side_effect=[b"commit\n", CalledProcessError(1, ["git"])]),
              self.assertRaisesRegex(ValueError, "trusted checkout")):
            s1_cloud._baseline("master_previous/master", commit)
        with self.assertRaisesRegex(ValueError, "full baseline commit"):
            s1_cloud._baseline("master_previous/master", "main")

    def test_offline_analysis_pools_samples_and_classifies_fault_by_bot(self):
        with TemporaryDirectory() as tmp:
            runtime = Path(tmp)
            pair = "expert/master"
            event = "audit-study"
            entries = {name: name for name in pair.split("/")}
            jobs = trial_jobs(entries, pair, event, suite="standard")
            args = SimpleNamespace(pair=pair, suite="standard", event=event, runtime=runtime,
                                   output=runtime / "report.json", baseline_commit=None, allow_partial=False)
            pool = load_season()
            for seat, (names, decks, seed, options) in enumerate(g for g in jobs if not g[3]["replay_public"]):
                timings = [{"steps": len(ns), "ranked_decision_ns": ns, "timeouts": 0,
                            "decision_percentiles_ns": {"p95": max(ns)}} for ns in ([1000] * 99, [12000])]
                spec = {"bots": [{"official": name, "track": "code", "sha256": records.digest(name)} for name in names],
                        "deck_ids": decks, "decks": [pool["decks"][key] for key in decks], "settings": pool["settings"],
                        "seed": seed, "season": "s1-preview", **options,
                        "referee_sha256": "same", "image": "same", "engine_build": "same", "crforge_lock": LOCK,
                        "runtime": "docker", "limits": LIMITS, "seat_limits": [limits_for("code")] * 2}
                outcome = {"status": "bot_fault", "fault": {"seat": 1, "code": "timeout_limit"}, "metrics": timings}
                receipt = records.seal(spec, outcome)
                records.write(runtime / "matches" / receipt["match_id"] / "receipt.json", receipt)
                if seat == 1:
                    break
            with self.assertRaisesRegex(ValueError, "missing 142"):
                s1_cloud.analyze(args)
            args.allow_partial = True
            s1_cloud.analyze(args)
            summary = json.loads(args.output.read_bytes())
            self.assertEqual(summary["games"], 2)
            self.assertEqual(summary["planned"], 144)
            self.assertEqual(summary["decision_timings"]["expert"], {"steps": 100, "p95_us": 1})
            self.assertEqual(summary["faults_by_bot"], {"expert": {"timeout_limit": 1}, "master": {"timeout_limit": 1}})
            self.assertEqual(summary["matchups"], {"expert/master": {"loss": 1, "win": 1}})

    def test_download_log_bundle(self):
        raw = b"example compressed receipt"
        prefix = "job\tstep\t2026-01-01T00:00:00Z S1EVIDENCE pilot-a "
        line = prefix + "0 " + base64.b64encode(raw).decode() + "\n"
        checksum = prefix + "1 sha256=" + hashlib.sha256(raw).hexdigest() + "\n"
        with TemporaryDirectory() as tmp:
            dest = Path(tmp) / "bundle"
            with mock.patch("sys.argv", ["s1_evidence", "pilot-a", str(dest)]):
                with mock.patch("sys.stdin", StringIO(line + checksum)):
                    recover()
                self.assertEqual(dest.read_bytes(), raw)
                with mock.patch("sys.stdin", StringIO(line)), self.assertRaises(ValueError):
                    recover()
