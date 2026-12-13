"""Verify strategic control of candidate requests, work allocation and replanning."""

from pathlib import Path
import copy
import shutil
import subprocess
import sys
import tempfile
import unittest

from tests import test_s1_cpp_anchors as anchors


PROBE = r'''
#include "strategy.hpp"
#include <cassert>
using namespace strategy;

void init(int) {}

cr::Action decide(const cr::Observation& o) {
    s1::Ledger ledger;
    ledger.update(o);
    const World w(o,ledger,{});
    const auto idle = contact::project(w.field,o,48);
    const ValueHead v(w,idle);
    auto normal = allocate(w,v,false,false);
    if (o.hand_slots[1]) {
        auto mix = generate(w.board,w.field,{},{{Task::attack,1,1,0,Method::remote},
                                               {Task::attack,0,1,0,Method::bridge}},{},{},0,0);
        assert(mix.size() >= 3 && mix[1].intent == Intent::remote && mix[1].p.x >= 9.);
        assert(mix[2].intent == Intent::rush && mix[2].p.x < 9.);
        assert(v.window.card == nullptr);
    } else if (o.entities.empty()) {
        // An incomplete comparison never changes the ranking. A cheap
        // follow-up cannot redeem a line still worse than holding.
        std::vector<Line> paths(3);
        for (int i=0; i<3; ++i) paths[i].local.index = i;
        paths[0].forecast = 400.;
        paths[1].forecast = -300.;
        paths[1].extra = 200.;
        compare(paths,3);
        assert(paths[1].worth == 0.);
        paths[2].forecast = 700.;
        compare(paths,3);
        assert(paths[1].worth < 0. && paths[2].worth > 0. && paths[0].worth == 0.);
        // No short-list from the legacy tactics module. Different requests
        // must still produce different first moves from the legal mask.
        auto first = [&](int lane) {
            auto choices = generate(w.board,w.field,{},{{Task::attack,lane,2}},{},{},0,0);
            assert(choices.size() >= 2 && choices[0].intent == Intent::wait);
            assert(choices[1].card && choices[1].card->id == HogRider.id);
            assert((choices[1].p.x >= 9.) == lane);
            return choices[1].action;
        };
        assert(!plans::same(first(0),first(1)));
        assert(normal.goal == Goal::pressure);
        auto spent = ledger;
        spent.lower = spent.upper = 0.;
        const World exposed(o,spent,{});
        const ValueHead window(exposed,idle);
        assert(window.window.card && window.window.card->id == HogRider.id);
        auto exploit = allocate(exposed,window,false,false);
        assert(exploit.goal == Goal::exploit && exploit.tasks.front().card == window.window.card->id);
        assert(allocate(exposed,window,false,true).goal == Goal::protect);
        auto force = generate(w.board,w.field,{},exploit.tasks,{},{},0,0);
        assert(force.size() > 1 && force[1].card && force[1].card->id == window.window.card->id && force[1].p.y >= 12.);
        assert(allocate(w,v,true,false).goal == Goal::close);
        auto defend = allocate(w,v,false,true);
        assert(defend.goal == Goal::protect && defend.tasks[0].task == Task::defend);
        assert(defend.roots > normal.roots && defend.pairs < normal.pairs);
        Plan follow{Task::attack,0,o.tick+25,o.tick+60,w.lead,ledger.plays,HogRider.id,4.};
        assert(follow.live(w,v));
        Plan opposite = follow;
        opposite.lane = 1;
        Contingency choice{follow,opposite,Knight.id,o.tick+25,ledger.plays};
        auto declined = choice, surprise = choice, stop = choice;
        assert(!choice.observe(w,v).next && choice.guard == Knight.id);
        declined.reveal = o.tick;
        assert(declined.observe(w,v).next && declined.open.lane == 0);
        auto be = ledger;
        be.seen[Knight.id] = ++be.plays;
        const World answered(o,be,{});
        assert(choice.observe(answered,v).lane == 1 && !choice.guard);
        stop.blocked = {};
        assert(!stop.observe(answered,v).next && !stop.guard);
        surprise.guard = Cannon.id;
        assert(!surprise.observe(answered,v).next && !surprise.guard);
        follow.lead++;
        assert(!follow.live(w,v));
        follow.lead--;
        follow.expires = o.tick-1;
        assert(!follow.live(w,v));
    } else {
        assert(normal.goal == Goal::protect && normal.lane == 1);
        Plan follow{Task::attack,0,o.tick+25,o.tick+60,w.lead,ledger.plays-1,HogRider.id,4.};
        assert(!follow.live(w,v));
    }
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterStrategyTests(unittest.TestCase):
    def test_requests_and_replanning(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in (anchors.ROOT / "bots/master").glob("*.hpp"):
                shutil.copyfile(header, package / header.name)
            (package / "bot.cpp").write_text(PROBE)
            binary = Path(folder) / "strategy"
            command = [sys.executable, "workspace/cpp/build.py", str(package), "--output", str(binary)]
            if not anchors.DOCKER:
                command.append("--local")
            subprocess.run(command, cwd=anchors.ROOT, check=True, timeout=90)
            self.binaries = {"strategy": binary}
            for seat in (0, 1):
                source = anchors.visible(seat, elixir=9.)
                anchors.placement(source, seat, 0, 26000021, 4, [(3, 14), (14, 14)])
                mixed = copy.deepcopy(source)
                anchors.placement(mixed, seat, 1, 28000004, 3, [(3, 25), (14, 25)])
                attack = dict(source, entities=[anchors.unit(seat, False, 51, "HogRider", 14500, 10200, 2711)])
                result = anchors.S1CppAnchorTests.observe(self, "strategy", seat, source, mixed, attack)
                self.assertEqual(result, [{"kind": "wait"}] * 3)
