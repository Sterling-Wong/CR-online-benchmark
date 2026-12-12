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

    auto tower = piece(nullptr, {3.5, 25.5}, 4858., 4858., 0., false, true, 0.);
    tower.tower = true;
    auto miner = piece(&Miner.stats, {2.5, 25.5}, 1934., 1934., 3., true, false, 0.);
    const double swing = miner.damage * miner.attack_interval;
    assert(std::abs(swing - 310.) < 1e-6);
    assert(std::abs(swing * miner.crown_modifier - 62.) < 1e-6);
    auto shooter = piece(&Musketeer.stats, {3.5, 18.03}, 1000., 1000., 4., true, false, 0.);
    assert(std::abs(reach(shooter, tower) - 7.5) < 1e-6);
    assert(reach(shooter, tower) >= 25.5 - shooter.point.y);
    tower.tower = false;
    assert(reach(shooter, tower) < 25.5 - shooter.point.y);

    assert(spell_hits(Log, {3.5, 14.5}, {3.5, 25.5}, 1.95, .9));
    assert(!spell_hits(Log, {3.5, 13.5}, {3.5, 25.5}, 1.95, .9));
    assert(!spell_hits(BarbLog, {3.5, 14.5}, {3.5, 25.5}, 1.3, .9));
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

    Ledger opening;
    Candidate rush{cr::play(0, 1, 14), &HogRider, &HogRider.stats, {1.5, 14.5}, 3., 4.};
    for (int owner : {0, 1}) {
        auto events = obs;
        events.owner = owner;
        events.tick = 150;
        auto play = [owner](int seq, int tick, int who, cr::Id card, int x, int y) {
            return cr::Event{seq, tick, who, "action_executed", card, std::nullopt,
                             cr::Point{x, owner ? 32000-y : y}, cr::Json(cr::Json::Object{})};
        };
        Ledger memory;
        events.events = {play(1, 100, owner, HogRider.id, 16500, 14500),
                         play(2, 125, 1-owner, Knight.id, 3500, 22500),
                         play(3, 145, 1-owner, Cannon.id, 9500, 22500)};
        memory.update(events);
        memory.update(events);
        assert(memory.plays == 2 && memory.replies.history.size() == 1);
        assert(!repeated_reply(memory, rush));
        memory.plays += 4;
        memory.upper = 1.;
        assert(!repeated_reply(memory, rush));
        memory.upper = 6.;
        const auto counter = repeated_reply(memory, rush);
        assert(counter && counter->id == Cannon.id && counter->elapsed == 45);
        assert(counter->point.x == 8.5 && counter->point.y == 22.5);
        auto same_lane = rush;
        same_lane.point.x = 16.5;
        assert(repeated_reply(memory, same_lane)->point.x == 9.5);
        events.tick = 400;
        events.events = {play(4, 200, owner, RoyalHogs.id, 2500, 14500),
                         play(5, 400, 1-owner, Knight.id, 2500, 21500)};
        memory.update(events);
        assert(!memory.replies.history.contains(RoyalHogs.id));
    }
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

    Field barrel;
    Candidate roll{cr::play(0, 3, 10), &BarbLog, &BarbLog.stats, {3.5, 10.5}, 0., 2.,
                   spell_damage(BarbLog, BarbLog.stats)};
    assert(s1::forecast::apply(barrel, roll) && barrel.size() == 1);
    const auto& body = barrel.front();
    assert(body.own && body.point.x == 3.5 && body.point.y == 15.);
    assert(body.health == 1145. && body.delay == 3.5);
    assert(!can_hit(tower, body, 2.4) && can_hit(tower, body, 2.5));

    Candidate quake{cr::play(0, 5, 23), &Earthquake, &Earthquake.stats, {5.5, 23.5}, 0., 3.,
                    spell_damage(Earthquake, Earthquake.stats)};
    auto crown = tower;
    crown.tower = true;
    Field targets{crown, piece(&Cannon.stats, {8.5, 22.5}, 1316., 1316., 3., false, true, 0.),
                  piece(&Knight.stats, {7.5, 24.5}, 2100., 2822., 3., false, false, 0.)};
    std::vector<double> losses(3);
    std::vector<bool> hit(3);
    for (int step = 0; step < 14; ++step) {
        if (step == 5)
            targets[2].point.y = 16.;
        apply_spell_damage(quake, targets, losses, hit, step * simulation_step);
        if (step == 3)
            assert(losses[1] == 0.);
        if (step == 4)
            assert(losses[1] == 455.);
    }
    assert(losses[0] == Earthquake.ranked_crown_damage);
    assert(losses[1] == 1365. && losses[2] == 130.);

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
    tower.tower = true;
    tower.damage = 0.;
    tower.health = 600.;
    auto bandit = piece(&Assassin.stats, {3.5, 18.5}, 1447., 1447., 3., true, false, 0.);
    assert(value({bandit, tower}, board, deadline, 3).value() < finish_value);
    assert(value({bandit, tower}, board, deadline, 5) == finish_value);
    bandit.point.y = 21.;
    assert(!begin_dash(bandit, tower, 0.));
    bandit.point.y = 18.5;
    assert(begin_dash(bandit, tower, 0.));
    bandit.target = 0;
    assert(choose_target(bandit, {tower, field.front()}, .4) == 0);
    tower.health = 0.;
    assert(choose_target(bandit, {tower}, .4) == -1);
    assert(bandit.landing < 0.);
    tower.health = 1050.;
    auto prince = piece(&Prince.stats, {3.5, 18.5}, 3067., 3067., 5., true, false, 0.);
    assert(value({prince, tower}, board, deadline, 9) == finish_value);
    prince.point.y = 22.5;
    assert(value({prince, tower}, board, deadline, 3).value() < finish_value);
    assert(value({home, away}, board, deadline, 4) == 0.);
    home.health = 1000.;
    assert(value({home, away}, board, deadline, 4) == finish_value);
    assert(value({away, home}, board, deadline, 4) == finish_value);
    std::swap(home.health, away.health);
    assert(value({home, away}, board, deadline, 4) == -finish_value);
    view.phase = "normal";
    const Board regulation(view);
    assert(value({home, away}, regulation, deadline, 4).value() > -finish_value);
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
            result = anchors.S1CppAnchorTests.observe(self, "probe", 0, anchors.visible(0))
            self.assertEqual(result, [{"kind": "wait"}])


if __name__ == "__main__":
    unittest.main()
