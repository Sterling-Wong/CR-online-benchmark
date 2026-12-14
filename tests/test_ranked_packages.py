"""Ranked package preflight against real Git trees and public submission templates."""

from contextlib import chdir
import json
import runpy
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from referee import competition, packages
from referee.deckbuild import S1, S2, submitted_lineup
from referee.records import ROOT


EXAMPLES = ROOT / "submissions/_example"


def example(name):
    return packages.directory(EXAMPLES / name)


def with_metadata(files, **changes):
    metadata = json.loads(files["meta.json"])
    return {**files, "meta.json": json.dumps({**metadata, **changes}).encode()}


class RankedPackageChecks(unittest.TestCase):
    def test_profile_fields_required_for_ranked_submissions(self):
        files = example("s1/code")
        profile = dict(written_by="human+ai", model="Example AI", tool="Example editor",
                       description="Reads the visible board.", based_on="Official C++ template")
        candidate = with_metadata(files, **profile)
        version = packages.inspect(candidate, require_profile=True)
        self.assertEqual({key: version[key] for key in profile}, profile)
        invalid = [
            ("written_by", "automated"),
            ("model", None),
            ("model", ["Example AI"]),
            ("tool", 17),
            ("description", "  "),
            ("description", "x" * 513),
            ("based_on", {"repo": "example"}),
        ]
        for field, value in invalid:
            with self.subTest(field=field, value=value), self.assertRaisesRegex(ValueError, field):
                packages.inspect(with_metadata(candidate, **{field: value}), require_profile=True)

        for field in packages.PROFILE_FIELDS:
            with self.subTest(missing=field), self.assertRaisesRegex(ValueError, field):
                manifest = json.loads(candidate["meta.json"])
                del manifest[field]
                packages.inspect({**candidate, "meta.json": json.dumps(manifest).encode()}, require_profile=True)

    def test_notes_limit_is_in_bytes_and_requires_utf8(self):
        exact = ("裁" * 21845 + "x").encode()
        self.assertEqual(len(exact), 64 * 1024)
        for name in ("s1/code", "s1/model"):
            files = example(name)
            with self.subTest(name=name):
                full = packages.inspect({**files, "NOTES.md": exact}, require_profile=True)
                original = packages.inspect(files, require_profile=True)
                self.assertNotEqual(full["sha256"], original["sha256"])
                with self.assertRaisesRegex(ValueError, "64 KiB"):
                    packages.inspect({**files, "NOTES.md": exact + b"!"}, require_profile=True)
                with self.assertRaisesRegex(ValueError, "UTF-8|utf-8"):
                    packages.inspect({**files, "NOTES.md": b"bad UTF-8: \xff"}, require_profile=True)

    def test_s2_rejects_both_lineup_formats_in_one_package(self):
        one = example("s2/one-trick")
        five = example("s2/five-deck")
        with self.assertRaisesRegex(ValueError, "exactly one"):
            packages.inspect({**one, "decks.json": five["decks.json"]}, require_profile=True)


class GitRankedPackageChecks(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name)
        self.git("init", "--quiet", "-b", "main")
        self.git("config", "user.name", "Fixture")
        self.git("config", "user.email", "fixture@localhost")
        self.enterContext(patch.object(packages, "git", side_effect=self.git))

    def git(self, *args):
        return subprocess.check_output(["git", "-C", str(self.repo), *args])

    def commit(self, title):
        self.git("add", "submissions")
        self.git("commit", "-qm", title)
        return self.git("rev-parse", "HEAD").decode().strip()

    def write(self, relative, files):
        packages.materialize(files, self.repo / "submissions" / relative)

    def test_retiring_a_closed_release_sample_requires_complete_verified_deletion(self):
        classify = runpy.run_path(str(ROOT / ".github/scripts/classify-pr.py"))["is_submission"]
        files = example("s2/one-trick")
        self.write("_example/s2/one-trick", files)
        self.write("s2/alice__release-trial", with_metadata(files, name="Release check"))
        base = self.commit("release sample")
        trial = self.repo / "submissions/s2/alice__release-trial"
        (trial / "deck.json").unlink()
        partial = self.commit("partial deletion")
        self.assertTrue(classify(base, partial, True))
        for path in trial.iterdir():
            path.unlink()
        trial.rmdir()
        deleted = self.commit("retire sample")
        self.assertFalse(classify(base, deleted, True))
        self.assertTrue(classify(base, deleted, False))
        with patch("referee.deckbuild.OPEN_SEASONS", {S1, S2}):
            self.assertTrue(classify(base, deleted, True))
        self.write("s2/alice__release-trial", files)
        self.assertTrue(classify(deleted, self.commit("new sample submission"), True))
        self.git("rm", "-qr", "submissions/s2/alice__release-trial")
        self.write("s1/alice__submission", example("s1/code"))
        self.assertTrue(classify(base, self.commit("mixed with entry"), True))

    def test_retirement_never_classifies_custom_strategy_as_an_example(self):
        classify = runpy.run_path(str(ROOT / ".github/scripts/classify-pr.py"))["is_submission"]
        files = example("s2/one-trick")
        self.write("_example/s2/one-trick", files)
        self.write("s2/alice__release-trial", {**files, "bot.cpp": files["bot.cpp"] + b"// changed"})
        base = self.commit("custom strategy")
        self.git("rm", "-qr", "submissions/s2/alice__release-trial")
        self.assertTrue(classify(base, self.commit("remove custom entry"), True))

    def test_s2_closed_for_new_pr_and_old_plan_but_archives_still_readable(self):
        self.write("s1/alice__one", example("s1/code"))
        base = self.commit("base")
        self.write("s2/alice__two", example("s2/one-trick"))
        head = self.commit("S2")
        with self.assertRaisesRegex(ValueError, "S2 暂未开放"):
            packages.pull_request(base, head, "Alice")
        identity = packages.submission_identity(base, head, "Alice")
        files, version = packages.read_submission(identity)
        self.assertEqual(files, example("s2/one-trick"))
        version["pr"] = 12
        with patch.object(competition.history, "stage_manifest", return_value={"version": version}):
            with self.assertRaisesRegex(ValueError, "S2 暂未开放"):
                competition.plan(base, head, "Alice", 12, "merged", 42)
        with self.assertRaisesRegex(ValueError, "S2 暂未开放"):
            competition.evaluate_shard({"version": version}, "0/1", 1)

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_examples_pass_pr_preflight(self):
        samples = {
            "s1/code": (S1, "code", None),
            "s1/model": (S1, "model", None),
            "s2/one-trick": (S2, "code", "one-trick"),
            "s2/five-deck": (S2, "code", "5-deck"),
        }
        self.assertSetEqual({path.relative_to(EXAMPLES).as_posix() for path in EXAMPLES.glob("*/*")
                             if path.is_dir()}, set(samples))
        (self.repo / "submissions").mkdir()
        self.git("commit", "--allow-empty", "-qm", "base")
        base = self.git("rev-parse", "HEAD").decode().strip()
        for name, (season, track, mode) in samples.items():
            with self.subTest(name=name):
                self.git("checkout", "-q", "--detach", base)
                season_dir, example_id = name.split("/")
                slug = f"alice__{example_id}"
                expected = example(name)
                self.write(f"{season_dir}/{slug}", expected)
                head = self.commit(name)
                files, version = packages.pull_request(base, head, "Alice")
                self.assertEqual(files, expected)
                self.assertEqual((version["slug"], version["season"], version["track"]), (slug, season, track))
                self.assertEqual(version["commit"], head)
                self.assertEqual(version["submission_path"], f"submissions/{season_dir}/{slug}")
                if mode:
                    self.assertEqual(submitted_lineup(files)["mode"], mode)

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_s2_quota_uses_base_tree_and_allows_same_slug_updates(self):
        self.write("s2/alice__first", example("s2/one-trick"))
        self.write("s2/Sterling-Wong__first", example("s2/five-deck"))
        base = self.commit("existing S2 entries")
        self.write("s2/Alice__second", example("s2/five-deck"))
        head = self.commit("same author and track with a new slug")
        with self.assertRaisesRegex(ValueError, "slot already belongs to alice__first"):
            packages.pull_request(base, head, "alice")

        self.git("checkout", "-q", "--detach", base)
        (self.repo / "submissions/s2/alice__first/NOTES.md").write_text("Updated the original bot.")
        updated = self.commit("update original")
        files, version = packages.pull_request(base, updated, "Alice")
        self.assertEqual(version["slug"], "alice__first")
        self.assertIn("NOTES.md", files)

        self.git("checkout", "-q", "--detach", base)
        model = {**example("s1/model"), "deck.json": example("s2/one-trick")["deck.json"]}
        self.write("s2/alice__model", model)
        other_track = self.commit("choose the open model slot")
        _, version = packages.pull_request(base, other_track, "Alice")
        self.assertEqual((version["season"], version["track"]), (S2, "model"))

        self.git("checkout", "-q", "--detach", base)
        self.write("s1/alice__first", example("s1/code"))
        other_season = self.commit("submit to S1")
        _, version = packages.pull_request(base, other_season, "Alice")
        self.assertEqual(version["season"], S1)

        self.git("checkout", "-q", "--detach", base)
        self.write("s2/Sterling-Wong__second", example("s2/one-trick"))
        maintainer = self.commit("add a maintainer reference")
        _, version = packages.pull_request(base, maintainer, "sterling-wong")
        self.assertEqual((version["slug"], version["season"]), ("Sterling-Wong__second", S2))

    def test_historical_git_package_can_be_reloaded_without_ranked_profile(self):
        self.write("alice__base", example("s1/code"))
        base = self.commit("base")
        files = example("s1/model")
        original = json.loads(files["meta.json"])
        historical = {key: value for key, value in original.items() if key not in packages.PROFILE_FIELDS}
        files["meta.json"] = json.dumps(historical).encode()
        self.write("alice__historical", files)
        head = self.commit("historical submission")
        identity = {"author": "Alice", "commit": head, "season": S1, "slug": "alice__historical"}
        with self.assertRaisesRegex(ValueError, "written_by"):
            packages.read_submission(identity)
        with self.assertRaisesRegex(ValueError, "submission directory"):
            packages.pull_request(base, head, "Alice")
        stored, version = packages.read_submission(identity, require_profile=False)
        self.assertEqual(stored, files)
        self.assertEqual((version["season"], version["track"]), (S1, "model"))
        self.assertNotIn("written_by", version)
        self.assertEqual(version["sha256"], packages.inspect(files)["sha256"])


    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_directory_defines_season_and_one_pr_cannot_cross_seasons(self):
        self.git("commit", "--allow-empty", "-qm", "base")
        base = self.git("rev-parse", "HEAD").decode().strip()
        for path, files, error in (
                ("s1/alice__wrong", example("s2/one-trick"), "S1 uses fixed decks"),
                ("s2/alice__wrong", example("s1/code"), "exactly one"),
                ("s3/alice__wrong", example("s1/code"), "submissions/<season>"),
                ("alice__wrong", example("s1/code"), "submission directory")):
            with self.subTest(path=path):
                self.git("checkout", "-q", "--detach", base)
                self.write(path, files)
                head = self.commit("wrong season")
                with self.assertRaisesRegex(ValueError, error):
                    packages.pull_request(base, head, "Alice")

        self.git("checkout", "-q", "--detach", base)
        self.write("s1/alice__both", example("s1/code"))
        self.write("s2/alice__both", example("s2/five-deck"))
        head = self.commit("mixed season changes")
        with self.assertRaisesRegex(ValueError, "one season"):
            packages.pull_request(base, head, "Alice")

    @patch("referee.deckbuild.OPEN_SEASONS", {S1, S2})
    def test_legacy_s2_entry_keeps_slot_and_same_slug_can_move_to_s2(self):
        self.write("alice__first", example("s2/one-trick"))
        base = self.commit("legacy S2")
        self.write("s2/alice__second", example("s2/five-deck"))
        head = self.commit("occupied track")
        with self.assertRaisesRegex(ValueError, "slot already belongs to alice__first"):
            packages.pull_request(base, head, "Alice")

        self.git("checkout", "-q", "--detach", base)
        self.write("s2/alice__first", example("s2/five-deck"))
        head = self.commit("same slug in the new tree")
        files, version = packages.pull_request(base, head, "Alice")
        self.assertEqual(version["submission_path"], "submissions/s2/alice__first")
        self.assertEqual(files, example("s2/five-deck"))
        historical = {"author": "Alice", "commit": head, "season": S2, "slug": "alice__first"}
        old_files, _ = packages.read_submission(historical, require_profile=False)
        self.assertEqual(old_files, example("s2/one-trick"))
        key = competition.opponent_key({**version, "pr": 9})
        with chdir(self.repo):
            explicit, origin = competition.load_opponent(
                key, S2, duel=True, frozen=competition._origin({**version, "pr": 9}))
            self.assertEqual((explicit, origin["submission_path"]), (files, version["submission_path"]))
            archived, origin = competition.load_opponent(key, S2, duel=True)
            self.assertEqual(archived, old_files)
            self.assertNotIn("submission_path", origin)
            with self.assertRaisesRegex(ValueError, "frozen version identity"):
                competition.load_opponent(key, S1, duel=False, frozen=competition._origin({**version, "pr": 9}))



if __name__ == "__main__":
    unittest.main()
