import csv
import json
import re
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from referee import anchors, portal, rating, records
from referee.diagnostics import owner_report


def match(season):
    alice = dict(name="=</script><script>alert(1)</script>", method="search",
                 sha256="1" * 64, pr=6, author="Alice", slug="alice__demo", commit="3" * 40)
    official = dict(name="Weak", official="weak", method="rule", sha256="2" * 64)
    spec = dict(season=season, bots=[alice, official], seed=1, deck_ids=["p01", "p02"],
                decks=[{"card_keys": ["knight"]}, {"sp": [{"d": 28000001}]}])
    if season is None:
        del spec["season"]
    if season == "s2-deckbuild":
        spec["deck_versions"] = ["a" * 64, "b" * 64]
    return records.seal(spec, {"status": "completed", "result": {"winner": 0, "tick": 42}})


class PortalTests(unittest.TestCase):
    def test_overall_is_s1_without_a_second_season_or_weak_reanchoring(self):
        with tempfile.TemporaryDirectory() as tmp:
            runtime = Path(tmp)
            game = match("s1-preview")
            version = {**game["spec"]["bots"][0], "season": "s1-preview", "updated_at": 42, "track": "code"}
            original = {entry["id"]: entry["sha256"] for entry in anchors.s1_legacy_anchors()["anchors"]}
            rows = []
            for name, scores in (("strong", (0, 0, 0, 1)), ("weak", (1, 1, 1, 0))):
                b = {**game["spec"]["bots"][1], "official": name, "sha256": original[name]}
                for index, score in enumerate(scores):
                    spec = {**game["spec"], "bots": [game["spec"]["bots"][0], b], "seed": index}
                    receipt = records.seal(spec, {"status": "completed", "result": {"winner": 1-score, "tick": 42}})
                    match_id = receipt["match_id"]
                    records.write(runtime / "matches" / match_id / "receipt.json", receipt)
                    rows.append({"match_id": match_id, "challenger_seat": 0})
            with patch("referee.history.series_for", return_value=[{"version": version, "games": rows}]):
                boards = portal.leaderboard(runtime, bootstrap=20)
        first, = boards["s1"]
        self.assertLess(first["rating"], 0)
        self.assertEqual(boards["overall"], [first])
        self.assertEqual(first["rank"], 1)
        first_id = portal._fit_id(version)
        graph = [(first_id, "official:strong", s) for s in (0, 0, 0, 1)]
        graph += [(first_id, "official:weak", s) for s in (1, 1, 1, 0)]
        fit = rating.fit_rating(graph, reference="official:strong", bootstrap=20)
        for key in ("rating", "low", "high"):
            self.assertEqual(first[key], fit[first_id][key])
        self.assertIn(f"{first['rating']:+.0f}", portal.markdown(boards))

    def test_s2_only_history_cannot_supply_overall_scores(self):
        historical = [{"rating": 900, "rank": 1}]
        with tempfile.TemporaryDirectory() as tmp, patch.object(portal, "_season_board", side_effect=[[], historical]):
            boards = portal.leaderboard(Path(tmp))
        self.assertEqual(boards, {"s1": [], "s2": historical, "overall": []})
        self.assertIn("100%", portal.markdown(boards))
        self.assertIn("S2 暂未开放", portal.markdown(boards))

    def test_public_tracks_keep_cross_matches_and_unclassified_history_separate(self):
        tracks = (
            (("code", "code"), "code"),
            (("model", "model"), "model"),
            (("code", "model"), "cross"),
            ((None, "code"), "legacy"),
            ((None, None), "legacy"),
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runtime = root / "runtime"
            output = root / "public"
            expected = {}
            for bot_tracks, group in tracks:
                fixture = match("s1-preview")
                for bot, track in zip(fixture["spec"]["bots"], bot_tracks, strict=True):
                    if track is not None:
                        bot["track"] = track
                outcome = {"status": "completed", "result": fixture["result"]}
                if group == "code":
                    outcome = {"status": "bot_fault", "fault": {"seat": 0, "code": "compile_error"}}
                receipt = records.seal(fixture["spec"], outcome)
                mid = receipt["match_id"]
                expected[mid] = (bot_tracks, group)
                records.write(runtime / "matches" / mid / "receipt.json", receipt)
            for pr, track in enumerate(("code", "model", None), start=1):
                job = {"pr": pr, "commit": str(pr) * 40, "status": "completed", "season": "s1-preview"}
                if track:
                    job["track"] = track
                records.write(runtime / "versions" / f"{pr}.json", job)

            records.publish(runtime, output)

            document = (output / "index.html").read_text()
            data = json.loads(re.search(r'id="portal-data">(.*?)</script>', document, re.S).group(1))
            self.assertEqual(data["season"], "s1-preview")
            self.assertEqual({
                item["id"]: (tuple(bot.get("track") for bot in item["bots"]), item["track"])
                for item in data["matches"]
            }, expected)
            self.assertEqual([job.get("track") for job in data["versions"]], ["code", "model", None])
            self.assertEqual([item["fault"] for item in data["matches"] if item["track"] == "code"],
                             ["compile_error"])
            with (output / "matches.csv").open(newline="") as stream:
                self.assertEqual({
                    row["match_id"]: tuple(row[key] or None for key in ("track_a", "track_b"))
                    for row in csv.DictReader(stream)
                }, {mid: bot_tracks for mid, (bot_tracks, _) in expected.items()})

    def test_legacy_official_profiles_use_confirmed_package_digest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runtime = root / "runtime"

            def add(season, bot, seed):
                fixture = match(season)
                spec = {**fixture["spec"], "bots": [fixture["spec"]["bots"][0], bot], "seed": seed}
                receipt = records.seal(spec, {"status": "completed", "result": fixture["result"]})
                mid = receipt["match_id"]
                records.write(runtime / "matches" / mid / "receipt.json", receipt)
                return mid

            known_sha = "2" * 64
            unknown_sha = "a" * 64
            ambiguous_sha = "b" * 64
            historical = {"name": "Weak", "sha256": known_sha}
            legacy_id = add("s0-preview", historical, 1)
            namesake_id = add("s0-preview", {**historical, "sha256": unknown_sha}, 1)
            community_id = add("s0-preview", {**historical, "author": "Bob", "slug": "Bob__weak"}, 1)
            ambiguous_id = add("s0-preview", {**historical, "sha256": ambiguous_sha}, 1)
            explicit_id = add("s0-preview", {**historical, "official": "weak", "method": "rule"}, 2)
            add("s2-deckbuild", {**historical, "sha256": ambiguous_sha, "official": "weak"}, 1)
            add("s2-deckbuild", {**historical, "sha256": ambiguous_sha, "official": "mid"}, 2)
            cross_season_sha = "c" * 64
            cross_season_id = add("s0-preview", {**historical, "sha256": cross_season_sha}, 3)
            add("s2-deckbuild", {**historical, "sha256": cross_season_sha, "official": "weak"}, 3)

            records.publish(runtime, root / "public")
            document = (root / "public/index.html").read_text()
            data = json.loads(re.search(r'id="portal-data">(.*?)</script>', document, re.S).group(1))
            bots = {row["id"]: row["bots"][1] for row in data["matches"]}
            self.assertEqual(bots[legacy_id]["id"], bots[explicit_id]["id"])
            self.assertEqual(bots[legacy_id]["method"], "rule")
            self.assertEqual(bots[cross_season_id]["id"], "official:weak")
            self.assertEqual(bots[namesake_id]["id"], "digest:" + unknown_sha)
            self.assertEqual(bots[community_id]["id"], "pr:bob__weak")
            self.assertEqual(bots[ambiguous_id]["id"], "digest:" + ambiguous_sha)
            receipt = json.loads((root / "public/receipts" / f"{legacy_id}.json").read_bytes())
            self.assertEqual(receipt["spec"]["bots"][1], historical)

    def test_public_season_projection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runtime = root / "runtime"
            preview = [match(season) for season in ("s1-preview", "s0-preview", None)]
            current = match("s2-deckbuild")
            current_id = current["match_id"]
            for receipt in (*preview, current):
                records.write(runtime / "matches" / receipt["match_id"] / "receipt.json", receipt)
            for i, version in enumerate((
                {"pr": 1, "commit": "4" * 40, "status": "failed"},
                {"pr": 2, "commit": "5" * 40, "status": "failed", "season": "s0-preview"},
                {"pr": 3, "commit": "6" * 40, "status": "failed", "season": "s1-preview"},
                {**current["spec"]["bots"][0], "season": "s2-deckbuild", "status": "completed",
                 "match_id": current_id, "diagnostics": "PRIVATE"},
            )):
                records.write(runtime / "versions" / f"{i}.json", version)
            entries = [{"kind": "withdrawal", "matches": [current_id]}]
            with patch("referee.portal.operations", return_value=entries):
                records.publish(runtime, root / "s1")
                records.publish(runtime, root / "s2", season="s2-deckbuild")

            with (root / "s1/matches.csv").open(newline="") as stream:
                self.assertEqual(
                    {row["match_id"]: row["sha256"] for row in csv.DictReader(stream)},
                    {receipt["match_id"]: receipt["sha256"] for receipt in preview},
                )
            for receipt in preview:
                published = root / "s1/receipts" / f'{receipt["match_id"]}.json'
                self.assertEqual(json.loads(published.read_bytes()), receipt)
            self.assertFalse((root / "s1/receipts" / f"{current_id}.json").exists())
            versions = json.loads((root / "s1/versions.json").read_bytes())
            self.assertEqual([version.get("season") for version in versions],
                             [None, "s0-preview", "s1-preview"])
            with (root / "s2/matches.csv").open(newline="") as stream:
                row, = csv.DictReader(stream)
            self.assertEqual(row["match_id"], current_id)
            self.assertEqual(row["deck_a_version"], "a" * 64)
            self.assertTrue(row["a"].startswith("'="))
            self.assertEqual(row["withdrawn"], "True")

            document = (root / "s2/index.html").read_text()
            self.assertNotIn("PRIVATE", document)
            self.assertNotIn("<script>alert(1)</script>", document)
            data = json.loads(re.search(r'id="portal-data">(.*?)</script>', document, re.S).group(1))
            record, = data["matches"]
            self.assertEqual(record["bots"][0]["name"], current["spec"]["bots"][0]["name"])
            self.assertEqual(record["bots"][0]["id"], data["versions"][0]["id"])
            self.assertEqual(record["decks"][1]["cards"], [28000001])
            self.assertTrue(record["withdrawn"])
            self.assertEqual((root / "s2/portal.js").read_bytes(),
                             (records.ROOT / "site/portal.js").read_bytes())
            self.assertNotIn("PRIVATE", (root / "s2/versions.json").read_text())

    def test_withdrawal_then_reinstatement(self):
        self.assertEqual(portal.withdrawn_matches([
            {"kind": "withdrawal", "matches": ["one", "two"]},
            {"kind": "reinstatement", "matches": ["two"]},
        ]), {"one"})

    def test_owner_diagnostics_filter(self):
        with tempfile.TemporaryDirectory() as tmp:
            runtime = Path(tmp)
            spec = {"bots": [{"author": "Alice"}, {"author": "Bob"}]}
            mid = records.digest(spec)
            attempt = runtime / "matches" / mid / "attempt-00001"
            records.write(attempt / "job.json", {"spec": spec})
            records.write(attempt / "status.json", {"status": "environment_fault", "reason": "private"})
            (attempt / "seat-0.log").write_text("Alice\n")
            (attempt / "seat-1.log").write_text("Bob\n")
            (attempt / "decisions.jsonl").write_text("[1,0,18,1,1,1]\n[0,5,43,2,2,2]\n[0")
            report = owner_report(runtime, mid, "alice")
            self.assertEqual(report["seats"], {0: {"stderr": "Alice\n", "decisions": [[5, 43, 2, 2, 2]]}})
            self.assertEqual(report["status"], "environment_fault")
            self.assertNotIn("private", json.dumps(report))
            with self.assertRaisesRegex(ValueError, "no seats belong"):
                owner_report(runtime, mid, "Carol")
            with self.assertRaisesRegex(ValueError, "expected a full match ID"):
                owner_report(runtime, "../outside", "Alice")


if __name__ == "__main__":
    unittest.main()
