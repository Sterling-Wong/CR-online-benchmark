import base64
import hashlib
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase, mock

from referee.s1_cloud import partition, trial_jobs
from workspace.s1_evidence import main as recover


class HostedTrialTests(TestCase):
    def test_training_pairs_and_shards(self):
        entries = {name: name for name in ("expert", "master")}
        games = trial_jobs(entries, "expert/master", "first-pilot")
        self.assertEqual(games, trial_jobs(entries, "expert/master", "first-pilot"))
        self.assertEqual(len(games), 4)
        shards = [partition(games, f"{i}/2") for i in range(2)]
        self.assertEqual(shards[0] + shards[1], games)
        self.assertEqual({shard[0][3]["competition"]["category"] for shard in shards}, {"cross", "mirror"})
        for left, right in shards:
            self.assertEqual(left[0], right[0][::-1])
            self.assertEqual(left[1:3], right[1:3])
            self.assertIn(left[2], range(1, 10001))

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
