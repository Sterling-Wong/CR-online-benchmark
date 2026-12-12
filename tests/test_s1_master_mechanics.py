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

    auto pending = obs;
    cr::Entity archer{};
    archer.name = "EliteArcherHero";
    archer.owner = 1 - obs.owner;
    archer.entity_kind = "character";
    archer.max_hitpoints = 846;
    archer.position = cr::Point{14707, 15085};
    pending.entities = {archer};
    const Board visible(pending);
    assert(visible.units.size() == 1 && visible.units.front().health == 846.);
    pending.entities.front().hitpoints = 425;
    assert(Board(pending).units.front().health == 425.);
    pending.entities.front().hitpoints = 0;
    assert(Board(pending).units.empty());

    // King towers can wake at full HP. A fallen princess is not
    // guaranteed to leave a zero-HP row in live observations.
    for (int fallen : {0, 1}) {
        auto captured = obs;
        std::erase_if(captured.towers, [&](const auto& tower) {
            return tower.owner == fallen && tower.tower_kind == "princess_right";
        });
        for (auto& player : captured.players)
            player.crowns = player.owner != fallen ? 1 : 0;
        const Board position(captured);
        for (const auto& tower : captured.towers)
            if (tower.tower_kind == "king")
                assert(awake(tower, position) == (tower.owner == fallen));
    }

    auto forward = obs;
    const auto has_route = [&](double x, double y) {
        const auto actions = candidates(Board(forward), Ledger{});
        return std::ranges::any_of(actions, [&](const Candidate& c) {
            return c.point.x == x && c.point.y == y;
        });
    };
    assert(has_route(1.5, 14.5) && !has_route(16.5, 14.5));
    assert(!has_route(9.5, 20.5));
    std::erase_if(forward.towers, [&](const auto& t) {
        return t.owner != obs.owner && t.tower_kind == "princess_right";
    });
    for (auto& player : forward.players)
        player.crowns = player.owner == obs.owner ? 1 : 0;
    assert(has_route(9.5, 20.5));

    Ledger opening;
    Candidate rush{cr::play(0, 1, 14), &HogRider, &HogRider.stats, {1.5, 14.5}, 3., 4.};
    assert(unseen_reply(opening, rush) == &Cannon && opening.seen.empty());
    assert(intercept_point(Cannon, rush.point).x == 8.5);
    assert(intercept_point(Cannon, {16.5, 14.5}).x == 9.5);
    opening.upper = 2.;
    assert(!unseen_reply(opening, rush));
    opening.upper = 6.;
    opening.seen[Cannon.id] = ++opening.plays;
    assert(!unseen_reply(opening, rush) && !observed_reply(opening, rush));
    opening.plays += 4;
    assert(observed_reply(opening, rush) && observed_reply(opening, rush)->id == Cannon.id);
    rush.card = &Balloon;
    rush.stats = &Balloon.stats;
    assert(unseen_reply(opening, rush) == &Musketeer);
    rush.point.y = 3.5;
    assert(!unseen_reply(opening, rush));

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
    Exposure loss;
    assert(value({home, away}, regulation, deadline, 4, nullptr, &loss).value() > -finish_value);
    assert(loss.loses_tower && loss.damage == 1.);
    Exposure safe;
    assert(value({home}, regulation, deadline, 4, nullptr, &safe));
    assert(!safe.loses_tower && safe.damage == 0.);
    view.remaining_ms = 1500;
    assert(value({home, away}, Board(view), deadline, 4) == -finish_value);
    view.remaining_ms = 100;
    view.phase = "overtime";
    home.health = 300.;
    away.health = 500.;
    home.delay = away.delay = 5.;
    assert(value({home, away}, Board(view), deadline, 4) == -finish_value);
    away.health = 200.;
    assert(value({home, away}, Board(view), deadline, 4) == finish_value);
    view.phase = "normal";
    home.health = 1.;
    away.health = 1000.;
    home.delay = away.delay = 0.;
    assert(value({home, away}, Board(view), deadline, 4) == -finish_value);
    home.king = true;
    assert(value({home, away}, regulation, deadline, 4) == -finish_value);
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
            for seat in (0, 1):
                view = anchors.visible(seat)
                anchors.placement(view, seat, 0, 26000021, 4, [(1, 14), (9, 20)])
                result = anchors.S1CppAnchorTests.observe(self, "probe", seat, view)
                self.assertEqual(result, [{"kind": "wait"}])


if __name__ == "__main__":
    unittest.main()
