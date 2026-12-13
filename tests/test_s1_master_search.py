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
#include "search.hpp"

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

    // Judge the timing of a defense from completed visible exchanges
    // only. Repeated events and the wrong side cannot add a second hit.
    Reactions habits;
    cr::Event run{};
    run.tick = 20;
    run.owner = obs.owner;
    run.position = cr::Point{3500, obs.own_y(14500)};
    run.card_id = HogRider.id;
    auto stop = run;
    stop.tick = 45;
    stop.owner = 1 - obs.owner;
    stop.position = cr::Point{7500, obs.own_y(21500)};
    stop.card_id = Cannon.id;
    habits.observe(obs, run);
    habits.observe(obs, stop);
    habits.observe(obs, stop);
    habits.settle(70);
    assert(habits.size == 0 && habits.quick() == .5);
    habits.settle(75);
    assert(habits.size == 1 && habits.quick() > .5);
    run.tick = 100;
    habits.observe(obs, run);
    stop.tick = 125;
    stop.position = cr::Point{14500, obs.own_y(21500)};
    habits.observe(obs, stop);
    habits.settle(155);
    assert(habits.size == 2 && habits.quick() == .5);

    contact::Field incoming;
    contact::deploy(incoming, GoblinBarrel, GoblinBarrel.stats, {3.5, 25.5}, 3., true, 0.);
    const auto& flight = incoming.drops[0];
    assert(flight.card && flight.card->id == GoblinBarrel.id);
    assert(flight.reveal == 1.25 && flight.landing > flight.reveal + 2.);
    auto rolling = against_swarm[1];
    initiative::meet_drop(rolling, flight);
    assert(rolling.delay >= flight.reveal && rolling.delay + 1.3 >= flight.landing);
    assert(rolling.at.y > flight.center.y);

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

    // A revealed spell only sets a deadline once it can be cycled
    // and paid for. Tower and position are owner-relative in both seats.
    auto race = obs;
    for (auto& t : race.towers)
        if (t.owner == obs.owner && t.tower_kind == "princess_left")
            t.hitpoints = 220;
    Ledger caster;
    caster.seen[Fireball.id] = 1;
    caster.plays = 4;
    assert(finish::opposing_finish(race,caster) == 100.);
    caster.plays = 5;
    const double hit = finish::opposing_finish(race,caster);
    assert(hit > 2. && hit < 4.);
    caster.upper = 1.;
    assert(finish::opposing_finish(race,caster) > hit + 2.5);

    // A draw becomes available after playing the current slot. The
    // hand before the play cannot use a spell in the preview.
    const beam::Reply barrel{&GoblinBarrel, {3.5,6.5}};
    for (auto& player : race.players)
        if (player.owner == obs.owner)
            player.next_card = Log.id;
    const Board after(race);
    assert(!beam::response_to(after,nullptr,barrel,2.));
    assert(!beam::response_to(after,&first,barrel,1.9));
    auto log = beam::response_to(after,&first,barrel,2.);
    assert(log && log->card->id == Log.id && log->point.y < barrel.point.y);

    // An affordable counterpush that can end overtime before our
    // intercept arrives must retain its terminal value.
    auto bare = race;
    bare.entities.clear();
    bare.events.clear();
    bare.placements = {};
    bare.hand_slots = {};
    const Board exposed(bare);
    const auto field = contact::observe(bare, {});
    Ledger runner;
    runner.plays = 5;
    runner.seen[HogRider.id] = 1;
    const std::vector<plans::Option> pass{
        {cr::wait(), nullptr, nullptr, {}, 0., plans::Intent::wait, 0.}
    };
    plans::Search test{exposed, bare, runner, field, pass, plans::Timer::time_point::max(), {}, {}};
    auto idle = test.evaluate(0);
    assert(test.counter(idle) < -1600. && idle.losing_race);

    // The opponent has only one bank. Two individually playable
    // guards may not both arrive before the wave hits.
    Ledger defense_pair;
    defense_pair.seen[Cannon.id] = 1;
    defense_pair.seen[Knight.id] = 2;
    defense_pair.plays = 6;
    plans::Search defense_search{exposed, bare, defense_pair, field, pass,
                                  plans::Timer::time_point::max(), {}, {}};
    const contact::Intercept pull{&Cannon, {7.5, 21.5}, 1.25};
    const contact::Intercept body{&Knight, {7.5, 21.5}, 1.25};
    contact::Result hit_wave;
    hit_wave.end = 9.6;
    hit_wave.loss[0] = 900.;
    hit_wave.first[0] = 5.;
    const auto pair = defense_search.reinforce(pull, body, hit_wave);
    assert(pair && pair->delay == 2.5 && pair->p.gap2(pull.p) >= 2.25);
    assert(!defense_search.reinforce(pull, pull, hit_wave));
    defense_pair.plays = 5;
    assert(!defense_search.reinforce(pull, body, hit_wave));
    defense_pair.plays = 6;
    defense_pair.lower = defense_pair.upper = 3.;
    defense_search.race.clock.elapsed = 60.;
    assert(!defense_search.reinforce(pull, body, hit_wave));
    defense_search.race.clock.elapsed = 239.;
    const auto surge = defense_search.reinforce(pull, body, hit_wave);
    assert(surge && surge->delay == 3.25);
    hit_wave.first[0] = 2.;
    assert(!defense_search.reinforce(pull, body, hit_wave));

    // A breach opens the same half to ordinary troops. A visible
    // approach is required for an additional, uncertain reinforcement.
    auto breached = bare;
    for (auto& tower : breached.towers)
        if (tower.owner == obs.owner && tower.tower_kind == "princess_left")
            tower.active = false;
    const Board breach(breached);
    auto wave = contact::observe(breached, {});
    Ledger flank;
    plans::Search open{breach, breached, flank, wave, pass, plans::Timer::time_point::max(), {}, {}};
    assert(!open.pocket(0).card);
    wave.push_back(contact::Piece{{3.5, 14.5}, 1600., 2200., 3., false, false});
    assert(!open.pocket(1).card && !test.pocket(0).card);
    const auto unknown = open.pocket(0);
    assert(unknown.card && !unknown.known && unknown.point.x == 8.5 && unknown.point.y == 11.5);
    flank.seen[Assassin.id] = 1;
    flank.plays = 5;
    const auto known = open.pocket(0);
    assert(known.card && known.known && known.card->id == Assassin.id);
    flank.lower = flank.upper = 0.;
    assert(!open.pocket(0).card);

    // A cheap multi-body screen drawn after the attack can cover
    // a high-damage melee unit. A second expensive card cannot.
    auto early_game = bare;
    early_game.effective_elixir = 3.;
    early_game.elapsed_ms = 11000;
    for (auto& player : early_game.players)
        if (player.owner == obs.owner) {
            player.hand = {Pekka.id, Assassin.id, Lightning.id, Snowball.id};
            player.next_card = Golem.id;
        }
    const Board first_wave(early_game);
    contact::Field advance;
    contact::Piece heavy{{14.5, 19.5}, 6008., 6008., 7., false, false};
    heavy.damage = 1345.;
    heavy.period = 1.8;
    heavy.speed = .9;
    advance.push_back(heavy);
    plans::Search hold{first_wave, early_game, runner, advance, pass, plans::Timer::time_point::max(), {}, {}};
    const plans::Option commit{cr::play(1, 3, 14), &Assassin, &Assassin.stats,
                               {3.5, 14.5}, 3., plans::Intent::rush, 0.};
    const double stranded = hold.funding(commit);
    hold.race.preview = &SkeletonArmy;
    assert(stranded > 4000. && hold.funding(commit) < stranded);
    hold.race.bank = 9.;
    assert(hold.funding(commit) == 0.);

    // Income is piecewise across both transitions, rounded up to a
    // decision tick. An observed skill may span several observations.
    const plans::Timeline early{119.}, late{239.};
    assert(early.ready(3. / 2.8) == 2.);
    assert(late.ready(5. / 2.8) == 2.);
    assert(early.ready(3.01 / 2.8) == 2.25);
    Ledger account;
    race.tick = 0;
    race.entities.clear();
    race.events.clear();
    cr::Entity turret{};
    turret.name = "MusketeerTurret";
    turret.entity_kind = "building";
    turret.owner = 1 - obs.owner;
    turret.entity_id = 90;
    race.entities = {turret};
    account.update(race);
    account.update(race);
    assert(account.upper == 3. && account.lower == 3.);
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
                           "initiative.hpp", "exchange.hpp", "contact.hpp", "spells.hpp", "profile.hpp",
                           "search.hpp", "plans.hpp", "timeline.hpp", "finish.hpp"):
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
