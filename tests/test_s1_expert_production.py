"""Staggered waves, appearance, impact and death in the public forecast."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tests import test_s1_cpp_anchors as anchors

PACKAGE = anchors.ROOT / "bots/expert"


PROBE = r'''
#include "contact.hpp"
#include <cassert>

using namespace contact;

void init(int) {}

cr::Action decide(const cr::Observation& obs) {
    Field tomb;
    deploy(tomb, Tombstone, Tombstone.stats, {9., 10.}, 3., true, 0.);
    assert(tomb.size() == 1 && tomb[0].spawn == Spawn::tomb);
    assert(tomb[0].birth == 1.75);
    produce(tomb, tomb[0], 1.8);
    assert(tomb.size() == 2 && tomb[0].birth == 2.25 && tomb[1].p.y > 10.);
    produce(tomb, tomb[0], 2.4);
    assert(tomb.size() == 3 && tomb[0].birth == 5.75);
    Piece observed = tomb[0];
    observed.second = false;
    production(observed, "Tombstone", 1.25, 0.);
    assert(observed.birth == 3.5);
    release(tomb, observed, 3.);
    assert(tomb.size() == 7 && tomb.back().arrival > 3. && tomb.back().ready == 3.5);

    Field furnace;
    deploy(furnace, FirespiritHut, FirespiritHut.stats, {4., 20.}, 4., false, 0.);
    assert(furnace.front().birth == 2.75);
    produce(furnace, furnace[0], 2.8);
    assert(furnace.front().birth == 7.75 && furnace.back().burst && furnace.back().p.y < 20.);
    release(furnace, furnace.front(), 3.);
    assert(furnace.size() == 2);

    Field drill;
    deploy(drill, GoblinDrill, GoblinDrill.stats, {3., 23.}, 4., true, 0.);
    assert(drill.size() == 1 && drill[0].building && drill[0].hp == 2098.);
    assert(drill[0].damage == 0. && drill[0].birth == 4.6);
    auto tower = body(nullptr, {3., 25.}, 4000., 4000., 0., false, true);
    tower.tower = true;
    tower.damage = tower.decay = 0.;
    assert(!tower.accepts(drill[0], 2.) && tower.accepts(drill[0], 3.));
    drill.push_back(tower);
    assert(project(drill, obs, 12).loss[0] == 0.);
    assert(project(drill, obs, 22).loss[0] == 32.);
    produce(drill, drill[0], 4.6);
    assert(drill.size() == 3 && drill.back().damage == 200.);
    release(drill, drill[0], 4.8);
    assert(drill.size() == 5 && drill.back().hp == 323.);
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1ExpertProductionTests(unittest.TestCase):
    def test_surviving_and_destroyed_producers(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in ("contact.hpp", "forecast.hpp", "spells.hpp"):
                shutil.copyfile(PACKAGE / header, package / header)
            (package / "bot.cpp").write_text(PROBE)
            binary = Path(folder) / "bot"
            command = [sys.executable, "workspace/cpp/build.py", str(package), "--output", str(binary)]
            if not anchors.DOCKER:
                command.append("--local")
            subprocess.run(command, cwd=anchors.ROOT, check=True, timeout=60, capture_output=True)
            self.binaries = {"probe": binary}
            for seat in (0, 1):
                with self.subTest(seat=seat):
                    source = anchors.visible(seat, elixir=8.)
                    result = anchors.S1CppAnchorTests.observe(self, "probe", seat, source)
                    self.assertEqual(result, [{"kind": "wait"}])


if __name__ == "__main__":
    unittest.main()
