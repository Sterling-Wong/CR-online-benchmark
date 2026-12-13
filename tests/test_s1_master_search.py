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
#include "initiative.hpp"
#include "screen.hpp"

#include <cassert>

using namespace s1;

void init(int) {}

cr::Action decide(const cr::Observation& obs) {
    // Check both the hand and the issue time before crediting a response.
    Ledger enemy;
    enemy.seen[Cannon.id] = 1;
    enemy.seen[Log.id] = 2;
    enemy.plays = 4;
    auto answers = [&] {
        return initiative::answers(enemy, HogRider, HogRider.stats, {3.5, 14.5}, .5, 1.25);
    };
    assert(!answers()[0].card);
    enemy.plays = 5;
    enemy.upper = .5;
    assert(!answers()[0].card);
    enemy.upper = 2.;
    const auto reply = answers()[0];
    assert(reply.card && reply.card->id == Cannon.id && reply.delay == 2.);
    assert(!answers()[1].card);
    enemy.plays = 6;
    const auto against_swarm = initiative::answers(enemy, GoblinBarrel, GoblinBarrel.stats,
                                                    {3.5, 25.5}, .5, 1.25);
    assert(against_swarm[1].card && against_swarm[1].card->id == Log.id);
    assert(enemy.plays == 6 && enemy.seen.size() == 2 && enemy.upper == 2.);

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
    const beam::Reply left{&HogRider, {3.5, 17.5}}, right{&HogRider, {14.5, 17.5}};
    const auto keep = beam::response_to(board, nullptr, left);
    assert(keep && keep->card->id == Knight.id && lane(keep->point) == 0);
    const auto respond = beam::response_to(board, &first, right);
    assert(respond && respond->card->id == Valkyrie.id && lane(respond->point) == 1);
    const beam::Reply air{&Balloon, right.point};
    assert(!beam::response_to(board, &first, air));
    auto broke = first;
    broke.cost = 8.;
    assert(!beam::response_to(board, &broke, left));
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterSearchTests(unittest.TestCase):
    def test_available_continuation_changes_after_first_play(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in ("beam.hpp", "forecast.hpp", "tactics.hpp", "screen.hpp",
                           "initiative.hpp", "exchange.hpp", "contact.hpp", "spells.hpp", "profile.hpp"):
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
