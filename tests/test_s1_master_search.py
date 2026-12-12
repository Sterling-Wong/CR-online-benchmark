"""Check that a forecast continuation spends and draws only from the public hand."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tests import test_s1_cpp_anchors as anchors

PACKAGE = anchors.ROOT / "bots/master"


PROBE = r'''
#include "beam.hpp"
#include "screen.hpp"

#include <cassert>

using namespace s1;

void init(int) {}

cr::Action decide(const cr::Observation& obs) {
    const Board board(obs);
    auto view = obs;
    cr::Event ghost{};
    ghost.event_type = "action_executed";
    ghost.owner = 1 - obs.owner;
    ghost.card_id = Ghost.id;
    ghost.tick = obs.tick - 25;
    ghost.seq = 1;
    Screen screen;
    view.events = {ghost};
    screen.update(view);
    assert(!screen.block(Board(view)));
    ghost.event_type = "action_position_revealed";
    ghost.position = cr::Point{3500, obs.own_y(17500)};
    ghost.seq = 2;
    view.events = {ghost};
    screen.update(view);
    const auto play = screen.block(Board(view));
    assert(play && std::get<cr::Play>(*play).slot == 0);
    screen.update(view);
    assert(!screen.block(Board(view)));
    ghost.seq = 3;
    ghost.tick = obs.tick - 90;
    view.events = {ghost};
    screen.update(view);
    assert(!screen.block(Board(view)));
    for (int side : {0, 1}) {
        const int edge = side ? 16 : 1;
        auto sprint = obs;
        auto& mask = *sprint.placements[0];
        mask.visible_card_id = mask.effective_card_id = HogRider.id;
        mask.effective_cost = 4.;
        mask.bitmap = {};
        for (int col : {edge, side ? 14 : 3}) {
            const int index = sprint.own_row(14) * cr::columns + col;
            mask.bitmap[index / 8] |= 1u << (index % 8);
        }
        const auto choices = candidates(Board(sprint), Ledger{});
        assert(!choices.empty() && choices.front().point.x == edge + .5);
    }
    const Position defense{3.5, 9.5};
    const Candidate first{cr::play(0, 3, 9), &Knight, &Knight.stats, defense, 5., 3.};
    const Candidate same_slot{cr::play(0, 4, 9), &Knight, &Knight.stats, {4.5, 9.5}, 8., 3.};
    const Candidate other_slot{cr::play(2, 3, 9), &Musketeer, &Musketeer.stats, defense, 3., 4.};
    const auto in_hand = beam::continuations(board, {same_slot, other_slot}, &first);
    assert(!in_hand.empty() && in_hand.front().card->id == Musketeer.id);

    const auto after_draw = beam::continuations(board, {same_slot}, &first);
    assert(after_draw.size() == 1 && after_draw.front().card->id == Valkyrie.id);
    const auto without_draw = beam::continuations(board, {same_slot}, nullptr);
    assert(without_draw.size() == 1 && without_draw.front().card->id == Knight.id);
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterSearchTests(unittest.TestCase):
    def test_available_continuation_changes_after_first_play(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in ("beam.hpp", "forecast.hpp", "tactics.hpp", "screen.hpp"):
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
                    anchors.placement(source, seat, 0, 26000000, 3, [(6, 11)])
                    source["players"][seat]["next_card"] = 26000011
                    result = anchors.S1CppAnchorTests.observe(self, "probe", seat, source)
                    self.assertEqual(result, [{"kind": "wait"}])


if __name__ == "__main__":
    unittest.main()
