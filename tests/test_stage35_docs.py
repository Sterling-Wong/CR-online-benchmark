"""Check shipped guide links, router destinations and generated result table shape."""
from pathlib import Path
import re
import subprocess
from urllib.parse import unquote, urlsplit
import unittest

from workspace.challenge import report

ROOT = Path(__file__).resolve().parents[1]


class ContestantGuideTests(unittest.TestCase):
    def test_repository_links(self):
        files = subprocess.check_output(
            ["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z", "--", "*.md"], cwd=ROOT)
        for name in files.decode().strip("\0").split("\0"):
            path = ROOT / name
            if not path.is_file():
                continue
            for value in re.findall(r"\]\(([^\s()]+)\)", path.read_text()):
                link = urlsplit(value)
                if link.scheme or link.netloc:
                    continue
                target = path.parent / unquote(link.path) if link.path else path
                with self.subTest(document=name, link=value):
                    self.assertTrue(target.exists(), "missing relative link target")
                    if link.fragment and target.suffix == ".md" and target.is_file():
                        headings = re.findall(r"^#{1,6}\s+(.+)$", target.read_text(), flags=re.M)
                        anchors = {re.sub(r"[^\w\- ]", "", h.lower()).replace(" ", "-") for h in headings}
                        self.assertIn(unquote(link.fragment), anchors)

    def test_development_routes_and_open_seasons(self):
        router = (ROOT / "AGENT_PROMPT.md").read_text()
        for target in ("seasons/s1-preview/CARDS.md", "seasons/s2-deckbuild/README.md",
                       "workspace/cpp/cr_arena.hpp", "workspace/templates/onnx/train_example.py"):
            self.assertIn(f"({target})", router)
        self.assertIn("S2 暂未开放", router)
        for season in ("s1", "s2"):
            self.assertTrue((ROOT / "submissions" / season).is_dir())
        self.assertFalse((ROOT / "workspace/templates/rule").exists())

    def test_challenge_table_has_one_separator_per_heading(self):
        rows = [line for line in report([], {}, ROOT).splitlines() if line.startswith("|")]
        self.assertEqual(len(rows[0].split("|")), len(rows[1].split("|")))
