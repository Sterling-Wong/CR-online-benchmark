"""Validate Master forecast timing and formation against locked S1 mechanics."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tests import test_s1_cpp_anchors as anchors


PROBE = r'''
#include "forecast.hpp"

#include <cassert>

using namespace s1;
using namespace s1::forecast;

void init(int) {}

cr::Action decide(const cr::Observation& obs) {
    assert(std::abs(next_swing(.5, .8, 1.25) - 1.75) < 1e-6);
    assert(std::abs(next_swing(1.75, 2., 1.25) - 3.) < 1e-6);
    assert(std::abs(next_swing(1., 8., 1.25) - 8.85) < 1e-6);
    assert(deployment_time(Golem.id) == 4. && deployment_time(Knight.id) == 2.);

    Field recruits;
    deploy(recruits, RoyalRecruits.stats, RoyalRecruits.id, {7.5, 13.5}, 7., true, false,
           deployment_time(RoyalRecruits.id), queue_seconds);
    assert(recruits.size() == 6);
    assert(recruits.front().point.x == 2. && recruits.back().point.x == 16.);
    assert(recruits.front().arrival == 1. && recruits.back().arrival == 1.5);

    Field field{piece(&Knight.stats, {3.5, 12.5}, 1000., 1000., 3., false, false, 0.)};
    std::vector<double> damage(1);
    std::vector<bool> struck(1);
    Candidate cast{cr::play(0, 3, 12), &Fireball, &Fireball.stats, {3.5, 12.5}, 0., 4.,
                   static_cast<double>(Fireball.stats.ranked_damage.value())};
    apply_spell_damage(cast, field, damage, struck, .4);
    assert(damage[0] == 0. && !struck[0]);
    field[0].point = {3.5, 7.5};
    apply_spell_damage(cast, field, damage, struck, 1.6);
    assert(damage[0] == 0. && !struck[0]);
    field[0].point = {3.5, 12.5};
    apply_spell_damage(cast, field, damage, struck, 1.6);
    assert(damage[0] == cast.spell_damage && struck[0]);

    field[0].point = {3.5, 12.5};
    field.push_back(piece(&Knight.stats, {4., 12.5}, 1000., 1000., 3., false, false, 0.));
    auto defender = piece(&Knight.stats, {3.5, 11.5}, 1000., 1000., 3., true, false, 0.);
    defender.target = 1;
    assert(choose_target(defender, field, 0.) == 1);
    field[1].health = 0.;
    assert(choose_target(defender, field, 0.) == 0);

    // Resolve both sides of a simultaneous exchange before scoring material.
    auto home = piece(nullptr, {3., 12.}, 1., 1000., 0., true, true, 0.);
    auto away = piece(nullptr, {3., 13.}, 1., 1000., 0., false, true, 0.);
    home.tower = away.tower = true;
    auto view = obs;
    view.phase = "overtime";
    const Board board(view);
    const auto deadline = Deadline::max();
    assert(value({home, away}, board, deadline, 4) == 0.);
    home.health = 1000.;
    assert(value({home, away}, board, deadline, 4) == finish_value);
    assert(value({away, home}, board, deadline, 4) == finish_value);
    std::swap(home.health, away.health);
    assert(value({home, away}, board, deadline, 4) == -finish_value);
    view.phase = "normal";
    const Board regulation(view);
    assert(value({home, away}, regulation, deadline, 4).value() > -finish_value);
    double loss = 0.;
    assert(value({home, away}, regulation, deadline, 4, nullptr, &loss));
    assert(loss == 1.); // overkill and enemy damage do not count
    home.king = true;
    assert(value({home, away}, regulation, deadline, 4) == -finish_value);
    if (obs.tick == 360) {
        const Board rush(obs);
        const auto actions = candidates(rush, Ledger{});
        assert(!intercept(rush, actions, Deadline::min()));
        const auto answer = intercept(rush, actions, deadline);
        assert(answer);
        return *answer;
    }
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterMechanicsTests(unittest.TestCase):
    def test_timing_formation_and_contact(self):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in ("forecast.hpp", "tactics.hpp"):
                shutil.copyfile(anchors.ROOT / "bots/master" / header, package / header)
            (package / "bot.cpp").write_text(PROBE)
            binary = Path(folder) / "bot"
            command = [sys.executable, "workspace/cpp/build.py", str(package), "--output", str(binary)]
            if not anchors.DOCKER:
                command.append("--local")
            subprocess.run(command, cwd=anchors.ROOT, check=True, timeout=60, capture_output=True)
            self.binaries = {"probe": binary}
            result = anchors.S1CppAnchorTests.observe(self, "probe", 0, anchors.visible(0))
            self.assertEqual(result, [{"kind": "wait"}])
            for seat in (0, 1):
                source = anchors.visible(seat, elixir=5.)
                source.update(tick=360, phase="normal")
                source["time"].update(elixir_multiplier=1, remaining_ms=162000)
                source["entities"] = [anchors.unit(seat, False, 12, "HogRider", 3500, 16000, 2400)]
                anchors.placement(source, seat, 0, 27000000, 3, [(8, 9)])
                self.assertEqual(anchors.S1CppAnchorTests.observe(self, "probe", seat, source), [
                    {"kind": "play_card", "hand_slot": 0, "target_grid": [8, anchors.grid_y(seat, 9)]},
                ])


if __name__ == "__main__":
    unittest.main()
