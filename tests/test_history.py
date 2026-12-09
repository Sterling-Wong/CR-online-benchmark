import csv
import gzip
import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
import warnings
from zipfile import ZipFile

from referee import history, records, replay
from tests.test_portal import match


class ReleaseHistoryTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.runtime = self.root / "source"
        self.archive = self.root / "archive"
        self.author = "Alice"
        self.pr = 6

    def version(self, head, *, status="completed", public_replay=True, track=None,
                season="s1-preview", submission_path=None):
        receipt = match(season)
        spec = {**receipt["spec"], "runtime": "docker", "replay_public": public_replay}
        if track:
            for bot in spec["bots"]:
                bot["track"] = track
        if submission_path:
            spec["bots"][0]["submission_path"] = submission_path
        version = spec["bots"][0].copy()
        version.update(commit=head, status=status, updated_at=42)
        if season is not None:
            version["season"] = season
        spec["bots"][0]["commit"] = head
        result = {**receipt["result"], "crowns": [1, 0], "finish": "terminal"}
        mid = records.digest(spec)
        version["match_id"] = mid
        replay_payload = {
            "schema": replay.SCHEMA, "match_id": mid, "result": result,
            "frames": [{"tick": 0}, {"tick": result["tick"], "crowns": result["crowns"]}],
        }
        blob = gzip.compress(records.canonical(replay_payload), mtime=0)
        match_dir = self.runtime / "matches" / mid
        if status == "completed":
            outcome = {"status": "completed", "result": result,
                       "replay": {"schema": replay.SCHEMA, "sha256": hashlib.sha256(blob).hexdigest()}}
            records.atomic(match_dir / history.REPLAY, blob)
        else:
            outcome = {"status": "bot_fault", "fault": {"seat": 0, "code": "invalid_action"}}
        records.write(match_dir / history.RECEIPT, records.seal(spec, outcome))
        records.atomic(match_dir / "diagnostics.json", b'"private stderr"')
        records.write(self.runtime / "versions" / f"pr-{self.pr}-{head}.json",
                      {**version, "diagnostics": "private version diagnostics"})
        return version

    def pack(self, head):
        bundle = self.archive / f"pr-{self.pr}-{head}.zip"
        history.pack(self.runtime, bundle, self.pr, head, self.author)
        return bundle

    def members(self, bundle):
        with ZipFile(bundle) as archive:
            return {name: archive.read(name) for name in archive.namelist()}

    def overwrite(self, bundle, members):
        with ZipFile(bundle, "w") as archive:
            for name, data in members.items():
                archive.writestr(name, data)

    def test_restore_historical_and_current_versions_republish_and_repeat(self):
        target = self.root / "target"
        site = self.root / "pages"
        expected = set()
        for head, season in (("3" * 40, "s1-preview"), ("4" * 40, "s0-preview"), ("9" * 40, None)):
            version = self.version(head, season=season)
            expected.add(version["match_id"])
            bundle = self.pack(head)
            members = self.members(bundle)
            self.assertEqual(set(members), {history.VERSION, history.RECEIPT, history.REPLAY})
            self.assertNotIn(b"private", members[history.VERSION])
            original = bundle.read_bytes()
            self.assertEqual(self.pack(head).read_bytes(), original)
            self.assertEqual(history.restore(target, bundle, self.pr, head, self.author), version)
            self.assertEqual(history.restore(target, bundle), version)
            match_dir = target / "matches" / version["match_id"]
            self.assertEqual((match_dir / history.RECEIPT).read_bytes(), members[history.RECEIPT])
            self.assertEqual((target / "versions" / (bundle.stem + ".json")).read_bytes(), members[history.VERSION])
            self.assertEqual(history.pack(target, bundle, self.pr, head, self.author), version)
            self.assertEqual(bundle.read_bytes(), original)

        records.publish_site(target, site)
        with (site / "matches.csv").open(newline="") as stream:
            self.assertCountEqual([row["match_id"] for row in csv.DictReader(stream)], expected)
        self.assertEqual({path.name for path in (site / "replays").iterdir()},
                         {f"{mid}.json.gz" for mid in expected})

    def test_legacy_receipt_without_season_still_matches_its_s0_version(self):
        head = "2" * 40
        version = self.version(head, season=None)
        version["season"] = "s0-preview"
        records.write(self.runtime / "versions" / f"pr-{self.pr}-{head}.json", version)
        bundle = self.pack(head)
        self.assertEqual(history.restore(self.root / "legacy", bundle), version)
        members = self.members(bundle)
        members[history.VERSION] = records.canonical({**version, "season": "s1-preview"})
        self.overwrite(bundle, members)
        with self.assertRaisesRegex(ValueError, "receipt disagrees"):
            history.restore(self.root / "mismatch", bundle)

    def test_archive_checks_the_declared_track(self):
        head = "1" * 40
        version = self.version(head, track="code")
        bundle = self.pack(head)
        self.assertEqual(history.restore(self.root / "result", bundle)["track"], "code")
        members = self.members(bundle)
        members[history.VERSION] = records.canonical({**version, "track": "model"})
        self.overwrite(bundle, members)
        with self.assertRaisesRegex(ValueError, "disagrees"):
            history.restore(self.root / "invalid", bundle)

    def test_archive_retains_the_candidate_submission_tree(self):
        head = "7" * 40
        version = self.version(head, track="code", submission_path="submissions/s1/alice__demo")
        bundle = self.pack(head)
        self.assertEqual(history.restore(self.root / "current", bundle), version)
        members = self.members(bundle)
        members[history.VERSION] = records.canonical({**version, "submission_path": "submissions/s2/alice__demo"})
        self.overwrite(bundle, members)
        with self.assertRaisesRegex(ValueError, "frozen version identity"):
            history.restore(self.root / "wrong-season", bundle)
        members[history.VERSION] = records.canonical({k: v for k, v in version.items() if k != "submission_path"})
        self.overwrite(bundle, members)
        with self.assertRaisesRegex(ValueError, "receipt disagrees"):
            history.restore(self.root / "missing-path", bundle)

    def test_private_replay_and_bot_fault_have_no_replay_asset(self):
        for status, public_replay, head in (("completed", False, "5" * 40), ("failed", True, "8" * 40)):
            with self.subTest(status=status):
                version = self.version(head, status=status, public_replay=public_replay)
                bundle = self.pack(head)
                self.assertEqual(set(self.members(bundle)), {history.VERSION, history.RECEIPT})
                self.assertEqual(history.restore(self.root / status, bundle), version)

    def test_rejected_record_is_finalized_but_environment_failure_is_retryable(self):
        head = "6" * 40
        version = {"pr": self.pr, "commit": head, "author": self.author, "updated_at": 42,
                   "season": "s1-preview", "slug": "", "status": "failed"}
        path = self.runtime / "versions" / f"pr-{self.pr}-{head}.json"
        records.write(path, version)
        with self.assertRaisesRegex(ValueError, "no finalized result"):
            self.pack(head)
        version["reason"] = "preflight_failed"
        records.write(path, version)
        bundle = self.pack(head)
        self.assertEqual(set(self.members(bundle)), {history.VERSION})
        self.assertEqual(history.restore(self.root / "rejected", bundle), version)

    def test_reject_identity_digest_unexpected_members_and_conflicts(self):
        head = "7" * 40
        version = self.version(head)
        bundle = self.pack(head)
        target = self.root / "target"
        members = self.members(bundle)

        with self.assertRaisesRegex(ValueError, "filename"):
            history.restore(target, bundle, head="8" * 40)
        with self.assertRaisesRegex(ValueError, "identity"):
            history.restore(target, bundle, author="Bob")
        with self.assertRaises(ValueError):
            history.restore(target, bundle, pr=self.pr + 1)

        self.overwrite(bundle, {**members, "../outside": b"private"})
        with self.assertRaisesRegex(ValueError, "unexpected or duplicate"):
            history.restore(target, bundle)
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with ZipFile(bundle, "a") as archive:
                archive.writestr(history.VERSION, members[history.VERSION])
        with self.assertRaisesRegex(ValueError, "unexpected or duplicate"):
            history.restore(target, bundle)

        broken = members[history.RECEIPT].replace(b'"winner":0', b'"winner":1')
        self.overwrite(bundle, {**members, history.RECEIPT: broken})
        with self.assertRaisesRegex(ValueError, "invalid receipt"):
            history.restore(target, bundle)
        self.assertFalse((target / "matches").exists())

        replay = gzip.compress(b"wrong match", mtime=0)
        self.overwrite(bundle, {**members, history.REPLAY: replay})
        with self.assertRaisesRegex(ValueError, "replay checksum"):
            history.restore(target, bundle)

        updated = {**version, "updated_at": 99}
        self.overwrite(bundle, members)
        history.restore(target, bundle)
        self.overwrite(bundle, {**members, history.VERSION: records.canonical(updated)})
        with self.assertRaisesRegex(ValueError, "conflicts"):
            history.restore(target, bundle)
