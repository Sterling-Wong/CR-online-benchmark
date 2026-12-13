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
#include "planner.hpp"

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

    using namespace strategy;
    // Credit changes rate at the exact phase boundary. Orders use
    // command frames, even when the continuous release time is earlier.
    const Clock late{119.};
    assert(std::abs(late.credit(2.5) - 4. / 2.8) < 1.e-8);
    assert(late.release(4. / 2.8) == 2.5);
    assert(Clock{239.}.release(5. / 2.8) == 2.);
    assert(Clock{20.}.release(1.) == 3.);
    PublicCycle rotation;
    auto cards = rotation.ours(obs);
    assert(cards.hand[0].card->id == Knight.id && cards.queue[0].card->id == Valkyrie.id);
    const Clock clock{20.};
    cards.spend(clock, 0, 7., cards.hand[0]);
    assert(cards.hand[0].card->id == Valkyrie.id && cards.queue[3].card->id == Knight.id);
    assert(std::abs(cards.funds(clock, 7.) - 7.) < 1.e-8);
    assert(cards.ready(clock, 8., 7.) == 10.);
    assert(cards.integral(clock, 7.) < 70.);
    // Same final bank after hitting the cap. Waiting retains more
    // flexible resources in the intervening response window.
    const auto saved = rotation.ours(obs);
    assert(saved.funds(clock, 18.) == cards.funds(clock, 18.));
    assert(saved.integral(clock, 18.) > cards.integral(clock, 18.));

    Ledger known;
    known.plays = 5;
    known.seen = {{Cannon.id, 1}, {Knight.id, 2}, {Zap.id, 3}, {HogRider.id, 4}, {Skeletons.id, 5}};
    known.upper = 4.;
    Branch root{saved, rotation.theirs(known)};
    assert(root.foe.recover(Cannon.id) == 3.);
    assert(root.foe.recover(Knight.id) == 5.);
    assert(root.foe.recover(Skeletons.id) > 5.);
    const contact::Field field{};
    Planner planner{obs, field, clock, Planner::Time::time_point::max(), 75};
    Play hog{Tile::basic(HogRider.id), {3.5, 14.5}, 1, 0., true};
    auto line = root;
    auto cannon_reply = planner.guard(line, hog);
    assert(cannon_reply && cannon_reply.tile.card->id == Cannon.id && !cannon_reply.own);
    line.put(clock, cannon_reply);
    assert(line.foe.recover(Cannon.id) > 3. && line.foe.recover(Knight.id) == 3.);
    assert(root.foe.recover(Cannon.id) == 3. && root.n == 0);
    // An unseen guard is a branch-local hypothesis. It also rotates,
    // spends real budget and cannot be used twice on successive pushes.
    Branch blind{};
    blind.foe.initial = 10.;
    auto guess = planner.guard(blind, hog);
    assert(guess && guess.slot >= 0 && !blind.foe.hand[guess.slot]);
    blind.put(clock, guess);
    auto backup = planner.guard(blind, hog);
    assert(backup && backup.tile.card != guess.tile.card);
    assert(blind.foe.queue.back().card == guess.tile.card);
    assert(blind.foe.funds(clock, guess.at) == 10. - guess.tile.cost);
    assert(known.plays == 5 && known.seen.size() == 5);
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterSearchTests(unittest.TestCase):
    def test_available_continuation_changes_after_first_play(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in PACKAGE.glob("*.hpp"):
                shutil.copyfile(header, package / header.name)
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
