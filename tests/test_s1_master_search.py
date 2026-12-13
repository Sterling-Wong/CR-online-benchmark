"""Check that a forecast continuation spends and draws only from the public hand."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tests import test_s1_cpp_anchors as anchors

PACKAGE = anchors.ROOT / "bots/master"


EXCHANGE_PROBE = r'''
#include "campaign.hpp"

#include <cassert>

using namespace s1;

void init(int) {}

void check_acquisition(const cr::Observation& obs) {
    // Early hits, exhausted defenders and a small exchange keep their
    // original expectation. A speculative late crown has a bounded upside.
    const auto value = plans::Search::attack_value;
    assert(value(5000., 0., .5, 6., 2.) == 2500.);
    assert(value(5000., 0., .5, 1., 6.) == 2500.);
    assert(value(400., 0., .5, 6., 6.) == 200.);
    assert(value(5000., 0., .5, 6., 6.) == 300.);
    assert(value(200., 500., .5, 6., 6.) == 200.);
    contact::Result cleared, exposed_tower;
    exposed_tower.loss[1] = 500.;
    exposed_tower.survivors[1] = 1.;
    assert(plans::Search::defense_cost(exposed_tower) > plans::Search::defense_cost(cleared));
    cleared.destroyed[1] = 1;
    assert(plans::Search::defense_cost(exposed_tower) < plans::Search::defense_cost(cleared));
    // A building outside the runner's sight must not divert it.
    // At the edge of vision include both bodies' radii.
    for (bool own : {false, true}) {
        const auto p = [own](double y) { return contact::Point{3.5, own ? y : 32. - y}; };
        contact::Field targets;
        auto& tower = targets.emplace_back(contact::Piece{p(25.5), 4858., 4858., 0., !own, true});
        tower.tower = true;
        targets.push_back(contact::body(&Cannon.stats, p(19.5), 1316., 1316., 3., !own, true));
        auto hog = contact::body(&HogRider.stats, p(6.5), 2711., 2711., 4., own, false);
        assert(contact::choose(hog, targets, 0.) == 0);
        hog.p = p(9.5);
        assert(contact::choose(hog, targets, 0.) == 1);
        hog.target = 0;
        hog.p = p(25.5 - hog.reach(targets[0]) - .2);
        targets[1].p = p(25.5 - hog.reach(targets[0]));
        assert(contact::choose(hog, targets, 0.) == 1);
        auto gun = contact::body(&Musketeer.stats, hog.p, 800., 800., 4., own, false);
        gun.target = 0;
        gun.p = p(25.5 - gun.reach(targets[0]) - .2);
        targets[1].p = p(25.5 - gun.reach(targets[0]));
        assert(contact::choose(gun, targets, 0.) == 1);
        gun.in_range = true;
        assert(contact::choose(gun, targets, 0.) == 0);
        targets[0].p = p(26.);
        assert(contact::choose(gun, targets, 0.) == 1);
        gun.next = .25;
        contact::retarget(gun,targets,1);
        assert(gun.in_range && gun.next == .25 && gun.target == 1);
        contact::retarget(gun,targets,0);
        assert(!gun.in_range);
        gun.in_range = gun.reloading = true;
        contact::retarget(gun,targets,1);
        assert(!gun.in_range);
        contact::retarget(gun,targets,-1);
        assert(gun.target == -1);
        targets[0].p = p(23.5);
        targets[1].hp = 173.;
        auto& arrow = targets.emplace_back(contact::Piece{p(14.),1000.,1000.,0.,own,true});
        arrow.tower = true;
        arrow.destination = 1;
        arrow.flight = .2;
        assert(contact::choose(gun,targets,0.) == 0);
        targets[1].shield = 1.;
        assert(contact::choose(gun,targets,0.) == 1);
        targets[1].shield = 0.;
        arrow.flight = .65;
        assert(contact::choose(gun,targets,0.) == 1);
        arrow.flight = .6;
        assert(contact::choose(gun,targets,0.) == 0);
        gun.target = 1;
        gun.in_range = true;
        assert(contact::choose(gun,targets,0.) == 1);
        arrow.in_range = true;
        arrow.target = 1;
        arrow.ready = 0.;
        arrow.next = .8;
        contact::tower_visit(arrow,targets,0.);
        assert(arrow.kept);
        targets[1].hp = 0.;
        contact::tower_visit(arrow,targets,.2);
        assert(arrow.target < 0 && arrow.ready == 0.);
        arrow.target = 1;
        targets[1].hp = 180.;
        contact::tower_visit(arrow,targets,0.);
        assert(!arrow.kept);
        targets[1].hp = 0.;
        contact::tower_visit(arrow,targets,.2);
        assert(arrow.target < 0 && arrow.ready == .4);
    }
    // A new building can pull by geometry, but cannot explain motion
    // that happened before its first appearance.
    auto bridge = [&](bool visible_before, int x, int gap) {
        auto frame = obs;
        frame.entities.clear();
        cr::Entity hog{};
        hog.owner = 1 - obs.owner;
        hog.entity_id = 27;
        hog.entity_kind = "character";
        hog.name = "HogRider";
        hog.hitpoints = hog.max_hitpoints = 2711;
        hog.position = cr::Point{2200, obs.own_y(16162)};
        cr::Entity cannon{};
        cannon.owner = obs.owner;
        cannon.entity_id = 28;
        cannon.entity_kind = "building";
        cannon.name = "Cannon";
        cannon.hitpoints = cannon.max_hitpoints = 1316;
        cannon.position = cr::Point{x, obs.own_y(8500)};
        frame.entities.push_back(hog);
        if (visible_before)
            frame.entities.push_back(cannon);
        contact::History prior;
        prior.update(frame);
        frame.tick += gap;
        hog.position = cr::Point{2610, obs.own_y(15482)};
        frame.entities = {hog, cannon};
        auto f = contact::observe(frame, prior);
        const auto unit = std::ranges::find(f, hog.entity_id, &contact::Piece::entity);
        assert(unit != f.end());
        const int target = contact::choose(*unit, f, 0.);
        assert(target >= 0);
        return std::pair{unit->pursuit >= 0, f[target].entity == cannon.entity_id};
    };
    assert(bridge(false, 8500, 5) == std::make_pair(false, false));
    assert(bridge(false, 7500, 5) == std::make_pair(false, true));
    assert(bridge(true, 8500, 5) == std::make_pair(true, true));
    assert(bridge(true, 8500, 10) == std::make_pair(false, false));

}

void check_exchange(const cr::Observation& obs) {
    std::array<int,6> keys{1,4,3,2,5,6};
    const auto evens = [](int a, int b) { return a%2 < b%2; };
    combat::rank_small(keys.begin(),keys.begin(),evens);
    combat::rank_small(keys.begin(),keys.end(),evens);
    assert((keys == std::array<int,6>{4,2,6,1,3,5}));
    const auto spend = plans::Search::spend;
    assert(spend(3.,8.,2./2.8) == 705.);
    assert(spend(3.,8.,4./2.8) == 352.5);
    assert(spend(3.,4.,6./2.8) == 705.);
    assert(spend(4.,7.,4./2.8)-spend(3.,7.,4./2.8) == 235.);
    assert(spend(1.,10.,6./2.8) == -30.);
    assert(spend(0.,10.,6./2.8) == 0.);
    {
        const auto safe = plans::Search::safer_pair;
        contact::Result solo, pair;
        solo.loss[1] = 1250.;
        pair.loss[1] = 500.;
        assert(safe(solo,pair));
        pair.exposed = 600.;
        assert(!safe(solo,pair));
        pair.exposed = 0.;
        pair.destroyed[1] = 1;
        assert(!safe(solo,pair));
        pair.destroyed[1] = 0;
        pair.won = -1;
        assert(!safe(solo,pair));
    }
    const auto saves = plans::Search::saves_by_waiting;
    contact::Result early_block, late_block;
    early_block.loss[1] = 700.;
    late_block.loss[1] = 260.;
    assert(saves(early_block,late_block));
    late_block.destroyed[1] = 1;
    assert(!saves(early_block,late_block));
    late_block.destroyed[1] = 0;
    late_block.exposed = 450.;
    assert(!saves(early_block,late_block));
    late_block.exposed = 0.;
    late_block.loss[1] = 600.;
    assert(!saves(early_block,late_block));
    for (bool own : {true,false}) {
        contact::Field f;
        const auto* evo = find_stats(ElectroDragon.id,1);
        f.push_back(contact::body(evo,{3.,9.},1000.,1000.,5.,own,false));
        assert(f[0].zap && f[0].chain < 0);
        for (double x : {3.,4.,7.5})
            f.push_back(contact::body(&Knight.stats,{x,12.},1500.,1500.,3.,!own,false));
        std::vector<double> damage(4);
        contact::DragonChain arc{0,1,0.,2.1};
        assert(arc.launch(f,damage) && arc.last == 2);
        assert(arc.launch(f,damage) && arc.last == 3);
        assert(arc.launch(f,damage) && arc.last == 2 && arc.impact > .5);
        f[1].tower = true;
        f[3].tower = true;
        assert(!arc.launch(f,damage));
        f[3].tower = false;
        f[3].p.x = 8.001;
        assert(!arc.launch(f,damage));
        f[3].p.x = 8.;
        assert(arc.launch(f,damage) && arc.last == 3);
        damage[2] = 1500.;
        assert(!arc.launch(f,damage));
        contact::shield(f[2],200.);
        damage[2] = 1700.;
        assert(!arc.launch(f,damage));
    }
    assert(!combat::profile("").stats && combat::profile("unknown").cost == 1.6);
    assert(combat::profile("Knight").cost == Knight.base_cost);
    assert(combat::profile("electro_dragon_ev1").stats == find_stats(ElectroDragon.id,1));
    assert(combat::profile("ElixirGolem2").cost == .8);
    for (bool own : {true,false}) {
        contact::Field f;
        const auto* form = find_stats(Wizard.id,1);
        contact::deploy(f,Wizard,*form,{4.,13.},5.,own,-1.);
        auto& mage = f.front();
        assert(mage.shield == 282. && mage.hp == 1488.);
        mage.ready = 10.;
        auto victim = contact::body(&Knight.stats,{4.,15.},449.,449.,3.,!own,false);
        victim.ready = 10.;
        f.push_back(victim);
        f.blasts.push_back({{4.,13.},.1,281.,!own});
        assert(contact::project(f,obs,2).survivors[!own] > 0.);
        f.blasts.front().damage = 282.;
        assert(contact::project(f,obs,1).survivors[!own] > 0.);
        assert(contact::project(f,obs,2).survivors[!own] == 0.);
        f[1].p.y = 17.;
        assert(contact::project(f,obs,2).survivors[!own] > 0.);
        f[1] = victim;
        f[0].shield = 0.;
        assert(contact::project(f,obs,2).survivors[!own] > 0.);
    }
    for (bool own : {true,false}) {
        contact::Field f;
        const auto* evo = find_stats(GoblinBarrel.id,1);
        contact::deploy(f,GoblinBarrel,*evo,{3.5,own ? 25.5 : 6.5},3.,own,0.);
        assert(f.size() == 6);
        for (int i = 0; i < 3; ++i) {
            assert(f[i].hp == 323. && f[i].damage == 200. && f[i].p.x < 9.);
            assert(f[i+3].hp == 130. && f[i+3].damage == 106. && f[i+3].p.x > 9.);
            assert(f[i+3].own == own && f[i+3].arrival == f[i].arrival);
        }
        f.clear();
        contact::deploy(f,GoblinBarrel,GoblinBarrel.stats,{3.5,25.5},3.,own,0.);
        assert(f.size() == 3);
    }
    {
        using namespace contact;
        Field f;
        const auto* stats = find_stats(MiniPekka.id,2);
        f.push_back(body(stats,{5.,10.},893.,2220.,4.,true,false));
        f.activation = {power("MiniPekkHeroAbility"),0};
        deliver(f,4);
        assert(f[0].ready < 1. && f[0].hp == 893.);
        deliver(f,5);
        assert(f[0].ready == 1.95 && f[0].full == 2220.);
        deliver(f,6);
        assert(f.size() == 1 && f[0].full == 2443. && f[0].hp == 1420.);
        assert(f[0].damage == 1327.);
        deliver(f,7);
        assert(f[0].hp == 1420.);
        const auto upgraded = body(stats,{5.,10.},1400.,2443.,4.,false,false);
        assert(upgraded.damage == f[0].damage);
    }
    const auto extend = plans::Search::extension;
    assert(extend(1200.,1200.) == 0.);
    assert(extend(1200.,600.) == -extend(600.,1200.));
    assert(extend(7000.,0.) == 630. && extend(0.,8000.) == -630.);
    const auto recovered = plans::Search::recovered;
    assert(recovered(2000.,1200.,1250.) == 0.);
    assert(recovered(2000.,1200.,1700.) == 175.);
    assert(recovered(2000.,1200.,9000.) == 325.);
    assert(recovered(1200.,1500.,2000.) == 0.);
    for (bool own : {false,true}) {
        contact::Field huts;
        contact::deploy(huts,GoblinHut,GoblinHut.stats,{9.,12.},4.,own,0.);
        assert(huts[0].birth == 2.);
        contact::produce(huts,huts[0],2.);
        assert(huts.size() == 1);
        huts.push_back(contact::body(&Knight.stats,{1.5,12.},1000.,1000.,3.,!own,false));
        contact::produce(huts,huts[0],2.);
        assert(huts.size() == 2);
        huts[1].p.x += .01;
        contact::produce(huts,huts[0],2.);
        assert(huts.size() == 3 && huts[2].own == own && huts[2].ready == 2.5);
        assert(std::abs(huts[0].birth - 4.2) < 1.e-6);
        contact::Field tomb;
        contact::deploy(tomb,Tombstone,Tombstone.stats,{9.,12.},3.,own,0.);
        assert(tomb[0].birth == 1.75);
        contact::produce(tomb,tomb[0],1.8);
        assert(tomb[0].birth == 2.25);
        contact::produce(tomb,tomb[0],2.4);
        assert(tomb[0].birth == 5.75);
        contact::spawner(tomb[0] = {}, "Tombstone",1.25);
        assert(tomb[0].birth == 3.5);
        contact::release(tomb,tomb[0],1.);
        assert(tomb.size() == 7);
    }
    // No extra discount for spell damage or a payment that cannot
    // arrive until after contact.
    contact::Result vulnerable{};
    vulnerable.loss[0] = 1600.;
    vulnerable.early[0] = 400.;
    vulnerable.first[0] = 5.;
    const auto guard_chance = plans::Search::opening_guard;
    assert(guard_chance(.2, 0., 1.5) == .2);
    assert(guard_chance(.2, 4., 5.) == .2);
    assert(guard_chance(.2, 0., 5.) == .65);
    assert(guard_chance(.5, 1., 4.) > .5 && guard_chance(.5, 1., 4.) < .65);
    const auto risk = plans::Search::open_risk;
    assert(risk(vulnerable,5.,0.) == 120.);
    vulnerable.priority = 1400.;
    assert(risk(vulnerable,5.,0.) == 600.);
    assert(risk(vulnerable,0.,6.) == 0.);
    vulnerable.first[0] = 1.;
    assert(risk(vulnerable,5.,0.) == 120.);
    const contact::Order joiner{2,{3,14},&Knight,&Knight.stats,3.,{3.5,14.5}};
    assert(plans::can_join(joiner,0,5.,2.));
    assert(!plans::can_join(joiner,2,5.,2.));
    assert(!plans::can_join(joiner,0,4.9,2.));
    assert(std::holds_alternative<cr::Wait>(plans::join_push(obs,{},{})));
    {
        contact::History path;
        path.tick = 1900;
        cr::Entity hog{};
        hog.entity_id = 54;
        hog.name = "HogRider";
        hog.owner = obs.owner;
        path.tracks.push_back({hog.owner,hog.entity_id,{4.571,15.571}});
        const auto v = contact::crossing(path,hog,{5.136,16.136},1905);
        assert(v.y > 2.2 && v.x > 2.2 && std::abs(v.gap2({})-10.24) < 1.e-6);
        assert(!contact::water({3.5,15.5}) && !contact::water({14.5,16.5}));
        assert(!contact::crossing(path,hog,{5.136,16.136},1910).y);
        hog.name = "BattleRam";
        assert(!contact::crossing(path,hog,{5.136,16.136},1905).y);
    }
    {
        auto early = obs;
        early.phase = "normal";
        early.remaining_ms = 145000;
        for (auto& side : early.players) side.crowns = 0;
        for (auto& t : early.towers) t.hitpoints = t.max_hitpoints;
        const auto quiet = contact::observe(early,{});
        const auto own = contact::project(quiet,early,20,{&Zap,{9.,3.},0.,false});
        const auto foe = contact::project(quiet,early,20,{&Zap,{9.,29.},0.,true});
        assert(own.woke[1] && own.king_cover > 0. && own.king_cover == -foe.king_cover);
        for (auto& t : early.towers)
            if (t.owner == early.owner && t.tower_kind == "king") t.hitpoints = 7600;
        contact::History trigger;
        trigger.update(early);
        const auto king = [&](int elapsed) {
            early.tick += elapsed;
            const auto current = contact::observe(early,trigger);
            trigger.update(early);
            return *std::ranges::find_if(current,[](const auto& u) { return u.king && u.own; });
        };
        assert(king(0).ready == 3.5);
        for (auto& t : early.towers)
            if (t.owner == early.owner && t.tower_kind == "king") t.hitpoints = 7400;
        assert(king(5).first_release == 3.75);
        for (int i = 0; i < 12; ++i) king(5);
        const auto loaded = king(5);
        assert(loaded.ready == 0. && loaded.first_release == .5);
        assert(king(5).first_release == .25);
        assert(king(5).first_release < 0.);
        const auto awake = contact::observe(early,{});
        assert(!contact::project(awake,early,20,{&Zap,{9.,3.},0.,false}).king_cover);
    }
    contact::Result ending{};
    ending.won = 1;
    ending.end = 9.6;
    const auto win = contact::utility(ending, 4.);
    assert(win > 11000.);
    ending.end = 2.;
    assert(contact::utility(ending, 4.) > win);
    ending.won = -1;
    ending.end = 15.;
    assert(contact::utility(ending, 4.) < -11000.);
    const auto left_cover = plans::Search::cover_cells(0), right_cover = plans::Search::cover_cells(1);
    for (size_t i=0; i<left_cover.size(); ++i) {
        assert(left_cover[i][0] + right_cover[i][0] == cr::columns - 1);
        assert(left_cover[i][1] == right_cover[i][1]);
    }
    plans::Option costly{}, cheap{};
    costly.cost = 4.; cheap.cost = 2.;
    contact::Result kite{}, direct{};
    assert(plans::Search::cheaper_cover(cheap,costly,kite,direct));
    kite.exposed = 100.;
    assert(!plans::Search::cheaper_cover(cheap,costly,kite,direct));
    // Measure a new tower lock from a known idle frame. Missing
    // observations cannot establish where the attack cycle began.
    {
        auto o = obs;
        o.entities.clear();
        std::erase_if(o.towers, [&](const auto& t) { return t.owner != o.owner || t.tower_kind != "princess_left"; });
        assert(o.towers.size() == 1);
        contact::History prev;
        prev.update(o);
        o.tick += 5;
        cr::Entity enemy{};
        enemy.entity_id = 88;
        enemy.entity_kind = "character";
        enemy.name = "Knight";
        enemy.owner = 1 - o.owner;
        enemy.position = cr::Point{3500, o.own_y(14500)};
        enemy.hitpoints = 100;
        enemy.max_hitpoints = 2822;
        o.entities = {enemy};
        auto f = contact::observe(o, prev);
        assert(f.size() == 2);
        f[1].damage = f[1].speed = 0.;
        assert(std::abs(f[0].first_release - .675) < 1e-6);
        assert(contact::project(f, o, 5).survivors[0] > 0.);
        assert(contact::project(f, o, 9).survivors[0] == 0.);

        prev.update(o);
        o.tick += 5;
        f = contact::observe(o, prev);
        assert(std::abs(f[0].first_release - .425) < 1e-6);
        o.tick += 20;
        f = contact::observe(o, prev);
        assert(f[0].first_release < 0.); // A gap reverts to the observation-only estimate.
    }
    {
        contact::Trajectory trace;
        contact::Field line;
        line.push_back(contact::body(&Knight.stats,{4.,21.},1000.,1000.,3.,false,false));
        line.push_back(contact::body(&Knight.stats,{4.,22.},1000.,1000.,3.,true,false));
        trace.record(line,6,1.2);
        line[0].p.y = 20.;
        trace.record(line,7,1.4);
        assert(trace.at(1.25).size() == 1 && trace.at(1.4)[0].p.y == 21.);
        assert(trace.at(1.401)[0].p.y == 20.);
        assert(trace.blocking({4.,20.},1.5));
        assert(!trace.blocking({14.,20.},1.5));
        line[1].hp = 0.;
        trace.record(line,8,1.6);
        assert(!trace.blocking({4.,20.},1.7));
        contact::Trajectory zone;
        for (auto& frame : zone.samples)
            frame.push_back({{4.,25.},3000.,0.,false,true,false,true});
        const auto score = plans::detail::Pool::area_score;
        const contact::Point aim{4.,23.};
        assert(!score(Earthquake,zone,aim,3.));
        zone.samples[contact::Trajectory::frame(2.)].push_back({aim,1600.,3.,false,false,false,true});
        assert(score(Earthquake,zone,aim,3.) == 455. + Earthquake.ranked_crown_damage);
        for (auto& frame : zone.samples)
            frame.push_back({aim,900.,3.,true,false,false});
        assert(score(Earthquake,zone,aim,3.) == 455. + Earthquake.ranked_crown_damage);
        assert(score(Poison,zone,aim,3.) > 440.);
        auto view = obs;
        auto& mask = *view.placements[0];
        mask.visible_card_id = mask.effective_card_id = Fireball.id;
        mask.effective_cost = 4.;
        const s1::Board home(view);
        plans::detail::Pool pool(home);
        std::optional<contact::Trajectory> path{std::in_place};
        for (auto& frame : path->samples)
            frame.push_back({{6.,11.},800.,3.,false,false,false});
        assert(pool.aim(0,{},path) < 0);
        for (auto& frame : path->samples)
            frame.push_back({{7.,12.},450.,2.,false,false,false});
        const int pick = pool.aim(0,{},path);
        assert(pick >= 0 && pool.entries[pick].option.p.gap2({6.5,11.5}) < .01);
        for (auto& frame : path->samples)
            frame.push_back({{6.5,12.},7000.,0.,false,true,true});
        assert(pool.aim(0,{},path) < 0);
    }
    {
        auto view = obs;
        auto& mask = *view.placements[0];
        mask.visible_card_id = mask.effective_card_id = HogRider.id;
        mask.effective_cost = 4.;
        const s1::Board home(view);
        plans::detail::Pool blocked(home);
        assert(blocked.flank(0,0,true) < 0);
        mask.bitmap.fill(0xff);
        plans::detail::Pool pool(home);
        for (int side : {0,1}) {
            const auto edge = pool.flank(0,side,true);
            const auto inner = pool.flank(0,side,false);
            assert(edge >= 0 && inner >= 0 && edge != inner);
            assert(pool.entries[edge].option.p.y == 14.5);
            assert(plans::detail::lane(pool.entries[inner].option.p) == side);
        }
        view.effective_elixir = 3.;
        plans::detail::Pool poor(home);
        assert(poor.flank(0,0,true) < 0);
        view.effective_elixir = 6.;
        mask.visible_card_id = mask.effective_card_id = Xbow.id;
        mask.effective_cost = 6.;
        plans::detail::Pool siege(home);
        siege.complete(0);
        for (double x : {2.5,15.5})
            assert(std::ranges::any_of(siege.entries,[&](const auto& e) {
                return e.option.intent == plans::Intent::siege &&
                       e.option.p.x == x && e.option.p.y == 12.5;
            }));
        mask.bitmap.fill(0);
        plans::detail::Pool closed(home);
        closed.complete(0);
        assert(closed.entries.empty());
    }
    {
        auto view = obs;
        view.entities.clear();
        contact::History memory;
        memory.update(view);
        view.tick += 5;
        cr::Entity zone{};
        zone.owner = 1 - obs.owner;
        zone.entity_kind = "area";
        zone.entity_id = 2131;
        zone.name = "BarbarianRage";
        zone.position = cr::Point{3500,obs.own_y(6500)};
        view.entities.push_back(zone);
        const auto fresh = contact::observe(view,memory);
        assert(fresh.committed.size() == 1 && fresh.committed[0].rage_duration == 5.5);
        assert(contact::project(fresh,view,4).loss[1] == Rage.ranked_crown_damage);
        memory.update(view);
        view.tick += 5;
        assert(contact::project(contact::observe(view,memory),view,4).loss[1] == 0.);
        auto axe = contact::body(&RageBarbarian.stats,{3.5,6.5},1.,2049.,4.,false,false);
        assert(axe.drops_rage && axe.spawn == contact::Spawn::none);
        const auto* evolved = find_stats(RageBarbarian.id,1);
        assert(evolved && evolved->unit == "RageBarbarian_EV1");
        auto jack = contact::body(evolved,{3.5,6.5},1.,2049.,4.,false,false);
        assert(jack.drops_rage && jack.spawn == contact::Spawn::lumberjack);
        contact::Field echoes;
        contact::release(echoes,jack,0.);
        assert(echoes.size()==1 && !echoes[0].drops_rage && !echoes[0].bridges_only());
        const auto ghost = echoes[0];
        assert(ghost.ready == 1.55 && ghost.ghost_invisible && ghost.damage == 409.);
        auto plain = contact::observe(view,{});
        plain.committed.clear();
        plain.push_back(ghost);
        assert(contact::project(plain,view,24).loss[1] == 0.);
        plain.committed.push_back({&Rage,jack.p,.55-1.5,false,5.5});
        const auto landed = contact::project(plain,view,20).loss[1] - Rage.ranked_crown_damage;
        assert(landed > 0. && std::fmod(landed,205.) == 0.);
        assert(contact::project(plain,view,50).loss[1] == contact::project(plain,view,34).loss[1]);
        view.entities.clear();
        const auto towers = contact::observe(view,{});
        const contact::Cast cast{&Rage,{3.5,6.5},0.,false};
        assert(contact::project(towers,view,7,cast).loss[1] == 0.);
        assert(contact::project(towers,view,8,cast).loss[1] == Rage.ranked_crown_damage);
    }
    {
        auto lone = contact::body(&Knight.stats,{3.5,4.5},1600.,1600.,3.,true,false);
        contact::Field position;
        position.push_back(lone);
        const auto early = contact::project(position,obs,20);
        assert(early.early_material == 3.);
        auto hand = obs;
        for (auto& player : hand.players)
            player.hand = {Knight.id};
        assert(!plans::Search::long_setup(hand,position));
        for (auto& player : hand.players)
            if (player.owner == hand.owner) player.hand.push_back(Golem.id);
        assert(plans::Search::long_setup(hand,position));
        auto march = position;
        march[0].spawn = contact::Spawn::halves;
        assert(plans::Search::long_setup(obs,march));
        march[0].own = false;
        for (auto& player : hand.players) player.hand = {Knight.id};
        assert(!plans::Search::long_setup(hand,march));
        for (auto& player : hand.players)
            if (player.owner == hand.owner) player.hand = {Xbow.id};
        assert(plans::Search::long_setup(hand,march));
        position[0].own = false;
        assert(contact::project(position,obs,20).early_material == -3.);
        contact::Result result;
        result.end = 9.6;
        result.loss[0] = 1200.;
        result.early_material = 3.;
        const auto score = [&](const contact::Result& r, double rate) { return plans::Search::exchange_timing(r,rate,3.,3.); };
        const auto funded = plans::Search::next_defense;
        assert(funded(result,0,3.) == 0.);
        assert(funded(result,0,1.) > funded(result,0,2.));
        assert(funded(result,1,1.) == 0.);
        result.loss[1] = 1200.;
        assert(funded(result,1,1.) == funded(result,0,1.));
        result.loss[1] = 0.;
        result.early[0] = 1200.;
        assert(funded(result,0,0.) == 0.);
        result.early[0] = 0.;
        assert(score(result,3.) < score(result,1.5) && score(result,1.5) < 0.);
        result.early[0] = result.loss[0];
        assert(score(result,3.) > 0.);
        result.survivors[1] = 3.;
        assert(score(result,3.) == 0.);
        result.loss[1] = 1500.;
        result.destroyed[1] = 1;
        assert(score(result,3.) == 0.);
    }
    const auto lead_value = plans::Search::lead_value;
    assert(lead_value(0,3000.,3000.) == 0.);
    assert(lead_value(1,2000.,4000.) == -lead_value(-1,4000.,2000.));
    assert(lead_value(1,2000.,4000.) > lead_value(1,200.,4000.));
    assert(lead_value(0,3800.,200.) < lead_value(1,200.,3000.));
}

void check_responses(const cr::Observation& obs) {
    auto bare = obs;
    bare.entities.clear();
    bare.events.clear();
    bare.placements = {};
    bare.hand_slots = {};
    Ledger runner;
    runner.plays = 5;
    runner.seen[HogRider.id] = 1;
    const std::vector<plans::Option> pass{
        {cr::wait(),nullptr,nullptr,{},0.,plans::Intent::wait,0.}
    };
    {
        auto view = bare;
        view.phase = "normal";
        view.remaining_ms = 100000;
        view.elapsed_ms = 80000;
        view.tick = 1600;
        for (auto& player : view.players)
            if (player.owner == obs.owner) player.next_card = HogRider.id;
        for (auto& tower : view.towers)
            tower.hitpoints = tower.max_hitpoints;
        const Board lane(view);
        const auto board = contact::observe(view,{});
        Ledger guard;
        guard.lower = guard.upper = 2.;
        guard.plays = guard.seen[Cannon.id] = 1;
        guard.defenses.remember(HogRider.id,{Cannon.id,{7.5,21.5},25});
        const std::vector<plans::Option> roots{pass[0],{
            cr::play(0,3,obs.own_row(4)),&Skeletons,&Skeletons.stats,
            {3.5,4.5},1.,plans::Intent::cycle,0.}};
        plans::Search draw{lane,view,guard,board,roots,plans::Timer::time_point::max(),{},{}};
        draw.race.bank = 8.5;
        draw.reserve = 3.;
        plans::Evaluation root;
        root.index = 1;
        root.exchange = -200.;
        assert(draw.preview_pressure(root) > 0.);
        draw.race.bank = 7.;
        assert(draw.preview_pressure(root) == 0.);
        draw.race.bank = 8.5;
        root.open.loss[1] = 100.;
        assert(draw.preview_pressure(root) == 0.);
        root.open.loss[1] = 0.;
        guard.plays += 4;
        assert(draw.preview_pressure(root) == 0.);
    }
    {
        auto view = bare;
        view.entities.clear();
        cr::Entity giant{};
        giant.owner = 1 - obs.owner;
        giant.entity_id = 909;
        giant.entity_kind = "character";
        giant.name = "Giant";
        giant.hitpoints = giant.max_hitpoints = 5500;
        giant.position = cr::Point{3500,obs.own_y(14900)};
        view.entities.push_back(giant);
        for (auto& tower : view.towers) tower.hitpoints = tower.max_hitpoints;
        const Board lane(view);
        const auto board = contact::observe(view,{});
        const std::vector<plans::Option> roots{pass[0],{
            cr::play(0,14,obs.own_row(4)),&Skeletons,&Skeletons.stats,
            {14.5,4.5},1.,plans::Intent::cycle,0.}};
        plans::Search draw{lane,view,runner,board,roots,plans::Timer::time_point::max(),{},{}};
        draw.race.bank = 5.;
        draw.race.preview = &Cannon;
        draw.evaluate(0);
        const auto cycle = draw.evaluate(1);
        assert(draw.draw_cover(cycle) > 0.);
        draw.race.bank = 1.;
        assert(draw.draw_cover(cycle) == 0.);
        draw.race.bank = 5.;
        draw.race.preview = nullptr;
        assert(draw.draw_cover(cycle) == 0.);
    }
    {
        auto view = bare;
        view.phase = "normal";
        view.remaining_ms = 17500;
        for (auto& player : view.players)
            player.crowns = player.owner == obs.owner ? 0 : 1;
        for (auto& tower : view.towers) {
            tower.hitpoints = tower.max_hitpoints;
            if (tower.owner != obs.owner && tower.tower_kind == "princess_left") tower.hitpoints = 450;
        }
        const Board lane(view);
        const auto board = contact::observe(view,{});
        const std::vector<plans::Option> roots{pass[0],{
            cr::play(0,3,obs.own_row(14)),&HogRider,&HogRider.stats,
            {3.5,14.5},4.,plans::Intent::rush,0.}};
        Ledger low;
        low.lower = low.upper = 0.;
        plans::Search drive{lane,view,low,board,roots,plans::Timer::time_point::max(),{},{}};
        drive.race.bank = 5.;
        const std::vector<plans::Evaluation> bids{drive.evaluate(0),drive.evaluate(1)};
        plans::Mission plan;
        plans::Campaign chase(drive,plan);
        assert(chase.chase(bids,0) == 1);
        auto team = roots;
        team.push_back({cr::play(1,14,obs.own_row(25)),&Miner,&Miner.stats,
                        {14.5,25.5},3.,plans::Intent::remote,0.});
        team.push_back(team[1]);
        team[3].action = cr::play(0,14,obs.own_row(14));
        team[3].p.x = 14.5;
        plans::Search joined{lane,view,low,board,team,plans::Timer::time_point::max(),{},{}};
        std::vector<plans::Evaluation> pairs(3);
        pairs[0].index = 2;
        pairs[1].index = 1;
        pairs[2].index = 3;
        joined.race.bank = 7.;
        assert(joined.escort(pairs[0],pairs,2) < 0);
        pairs[0].open.loss[0] = 100.;
        assert(joined.escort(pairs[0],pairs,2) == 2);
        joined.race.bank = 3.;
        assert(joined.escort(pairs[0],pairs,2) < 0);
        joined.race.bank = 7.;
        pairs[2].losing_race = true;
        assert(joined.escort(pairs[0],pairs,2) < 0);
        chase.lead = 0;
        assert(chase.chase(bids,0) == 0);
        chase.lead = -1;
        drive.waiting.destroyed[1] = 1;
        assert(chase.chase(bids,0) == 0);
    }
    {
        auto view = bare;
        for (auto& player : view.players)
            if (player.owner == obs.owner) player.next_card.reset();
        view.effective_elixir = 6.;
        cr::Placement defense{};
        defense.effective_cost = 3.;
        defense.visible_card_id = defense.effective_card_id = Cannon.id;
        view.placements[0] = defense;
        view.hand_slots[0] = true;
        const Board lane(view);
        const auto board = contact::observe(view,{});
        plans::Search fork{lane,view,runner,board,pass,plans::Timer::time_point::max(),{},{}};
        plans::Option keep{cr::play(1,3,obs.own_row(11)),&Knight,&Knight.stats,{3.5,11.5},3.,plans::Intent::guard,0.};
        plans::Option spent{cr::play(0,3,obs.own_row(11)),&Cannon,&Cannon.stats,{3.5,11.5},3.,plans::Intent::guard,0.};
        assert(fork.flank_loss(keep,1)+350. < fork.flank_loss(spent,1));
        fork.race.bank = 3.;
        assert(fork.flank_loss(keep,1) >= 350.);
    }
}

cr::Action decide(const cr::Observation& obs) {
    check_acquisition(obs);
    check_exchange(obs);
    check_responses(obs);
    return cr::wait();
}
'''


PROBE = r'''
#include "campaign.hpp"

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
    {
        Ledger seen;
        seen.defenses.observe(obs,run);
        auto escort = run;
        escort.tick += 10;
        escort.card_id = Skeletons.id;
        seen.defenses.observe(obs,escort);
        seen.defenses.observe(obs,stop);
        assert(!seen.defenses.response(Skeletons.id));
        Defenses separate;
        separate.observe(obs,run);
        escort.tick = run.tick+30;
        separate.observe(obs,escort);
        auto delayed = stop;
        delayed.tick = escort.tick+25;
        separate.observe(obs,delayed);
        assert(separate.response(Skeletons.id)->lag == 25);
        separate.observe(obs,run);
        separate.observe(obs,stop);
        auto retry = stop;
        retry.tick += 5;
        retry.card_id = Knight.id;
        separate.observe(obs,run);
        separate.observe(obs,retry);
        assert(separate.response(HogRider.id)->card == Knight.id);
        assert(separate.response(HogRider.id)->lag == 30);
        assert(separate.response(Skeletons.id)->lag == 25);
        assert(seen.defenses.response(HogRider.id)->lag == 25);
        seen.plays = 4;
        seen.seen[Cannon.id] = 1;
        const Board state(obs);
        const contact::Field f{};
        const std::vector<plans::Option> empty;
        plans::Search search{state,obs,seen,f,empty,plans::Timer::now(),{},{}};
        plans::Option try_right{cr::wait(),&HogRider,&HogRider.stats,{14.5,14.5},4.,plans::Intent::rush,0.};
        assert(!search.recall(try_right));
        ++seen.plays;
        const auto mirror = search.recall(try_right);
        assert(mirror && mirror->at.x == 10.5 && mirror->delay == 1.25);
        seen.lower = seen.upper = 0.;
        assert(!search.recall(try_right));
    }
    {
        auto view = obs;
        view.tick = 75;
        auto attack = run, cast = stop;
        attack.seq = 1;
        attack.card_id = GoblinBarrel.id;
        attack.position = cr::Point{3500,obs.own_y(25500)};
        attack.event_type = cast.event_type = "action_executed";
        cast.seq = 2;
        cast.card_id = Arrows.id;
        cast.data = cr::Json::parse(R"({"native_event_id":"group.1"})");
        cast.position.reset();
        auto reveal = cast;
        reveal.seq = 3;
        reveal.tick = 75;
        reveal.event_type = "action_position_revealed";
        reveal.position = cr::Point{3500,obs.own_y(25500)};
        view.events = {attack,cast,reveal};
        Ledger recent;
        recent.update(view);
        recent.update(view);
        assert(recent.plays == 1 && recent.paid_events.back().pending_tick < 0);
        cast.seq = 4;
        view.events = {cast};
        recent.update(view);
        assert(recent.plays == 1);
        cast.seq = 2;
        assert(recent.defenses.response(GoblinBarrel.id)->lag == 25);
        assert(recent.reactions.quick() > .5 && recent.assault.answer == Arrows.id);
        Ledger deferred;
        view.events = {attack,cast};
        deferred.update(view);
        const double paid = deferred.estimate();
        assert(deferred.reactions.quick() < .5 && !deferred.assault.answer);
        view.events = {reveal};
        deferred.update(view);
        deferred.update(view);
        assert(deferred.reactions.size == 1 && deferred.reactions.quick() > .5);
        assert(deferred.assault.answer == Arrows.id && deferred.estimate() == paid);
        Ledger late;
        view.events = {attack,cast};
        late.update(view);
        auto newer = stop;
        newer.seq = 3;
        newer.tick = 65;
        newer.event_type = "action_executed";
        newer.position = cr::Point{3500,obs.own_y(20500)};
        reveal.seq = 4;
        view.events = {newer,reveal};
        late.update(view);
        assert(late.assault.answer == Cannon.id);
        const Board lane(view);
        const contact::Field empty;
        const std::vector<plans::Option> none;
        plans::Search check{lane,view,recent,empty,none,plans::Timer::now(),{},{}};
        const plans::Option barrel{cr::wait(),&GoblinBarrel,&GoblinBarrel.stats,{3.5,25.5},3.,plans::Intent::remote,0.};
        contact::Result hit;
        hit.loss[0] = 1000.;
        hit.first[0] = 5.;
        check.race.bank = 7.;
        assert(check.rotation_window(barrel,hit) == 400.);
        recent.plays += 4;
        assert(check.rotation_window(barrel,hit) == 0.);
    }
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

    // The three children can take damage during their deployment.
    // On a tower the settled positions differ from the initial triangle.
    for (bool own : {false, true}) {
        for (double x : {3.5, 14.5}) {
            const contact::Point center{x, own ? 25.5 : 6.5};
            auto field = contact::observe(obs, {});
            const auto count = field.size();
            contact::barrel(field, center, own, 3.);
            assert(field.size() == count + 3);
            for (auto i = count; i < field.size(); ++i) {
                const auto& child = field[i];
                assert(child.own == own && child.arrival == 3.);
                assert(std::abs(child.ready - 4.1) < 1e-6 && child.windup == .3);
                const double distance = std::sqrt(child.p.gap2(center));
                assert(distance >= 1.5 && distance <= 1.7);
            }
            contact::Field open;
            contact::barrel(open, center, own, 3.);
            assert(std::abs(open.front().p.y - center.y - (own ? .577 : -.577)) < 1e-6);
            assert(std::abs(open[1].p.x - x - (x < 9. ? -.499 : .499)) < 1e-6);

            contact::Field wave;
            contact::grave(wave, center, own, 0.);
            assert(wave.size() == 12 && wave[0].arrival == 2.2);
            assert(std::abs(wave.back().arrival - 8.2) < 1e-6);
            assert(wave[0].p.x == (x < 9. ? .25 : 17.75));
            assert(wave[1].p.y == center.y + (own ? 2.5 : -2.5));
            for (const auto& child : wave)
                assert(std::abs(child.ready - child.arrival - .5) < 1e-6);
        }
    }
    // A skeleton already present at the first sampled spawn must not
    // also be scheduled by the active area.
    auto observed = obs;
    cr::Entity zone{};
    zone.owner = 1 - obs.owner;
    zone.entity_kind = "area";
    zone.name = "Graveyard_rework";
    zone.position = cr::Point{3500, obs.own_y(6500)};
    zone.entity_id = 801;
    observed.entities = {zone};
    contact::History prior;
    for (int k = 0; k < 8; ++k) {
        prior.update(observed);
        observed.tick += 5;
    }
    auto skeleton = zone;
    skeleton.entity_kind = "character";
    skeleton.entity_id = 802;
    skeleton.name = "Graveyard_rework_Skeleton";
    skeleton.hitpoints = skeleton.max_hitpoints = 130;
    observed.entities.push_back(skeleton);
    const auto live = contact::observe(observed, prior);
    assert(live.size() == obs.towers.size() + 12);
    assert(std::abs(live[obs.towers.size() + 1].arrival - .45) < 1e-6);

    contact::Field incoming;
    contact::deploy(incoming, GoblinBarrel, GoblinBarrel.stats, {3.5, 25.5}, 3., true, 0.);
    const auto& flight = incoming.drops[0];
    assert(flight.card && flight.card->id == GoblinBarrel.id);
    assert(flight.reveal == 1.25 && flight.landing > flight.reveal + 2.);
    auto rolling = against_swarm[1];
    initiative::meet_drop(rolling, flight);
    assert(rolling.delay >= flight.reveal && rolling.delay + 1.3 >= flight.landing);
    assert(rolling.at.y > flight.center.y);
    for (double x : {1.5,16.5}) {
        auto offset = flight;
        offset.center = {x,27.5};
        initiative::Reply early{&Arrows};
        initiative::meet_drop(early,offset);
        assert(early.delay < offset.landing && early.at.x == lane_x(x >= 9.) && early.at.y == 25.5);
        initiative::Reply late{&Arrows};
        late.delay = offset.landing + .25;
        initiative::meet_drop(late,offset);
        assert(late.at.gap2(offset.center) == 0.);
    }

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
    // A long-range attacker can threaten from the river despite
    // its high price. Neither an uncycled card nor a slow tank can.
    Ledger heavy;
    heavy.plays = 5;
    heavy.seen[RoyalGiant.id] = 2;
    assert(!plans::Race(bare,heavy).threat);
    heavy.plays = 6;
    assert(plans::Race(bare,heavy).threat == find(RoyalGiant.id));
    heavy.lower = heavy.upper = 0.;
    assert(!plans::Race(bare,heavy).threat);
    assert(!plans::Race::can_reach(Golem,0.));
    assert(plans::Race::can_reach(GoblinGiant,0.));
    Ledger dash;
    dash.seen[RageBarbarian.id] = 1;
    dash.seen[HogRider.id] = 2;
    dash.plays = 4;
    assert(!plans::Race(bare,dash).threat);
    dash.plays = 5;
    assert(plans::Race(bare,dash).threat == find(RageBarbarian.id));
    dash.plays = 6;
    assert(plans::Race(bare,dash).threat == find(HogRider.id));
    dash.lower = dash.upper = 0.;
    assert(plans::Race(bare,dash).their_order > 2.5);
    Ledger runner;
    runner.plays = 5;
    runner.seen[HogRider.id] = 1;
    const std::vector<plans::Option> pass{
        {cr::wait(), nullptr, nullptr, {}, 0., plans::Intent::wait, 0.}
    };
    plans::Search test{exposed, bare, runner, field, pass, plans::Timer::time_point::max(), {}, {}};
    {
        auto duel = bare;
        duel.phase = "overtime";
        duel.remaining_ms = 55000;
        const Board board(duel);
        Ledger enemy;
        enemy.seen[Fireball.id] = 1;
        enemy.plays = 4;
        plans::Search guard{board,duel,enemy,field,pass,plans::Timer::now(),{},{}};
        assert(guard.planning_time() == 55.);
        duel.phase = "normal";
        duel.remaining_ms = 5000;
        const int previous = guard.crown_lead;
        guard.crown_lead = 0;
        assert(guard.planning_time() == 125.);
        for (const int lead : {-1,1}) {
            guard.crown_lead = lead;
            assert(guard.planning_time() == 5.);
        }
        guard.crown_lead = previous;
        duel.phase = "overtime";
        duel.remaining_ms = 55000;
        contact::Result leak;
        leak.low[1] = Fireball.ranked_crown_damage + 350.;
        leak.nearest[1] = Fireball.ranked_crown_damage;
        leak.end = 6.;
        assert(guard.exposed_finish(leak) == 0.);
        ++enemy.plays;
        assert(guard.exposed_finish(leak) > 0.);
        ++leak.nearest[1];
        assert(guard.exposed_finish(leak) == 0.);
        --leak.nearest[1];
        duel.remaining_ms = 7000;
        assert(guard.exposed_finish(leak) == 0.);
    }
    auto capacity = test;
    assert(capacity.refine_until() == plans::Timer::time_point::max());
    const auto started = plans::Timer::now();
    capacity.stop = started + plans::Search::search_time(17);
    assert(capacity.refine_until()-started == std::chrono::milliseconds(38));
    capacity.stop = started + plans::Search::search_time(18);
    assert(capacity.refine_until()-started == std::chrono::milliseconds(14));
    capacity.stop = plans::Timer::time_point::max();
    capacity.work = 104;
    assert(!capacity.expired());
    capacity.work = plans::Search::max_work;
    assert(capacity.expired());
    capacity.work = 0;
    capacity.stop = plans::Timer::now();
    assert(capacity.expired());
    auto idle = test.evaluate(0);
    assert(test.counter(idle) < -1600. && idle.losing_race);

    // At equal strength a second speculative expense must still leave
    // the means to defend. Tower danger and a depleted opponent release it.
    const std::vector<plans::Option> attack_now{
        {cr::play(0, 3, 14), &Knight, &Knight.stats, {3.5,14.5}, 3., plans::Intent::support, 0.}
    };
    plans::Search tempo{exposed, bare, runner, field, attack_now, plans::Timer::time_point::max(), {}, {}};
    plans::Mission rest;
    plans::Campaign rebuild(tempo,rest);
    plans::Evaluation spend;
    spend.index = 0;
    tempo.race.bank = 4.;
    assert(rebuild.rebuild(spend));
    tempo.race.bank = 6.;
    assert(rebuild.invite(spend));
    tempo.race.bank = 9.8;
    assert(!rebuild.invite(spend));
    tempo.race.bank = 4.;
    tempo.waiting.loss[1] = 500.;
    assert(!rebuild.rebuild(spend));
    tempo.waiting.loss[1] = 0.;
    runner.lower = runner.upper = 1.;
    assert(!rebuild.rebuild(spend));
    runner.lower = runner.upper = 6.;

    // A cycled troop threatens the inner seam only after a princess
    // falls. Both the payment and the observation clock must permit it.
    auto breached = bare;
    auto invasion = [&](bool open, int plays, double elixir) {
        for (auto& tower : breached.towers) {
            if (tower.owner != obs.owner)
                continue;
            if (tower.tower_kind == "princess_left") {
                tower.active = !open;
                tower.hitpoints = open ? 0 : 4858;
            } else if (tower.tower_kind == "king")
                tower.hitpoints = 200;
        }
        const Board home(breached);
        const auto empty = contact::observe(breached,{});
        Ledger pressure;
        pressure.seen[Pekka.id] = 1;
        pressure.plays = plays;
        pressure.upper = pressure.lower = elixir;
        plans::Search scan{home, breached, pressure, empty, pass, plans::Timer::time_point::max(), {}, {}};
        scan.evaluate(0);
        plans::Mission plan;
        return plans::Campaign(scan,plan).danger();
    };
    assert(!invasion(false,5,8.).card);
    assert(!invasion(true,4,8.).card);
    assert(!invasion(true,5,0.).card);
    const auto breach = invasion(true,5,8.);
    assert(breach.card == find(Pekka.id) && breach.p.x < 9. && breach.p.y == 11.5);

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
    plans::Campaign::Estimate defended;
    defended.floor_damage = defended.open.loss[0] = 2200.;
    defended.no_reply = defended.contested = 1200.;
    defended.challenge(hit_wave,450.);
    assert(defended.floor_damage == 900. && defended.contested == 450.);
    auto second = hit_wave;
    second.loss[1] = 400.;
    second.exposed = 150.;
    second.loss[0] = 300.;
    defended.challenge(second,600.);
    assert(defended.loss == 550. && defended.floor_damage == 300.);
    assert(defended.contested == 450. && defended.no_reply == 1200.);
    // Buying a rush consumes elixir before the central pull.
    const contact::Intercept rush{&HogRider,{14.5,17.5},.25};
    defense_pair.seen[HogRider.id] = 1;
    defense_pair.lower = defense_pair.upper = 8.;
    const auto split = defense_search.reinforce(rush,pull,hit_wave);
    assert(split && split->delay == 1.5 && split->p.x == pull.p.x);
    defense_pair.lower = defense_pair.upper = 4.;
    defense_search.race.clock.elapsed = 60.;
    assert(!defense_search.reinforce(rush,pull,hit_wave));
    defense_pair.lower = defense_pair.upper = 6.;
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

    // After playing the pull, its return depends on the actual
    // cost of the four fillers and the current income phase.
    using plans::Rotation;
    auto slot = [](const Card& c) { return Rotation::entry(find(c.id)); };
    Rotation hand{{slot(Cannon), slot(Knight), slot(Skeletons), slot(Fireball)},
                  {slot(Archer), slot(Musketeer), slot(Valkyrie), slot(HogRider)},
                  6., {60.}};
    const auto* pull_card = find(Cannon.id);
    const auto* backup = find(Knight.id);
    assert(hand.ready(pull_card) == 0.);
    auto paid = hand;
    paid.play(0);
    assert(!paid.contains(pull_card) && paid.contains(find(Archer.id)));
    assert(paid.ready(pull_card) > 20. && hand.ready(pull_card) == 0.);
    auto endgame = hand;
    endgame.clock.elapsed = 239.;
    endgame.play(0);
    assert(endgame.ready(pull_card) < paid.ready(pull_card));
    auto loaded = hand;
    loaded.wait_until(20.);
    assert(loaded.bank == 10. && loaded.now == 20. && loaded.ready(pull_card) == 20.);
    loaded.play(0);
    assert(loaded.bank < 8. && loaded.now == 21.25);
    // The next draw is visible. Never name an unknown card.
    Ledger history;
    history.seen[Knight.id] = 1;
    history.seen[Cannon.id] = 2;
    history.plays = 5;
    {
        auto next = obs;
        for (auto& player : next.players) {
            player.next_card = GoblinBarrel.id;
            cr::Evolution evo{};
            evo.card_id = GoblinBarrel.id;
            evo.ready = player.owner != next.owner;
            player.evolutions = {evo};
        }
        const auto* plain = find_stats(GoblinBarrel.id,0);
        const auto* evolved = find_stats(GoblinBarrel.id,1);
        assert(evolved && plain && evolved != plain);
        assert(plans::Race(next,history).preview_stats() == plain);
        for (auto& player : next.players)
            if (player.owner == next.owner) player.evolutions[0].ready = true;
        assert(plans::Race(next,history).preview_stats() == evolved);
        for (auto& player : next.players) player.next_card.reset();
        assert(!plans::Race(next,history).preview_stats());
    }
    const plans::Race start{obs, history};
    const auto known = Rotation::theirs(start);
    assert(known.contains(backup) && !known.contains(pull_card));
    assert(known.ready(pull_card) >= 1.25 && known.ready(find(Archer.id)) == 100.);
    history.plays = 6;
    assert(Rotation::theirs(start).contains(pull_card));

    // A visible escort must survive to the rendezvous. Check expiry,
    // a different crown race, a lost draw and an unfunded follow-up.
    auto planned = obs;
    auto& mask = *planned.placements[0];
    mask.visible_card_id = mask.effective_card_id = HogRider.id;
    mask.effective_cost = 4.;
    for (auto& p : planned.players)
        if (p.owner == planned.owner) {
            p.hand = {HogRider.id, Cannon.id, Knight.id, Skeletons.id};
            p.deck = {HogRider.id, Cannon.id, Knight.id, Skeletons.id,
                      Musketeer.id, Log.id, IceSpirits.id, Fireball.id};
        }
    cr::Entity escort{};
    escort.entity_kind = "character";
    escort.owner = obs.owner;
    escort.entity_id = 41;
    escort.name = "Knight";
    escort.position = cr::Point{3500, obs.own_y(14500)};
    escort.hitpoints = 1700;
    planned.entities.push_back(escort);
    for (auto& tower : planned.towers)
        if (tower.owner != obs.owner && tower.tower_kind == "princess_left")
            tower.hitpoints = 2700;
    const Board current(planned);
    Ledger bank;
    const std::vector<plans::Option> bids{
        pass.front(), {cr::play(0, 3, 14), &HogRider, &HogRider.stats, {3.5, 14.5},
                       4., plans::Intent::rush, 1.}
    };
    bank.lower = bank.upper = 0.;
    const auto live_field = contact::observe(planned, {});
    plans::Search probe{current, planned, bank, live_field, bids, plans::Timer::time_point::max(), {}, {}};
    plans::Mission mission{plans::Phase::escort, HogRider.id, Knight.id, 0,
                           obs.tick + 5, obs.tick + 25, 0, 4.};
    assert(mission.live(obs.tick, 0) && !mission.live(obs.tick + 26, 0) && !mission.live(obs.tick, 1));
    plans::Campaign campaign(probe, mission);
    std::vector<plans::Evaluation> roots(2);
    roots[0].index = 0;
    roots[1].index = 1;
    assert(campaign.carry(roots) == 0);
    planned.tick += 5;
    // Once due, a legal, tactically preferred follow-up can execute.
    assert(campaign.carry({roots[1], roots[0]}) == 1);
    assert(campaign.carry(roots) == 1);
    assert(campaign.carry({roots[0]}) < 0);
    mission.anchor = Giant.id;
    assert(campaign.carry(roots) < 0);
    mission.anchor = Knight.id;
    mission.card = Fireball.id;
    assert(campaign.carry(roots) < 0);
    mission.card = HogRider.id;
    mission.reserve = 10.;
    probe.race.bank = 4.;
    assert(campaign.carry(roots) < 0);
    mission.phase = plans::Phase::save;
    mission.reserve = 4.;
    mission.due = planned.tick + 5;
    assert(campaign.carry(roots) == 0);
    planned.tick += 5;
    assert(campaign.carry(roots) < 0);
    probe.waiting.first[1] = 2.75;
    assert(campaign.choose(roots) == 0 && mission.phase == plans::Phase::free);

    // Start only when both orders fit the exchange. An upcoming card
    // can join the formation, but it cannot be the opening play.
    using Held = plans::Campaign::CardInHand;
    Held giant{&Giant, &Giant.stats, 5., 1};
    Held yard{&Graveyard, &Graveyard.stats, 5., -1};
    probe.race.clock.elapsed = 60.;
    probe.race.bank = 6.;
    assert(!campaign.compose(giant, yard, 0));
    probe.race.bank = 8.;
    auto save = campaign.compose(giant, yard, 0);
    assert(save && save->first.time > 0. && save->second.time <= save->latest);
    assert(probe.race.bank + probe.race.clock.earn(save->second.time) >= 10.);
    probe.race.bank = 10.;
    auto launch = campaign.compose(giant, yard, 0);
    assert(launch && !launch->first.time && launch->kind == plans::Phase::exploit);
    {
        plans::Option threat{cr::wait(),&GoblinBarrel,&GoblinBarrel.stats,
                             {2.5,25.5},3.,plans::Intent::remote,0.};
        auto loaded = probe;
        loaded.waiting = {};
        contact::Result gain;
        gain.loss[0] = 1200.;
        gain.first[0] = 5.;
        assert(loaded.force_response(threat,gain) > 0.);
        loaded.waiting.loss[0] = 1100.;
        assert(!loaded.force_response(threat,gain));
        loaded.waiting = {};
        loaded.race.bank = 8.;
        assert(!loaded.force_response(threat,gain));
        loaded.race.bank = 10.;
        gain.loss[1] = 100.;
        assert(!loaded.force_response(threat,gain));
        const plans::Option chip{cr::wait(),&Earthquake,&Earthquake.stats,
            {3.5,25.5},3.,plans::Intent::spell,0.};
        gain.loss[1] = 0.;
        gain.loss[0] = Earthquake.ranked_crown_damage;
        loaded.waiting.nearest[0] = gain.nearest[0] = 3200.;
        gain.first[0] = 3.;
        assert(!loaded.force_response(chip,gain));
        gain.nearest[0] -= gain.loss[0];
        assert(loaded.force_response(chip,gain) == gain.loss[0]);
        loaded.race.bank = 8.;
        assert(!loaded.force_response(chip,gain));
    }
    const Held thrower{&GoblinBarrel, &GoblinBarrel.stats, 3., 0};
    const Held dig{&Miner, &Miner.stats, 3., 2};
    const auto toss = campaign.compose(giant, thrower, 0);
    const auto tunnel = campaign.compose(giant, dig, 0);
    assert(toss && tunnel && toss->second.time < tunnel->second.time);
    assert(toss->second.p.y > 23. && toss->second.p.x < 9.);
    assert(!campaign.compose(dig, thrower, 0));
    giant.slot = -1;
    assert(!campaign.compose(giant, yard, 0));

    // The initiative belongs to the observed wave, even after the
    // second command window. A visible counterpush can preempt it.
    auto attack = run;
    attack.tick = planned.tick - 90;
    attack.seq = 1;
    attack.event_type = "action_executed";
    auto payment = stop;
    payment.position = cr::Point{7500, obs.own_y(21500)};
    payment.tick = attack.tick + 25;
    payment.seq = 2;
    payment.event_type = "card_revealed";
    auto trace = planned;
    trace.events = {attack, payment};
    bank.update(trace);
    bank.update(trace);
    assert(bank.assault.core == HogRider.id && bank.assault.side == 0);
    assert(bank.assault.answer == Cannon.id && bank.plays == 1);
    using Stage = plans::Campaign::Stage;
    assert(campaign.stage() == Stage::recover);
    trace.entities[0].name = "HogRider";
    trace.entities[0].position = cr::Point{3500, obs.own_y(19500)};
    const auto phase = [&] {
        const Board frame(trace);
        plans::Search next{frame, trace, bank, live_field, bids, plans::Timer::time_point::max(), {}, {}};
        return plans::Campaign(next,mission).stage();
    };
    assert(phase() == Stage::convert);
    auto flank = trace.entities[0];
    flank.owner = 1 - obs.owner;
    flank.entity_id = 42;
    flank.position = cr::Point{14500, obs.own_y(15500)};
    trace.entities.push_back(flank);
    assert(phase() == Stage::cover);
    trace.tick = attack.tick + 241;
    assert(phase() == Stage::neutral);
    probe.race.threat = find(HogRider.id);
    probe.race.their_order = .25;
    probe.race.bank = 4.;
    std::array<Held,5> choices{};
    choices[0] = {&HogRider, &HogRider.stats, 4., 0};
    choices[4] = {&Cannon, &Cannon.stats, 3., -1};
    assert(!campaign.funded(bids[1],choices));
    probe.race.bank = 7.;
    assert(campaign.funded(bids[1],choices));
    choices[4].slot = 0;
    assert(!campaign.funded(bids[1],choices));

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
    Ledger shields;
    auto knight = turret;
    knight.entity_kind = "character";
    knight.name = "KnightHero";
    knight.shield = 818;
    knight.owner = obs.owner;
    race.entities = {knight};
    shields.update(race);
    assert(shields.lower == 6.);
    race.entities.front().owner = 1-obs.owner;
    shields.update(race);
    shields.update(race);
    race.entities.front().shield = 280;
    shields.update(race);
    race.entities.front().shield.reset();
    shields.update(race);
    assert(shields.lower == 4. && shields.upper == 4. && !shields.plays);
    race.entities.front().shield = 818;
    shields.update(race);
    assert(shields.lower == 2. && shields.upper == 2. && !shields.plays);
    return cr::wait();
}
'''


CONTACT_PROBE = r'''
#include "campaign.hpp"
#include <cassert>
void init(int) {}

using namespace s1;

void check_contacts(const cr::Observation& obs) {
    {
        contact::Field allies;
        contact::deploy(allies,BattleHealer,BattleHealer.stats,{4.,8.},4.,true,0.);
        assert(allies.healing.size() == 1 && allies[0].healer);
        allies[0].hp = 1000.;
        for (const auto* c : {&Knight, &BabyDragon, &Cannon, &BattleHealer})
            allies.push_back(contact::body(&c->stats,{4.,9.},500.,1000.,3.,true,c == &Cannon));
        allies.push_back(contact::body(&Knight.stats,{4.,9.},500.,1000.,3.,false,false));
        allies.healing.front().apply(allies,1.,1.2);
        allies[1].p.x += 5.;
        for (int i = 1; i < 7; ++i)
            allies.healing.front().apply(allies,1.+.2*i,1.2+.2*i);
        assert(allies[0].hp == 1000. && allies[1].hp == 820. && allies[2].hp == 820.);
        assert(allies[3].hp == 500. && allies[4].hp == 500. && allies[5].hp == 500.);
        contact::Healing hit{{4.,8.},0.,true,40};
        hit.apply(allies,0.,.2);
        hit.apply(allies,.2,.4);
        assert(allies[1].hp == 820. && allies[2].hp == 860.);
        contact::Healing active{{4.,8.},-.75,true,40};
        active.apply(allies,0.,.2);
        active.apply(allies,.2,.4);
        active.apply(allies,.4,.6);
        assert(allies[2].hp == 900.);
    }
    // The opponent receives the reward only after each killing hit.
    {
        using namespace contact;
        const auto* small = combat::elixir_split_stats("ElixirGolem2");
        const auto* blob = combat::elixir_split_stats("ElixirGolem4");
        assert(small && blob && small->buildings_only.value_or(false) && blob->move_speed == 90);
        for (bool own : {false, true}) {
            auto root = body(&ElixirGolem.stats, {9., 15.}, 50., 2507., 3., own, false);
            assert(root.spawn == Spawn::halves && root.death_elixir == 1. && root.size == .6);
            Field split;
            release(split, root, 2.);
            assert(split.size() == 2);
            for (auto& half : split) {
                assert(std::abs(root.p.gap2(half.p) - .5625) < 1e-6);
                assert(std::abs(half.ready - 2.05) < 1e-6);
                assert(half.spawn == Spawn::blobs && half.death_elixir == .5);
            }
            Field fragments;
            release(fragments, split.front(), 2.);
            assert(fragments.size() == 2);
            for (auto& part : fragments)
                assert(part.size == .4 && part.speed == 1.8 && part.death_elixir == .5 && part.spawn == Spawn::none);

            Field scene;
            scene.push_back(root);
            const auto alive = project(scene,obs,1);
            assert(alive.unclaimed == (own ? -4. : 4.) && alive.rewards.empty());
            auto guard = body(&Valkyrie.stats, {9., 15.}, 5000., 5000., 4., !own, false);
            guard.damage = 5000.;
            guard.windup = 0.;
            guard.speed = 0.;
            guard.period = .25;
            scene.push_back(guard);
            const auto early = project(scene, obs, 1);
            assert(early.elixir_earned(!own) == 1. && early.elixir_earned(!own, .1) == 0.);
            assert(early.elixir_earned(own) == 0.);
            assert(early.unclaimed == (own ? -3. : 3.));
            auto outcome = project(scene, obs, 20);
            assert(outcome.elixir_earned(!own) == 4. && outcome.rewards.size() == 7);
            assert(outcome.unclaimed == 0.);
            auto unpriced = outcome;
            unpriced.rewards.clear();
            const double delta = utility(outcome, 0.) - utility(unpriced, 0.);
            assert(std::abs(delta - (!own ? 740. : -740.)) < 1e-6);
        }

        struct Opponent {
            std::map<cr::Id, int> last_seen;
            int enemy_plays = 0;
            double enemy_elixir = 2.5;
        } opponent;
        Field wave;
        wave.push_back(body(&Knight.stats, {3.5, 19.}, 2822., 2822., 3., true, false));
        Result approach;
        approach.end = 6.;
        approach.priority = 300.;
        approach.objective = {3.5, 25.5};
        const auto initial = intercept(wave, approach, opponent, .3);
        assert(initial && initial->card == &Knight && initial->delay == 1.75);
        approach.rewards.push_back({.6, 1., false});
        const auto funded = intercept(wave, approach, opponent, .3);
        assert(funded && funded->delay == .75);
        approach.rewards.front().time = 4.;
        const auto too_late = intercept(wave, approach, opponent, .3);
        assert(too_late && too_late->delay == initial->delay);
        for (bool own : {false,true}) {
            Field row;
            deploy(row,RoyalRecruits,RoyalRecruits.stats,{8.5,12.5},7.,own,0.);
            assert(row.size() == 6 && row.front().p.x == 1.5 && row.back().p.x == 15.5);
            assert(row.front().p.y == (own ? 12.75 : 12.25));
            assert(row.back().ready == 2.5);
            row.clear();
            deploy(row,RoyalHogs,RoyalHogs.stats,{9.5,13.5},5.,own,0.);
            assert(row.size() == 4 && row.front().p.x == 11.25 && row.back().p.x == 7.75);
            row.clear();
            deploy(row,Wallbreakers,Wallbreakers.stats,{3.5,14.5},2.,own,0.);
            assert(row.size() == 2 && row.front().p.x == 4.25 && row.back().p.x == 2.75);
            assert(row.back().ready == 2.1);
            row.clear();
            deploy(row,SkeletonDragons,SkeletonDragons.stats,{.5,6.5},4.,own,0.);
            assert(row.front().p.x == 2. && row.back().p.x == .25);
            row.clear();
            deploy(row,Skeletons,Skeletons.stats,{3.5,13.5},1.,own,0.);
            assert(row.size() == 3 && row.front().p.x == 3.5);
            assert(row[1].p.x == 3. && row[2].p.x == 4.);
            assert((row[0].p.y > row[1].p.y) == own);
            assert(row[2].arrival == row[0].arrival);
            row.clear();
            deploy(row,SpearGoblins,SpearGoblins.stats,{14.5,12.5},2.,own,0.);
            assert(row[1].p.x > 15. && row.back().p.x < 14.);
            assert(row.back().ready == 2.2);
            row.clear();
            deploy(row,Goblins,Goblins.stats,{4.5,12.5},2.,own,0.);
            assert(row.size() == 4 && row[0].p.x < 3.8 && row[3].p.x > 5.2);
            assert(std::abs(row.back().arrival - 1.6) < .001);
            row.clear();
            deploy(row,Bats,Bats.stats,{14.5,12.5},2.,own,0.);
            assert(row.size() == 5 && row.front().p.x < 13.6);
            assert((row.front().p.y > 12.5) == own);
        }
        const auto* evo = find_stats(Tesla.id,1);
        assert(evo);
        for (auto stats : {&Tesla.stats,evo}) {
            auto tesla = body(stats,{9.,10.},1500.,1500.,4.,true,true);
            assert(tesla.decay == 60. && tesla.windup == .4);
        }
        for (bool own : {false,true}) {
            Field pump;
            pump.push_back(body(&ElixirCollector.stats,{5.,5.},1.,1100.,6.,own,true));
            assert(pump[0].collector && pump[0].decay == 10.);
            auto full = pump[0];
            full.hp = full.full;
            full.ready = 2.;
            assert(full.material(2.,120.) > 6. && full.material(2.,10.) < 1.);
            full.hp *= .5;
            assert(full.material(2.,120.) > 4. && full.material(2.,120.) < 5.);
            pump[0].ready = 0.;
            const auto result = project(pump,obs,2);
            assert(result.elixir_earned(own) == 1. && result.elixir_earned(!own) == 0.);
        }
        Field siege;
        deploy(siege,Xbow,Xbow.stats,{2.5,12.5},6.,true,0.);
        approach.end = 9.6;
        assert(intercept(siege,approach,opponent,.3));
        siege.front().p.x = 1.5;
        assert(!intercept(siege,approach,opponent,.3));

        auto frame = obs;
        frame.entities.clear();
        frame.events.clear();
        frame.elixir_multiplier = 1.;
        s1::Ledger ledger;
        ledger.tick = frame.tick;
        ledger.lower = ledger.upper = 2.;
        const auto troop = [&](cr::Id id, bool own, std::string_view name) {
            cr::Entity unit{};
            unit.entity_id = id;
            unit.owner = own ? obs.owner : 1 - obs.owner;
            unit.entity_kind = "character";
            unit.name = name;
            unit.position = cr::Point{3500, obs.own_y(12500)};
            unit.hitpoints = unit.max_hitpoints = 576;
            return unit;
        };
        const double step = 5. / 56.;
        frame.entities = {troop(101, true, "ElixirGolem1"), troop(102, false, "ElixirGolem1")};
        ledger.update(frame);
        frame.tick += 5;
        frame.entities = {troop(103, true, "ElixirGolem2"), troop(104, true, "ElixirGolem2")};
        ledger.update(frame);
        assert(std::abs(ledger.estimate() - (3. + step)) < 1e-6);
        ledger.update(frame);
        assert(std::abs(ledger.estimate() - (3. + step)) < 1e-6);
        frame.tick += 10;
        frame.entities.erase(frame.entities.begin());
        ledger.update(frame);
        assert(std::abs(ledger.estimate() - (3. + 3. * step)) < 1e-6);
        frame.tick += 5;
        frame.entities.front().hitpoints = 0;
        ledger.update(frame);
        assert(std::abs(ledger.estimate() - (3.5 + 4. * step)) < 1e-6);
    }
    {
        auto view = obs;
        cr::Entity tank{};
        tank.owner = obs.owner;
        tank.name = "Giant";
        tank.entity_kind = "character";
        tank.entity_id = 70;
        tank.hitpoints = tank.max_hitpoints = 4000;
        tank.position = cr::Point{3500, obs.own_y(20000)};
        view.entities = {tank};
        assert(!plans::Search::tanking(contact::observe(view,{}),0));
        cr::Entity shot{};
        shot.entity_kind = "projectile";
        shot.entity_id = 71;
        shot.name = "TowerPrincessProjectile";
        shot.owner = 1-obs.owner;
        shot.position = cr::Point{3500, obs.own_y(23500)};
        view.entities.push_back(shot);
        auto locked = contact::observe(view,{});
        assert(plans::Search::tanking(locked,0));
        assert(!plans::Search::tanking(locked,1));
        for (auto& u : locked) if (u.own && !u.tower) u.hp = 100.;
        assert(!plans::Search::tanking(locked,0));
    }
    {
        auto view = obs;
        cr::Entity marker{};
        contact::Field army;
        contact::deploy(army,SkeletonArmy,*find_stats(SkeletonArmy.id,1),{4.5,14.5},3.,true,0.);
        assert(army.size() == 16 && army[0].general && army[0].shield == 130.);
        assert(army[0].p.y == 13.5 && army[0].range == 1.6);
        assert(army[1].commander == 0 && contact::revive(army,army[1],2.));
        auto enemy = army[2];
        enemy.own = false;
        assert(!enemy.accepts(army[1],4.) && army[1].accepts(enemy,4.));
        army[0].hp = 0.;
        assert(!contact::revive(army,army[2],2.));
        cr::Entity leader{};
        leader.name = "SkeletonArmy_EV1_General";
        leader.entity_kind = "character";
        leader.entity_id = 123;
        leader.max_hitpoints = 130;
        leader.position = cr::Point{3500,obs.own_y(11000)};
        leader.owner = obs.owner;
        auto infantry = leader;
        infantry.entity_id++;
        infantry.name = "SkeletonArmy_EV1_Soldier";
        view.entities = {leader,infantry};
        auto linked = contact::observe(view,{});
        assert(linked.back().commander == int(linked.size())-2);
        assert(linked[linked.back().commander].shield == 130.);
        leader.entity_id += 2;
        view.entities.insert(view.entities.begin(),leader);
        assert(contact::observe(view,{}).back().commander < 0);
        contact::Field standard;
        contact::deploy(standard,SkeletonArmy,SkeletonArmy.stats,{4.5,14.5},3.,true,0.);
        assert(standard.size() == 15 && standard.front().commander == -1);
        contact::Field dig;
        dig.push_back(contact::body(&MightyMiner.stats,{5.5,13.5},2500.,3595.,4.,true,false));
        dig.activation = {contact::power("MightyMinerLaneSwitch"),0};
        auto cancelled = dig;
        cancelled[0].hp = 0.;
        contact::deliver(cancelled,8);
        assert(cancelled.blasts.empty());
        contact::deliver(dig,7);
        assert(dig.blasts.empty());
        contact::deliver(dig,8);
        contact::deliver(dig,9);
        assert(dig.blasts.size() == 1 && dig.blasts[0].p.x == 5.5 && dig.blasts[0].damage == 531.);
        assert(dig[0].p.x == 12.5 && dig[0].p.y == 13.5 && dig[0].ready > dig[0].arrival);
        contact::Field drill;
        contact::deploy(drill,GoblinDrill,*find_stats(GoblinDrill.id,1),{3.5,23.5},4.,true,0.);
        assert(drill.size() == 1 && drill.front().drill_hides == 2);
        const double birth = drill.front().birth;
        contact::hide_drill(drill,drill.front(),5.);
        assert(drill.size() == 3 && drill[0].arrival == 6. && drill[0].birth == birth+1.);
        assert(drill[1].ready == 5.55 && drill[2].ready == 5.55);
        contact::hide_drill(drill,drill.front(),7.);
        assert(drill.size() == 4 && drill[0].drill_hides == 0);
        contact::release(drill,drill.front(),9.);
        assert(drill.size() == 6);
        marker.name = "GoblinDrill_EV1";
        marker.entity_kind = "building";
        marker.entity_id = 60;
        marker.owner = 1-obs.owner;
        marker.position = cr::Point{3500,obs.own_y(8500)};
        marker.hitpoints = 1050;
        marker.max_hitpoints = 2100;
        view.entities = {marker};
        auto seen = contact::observe(view,{});
        assert(seen.back().spawn == contact::Spawn::drill && seen.back().drill_hides == 1);
        contact::Field balloon;
        contact::deploy(balloon,Balloon,*find_stats(Balloon.id,2),{3.5,23.5},5.,true,0.);
        assert(balloon.front().delayed == 384.);
        assert(contact::delayed_damage("BalloonHero_Bomb") == 384.);
        marker.name = "MightyMinerBomb";
        marker.hitpoints = marker.max_hitpoints = 0;
        view.entities = {marker};
        const auto bomb = contact::observe(view,{});
        assert(contact::project(bomb,view,4).loss[1] == 0.);
        assert(contact::project(bomb,view,6).loss[1] == 531.);
        marker.name = "BalloonBomb";
        marker.entity_id = 79;
        marker.entity_kind = "building";
        marker.hitpoints = marker.max_hitpoints = 0;
        marker.owner = 1-obs.owner;
        marker.position = cr::Point{3500,obs.own_y(8500)};
        view.entities = {marker};
        contact::History prev;
        const auto fresh = contact::observe(view,prev);
        assert(fresh.blasts.size() == 1);
        assert(contact::project(fresh,view,14).loss[1] == 0.);
        assert(contact::project(fresh,view,16).loss[1] == 384.);
        for (int i=0; i<10; ++i) {
            prev.update(view);
            view.tick += 5;
        }
        const auto near = contact::observe(view,prev);
        assert(contact::project(near,view,3).loss[1] == 384.);
        assert(contact::project(near,view,35).loss[1] == 384.);
        auto tower = fresh.front();
        tower.building = true;
        tower.size = 1.;
        tower.p = {4.,6.};
        assert(contact::overlaps({7.,9.},3.,tower));
        assert(!contact::overlaps({8.,6.},3.,tower));
        tower.own = false;
        tower.damage = 0.;
        contact::Field field;
        field.push_back(tower);
        const double radius = Fireball.stats.spell_radius.value()*.001;
        const auto hit = [&](double x) {
            return contact::project(field,obs,25,{&Fireball,{x,6.},0.,true}).loss[0];
        };
        assert(hit(4.+radius+.95) == Fireball.ranked_crown_damage);
        assert(hit(4.+radius+1.) == 0.);
        tower.building = false;
        assert(contact::overlaps({7.,8.},3.,tower));
        assert(!contact::overlaps({7.,9.},3.,tower));
    }
    {
        // A defender crosses an X-Bow bolt already heading to the
        // princess. The nearer unit must not steal the observed lock.
        auto view = obs;
        cr::Entity bow{};
        bow.entity_id = 110;
        bow.owner = obs.owner;
        bow.name = "Xbow";
        bow.entity_kind = "building";
        bow.position = cr::Point{2500,obs.own_y(12500)};
        bow.hitpoints = bow.max_hitpoints = 2556;
        cr::Entity decoy = bow;
        decoy.owner = 1-obs.owner;
        decoy.entity_id = 111;
        decoy.name = "IceSpirits";
        decoy.entity_kind = "character";
        decoy.position = cr::Point{3391,obs.own_y(18914)};
        decoy.hitpoints = decoy.max_hitpoints = 230;
        cr::Entity bolt{};
        bolt.entity_id = 112;
        bolt.owner = obs.owner;
        bolt.name = "xbow_projectile";
        bolt.entity_kind = "projectile";
        bolt.position = cr::Point{2576,obs.own_y(13497)};
        view.entities = {bow,decoy,bolt};
        auto check = [&](bool tower) {
            const auto f = contact::observe(view,{});
            const auto a = std::ranges::find(f,bow.entity_id,&contact::Piece::entity);
            assert(a != f.end() && a->missile && a->missile->speed == 32.);
            assert(a->destination >= 0 && f[a->destination].tower == tower);
            assert(a->target == a->destination && a->in_range);
        };
        check(true);
        view.entities.back().position = cr::Point{2775,obs.own_y(14480)};
        check(false);
    }
    {
        const auto& original = obs;
        using namespace contact;
        auto obs=original;
        History prior;
        prior.update(obs);
        obs.tick += 5;
        cr::Entity turret{};
        turret.entity_id=90;
        turret.owner=obs.owner;
        turret.name="MusketeerTurret";
        turret.entity_kind="building";
        turret.position=cr::Point{3500,obs.own_y(21000)};
        turret.hitpoints=2000;
        turret.max_hitpoints=2454;
        obs.entities={turret};
        auto forecast=observe(obs,prior);
        auto find_turret = [&](const Field& field) {
            const auto it=std::ranges::find(field, turret.entity_id, &Piece::entity);
            assert(it != field.end());
            return *it;
        };
        auto simulated=find_turret(forecast);
        assert(simulated.windup==.5 && simulated.size==.6 && simulated.missile->shot=="MusketeerTurret_Projectile");
        assert(std::abs(simulated.ready-.875)<1e-6);
        prior.update(obs);
        obs.tick+=5;
        assert(std::abs(find_turret(observe(obs,prior)).ready-.625)<1e-6);

        cr::Deployment native{};
        native.remaining_wall_ms=300;
        native.remaining_native_ms=350;
        obs.entities.front().deployment_runtime=native;
        assert(std::abs(find_turret(observe(obs,prior)).ready-.3)<1e-6);
        obs.entities.front().deployment_runtime.reset();
        prior={};
        cr::Entity shot{};
        shot.entity_id=91;
        shot.owner=obs.owner;
        shot.name="MusketeerTurret_Projectile";
        shot.entity_kind="projectile";
        shot.position=cr::Point{3500,obs.own_y(23200)};
        obs.entities.push_back(shot);
        forecast=observe(obs,prior);
        simulated=find_turret(forecast);
        assert(simulated.destination>=0);
        assert(forecast[simulated.destination].tower && !forecast[simulated.destination].own);
        assert(std::abs(simulated.next-.46)<1e-6 && std::abs(simulated.flight-.115)<1e-6);
        assert(project(forecast,obs,1).loss[0]>=237.);
    }
    {
        const auto& original = obs;
        using namespace contact;
        auto obs = original;
        cr::Entity sparky{};
        sparky.entity_id = 90;
        sparky.owner = 1 - obs.owner;
        sparky.name = "ZapMachine";
        sparky.position = cr::Point{3500, obs.own_y(13300)};
        sparky.hitpoints = sparky.max_hitpoints = 2319;
        sparky.entity_kind = "character";
        obs.entities = {sparky};
        History prior;
        prior.update(obs);
        obs.tick += 5;
        prior.update(obs);
        assert(prior.sparky_locks.size() == 1);
        obs.tick += 5;
        auto skeleton = sparky;
        skeleton.entity_id = 91;
        skeleton.owner = obs.owner;
        skeleton.name = "Skeleton";
        skeleton.hitpoints = skeleton.max_hitpoints = 130;
        skeleton.position = cr::Point{4500, obs.own_y(12100)};
        obs.entities.push_back(skeleton);
        auto field = observe(obs, prior);
        auto find_sparky = [&](Field& f) { return std::ranges::find(f, sparky.entity_id, &Piece::entity); };
        auto shooter = find_sparky(field);
        assert(shooter->target >= 0 && field[shooter->target].tower);
        assert(choose(*shooter, field, 0.) == shooter->target);
        assert(project(field, obs, 10).loss[1] == 2126.);
        obs.tick += 10;
        field = observe(obs, prior);
        shooter = find_sparky(field);
        assert(shooter->target < 0);
        const int target = choose(*shooter, field, 0.);
        assert(target >= 0 && field[target].entity == skeleton.entity_id);
    }
}

void check_fans(const cr::Observation& obs) {
    using namespace contact;
    const auto hp = 4858.;
    auto tower = [&](Point p, bool own) {
        Piece a{p,hp,hp,0.,own,true};
        a.tower = true;
        a.damage = a.speed = 0.;
        a.size = 1.;
        return a;
    };
    for (bool own : {false,true}) {
        auto hunter = body(&Hunter.stats,{4.,20.},1415.,1415.,4.,own,false);
        hunter.speed = 0.;
        Field close;
        close.push_back(hunter);
        close.push_back(tower({6.2,20.},!own));
        assert(project(close,obs,7).loss[!own] == 1340.);
        auto far = close;
        far[1].p.x = 9.55;
        const auto distant = project(far,obs,8).loss[!own];
        assert(distant > 134. && distant < 1340.);
        far.insert(far.begin()+1,tower({6.2,20.},!own));
        // The close target catches the entire volley ahead of the distant tower.
        assert(project(far,obs,8).loss[!own] == 1340.);

        auto firecracker = body(&Firecracker.stats,{5.,20.},486.,486.,3.,own,false);
        firecracker.speed = 0.;
        Field f;
        f.push_back(firecracker);
        f.push_back(tower({9.,20.},!own));
        f.push_back(tower({12.,20.},!own));
        f.push_back(tower({10.,26.},!own));
        assert(project(f,obs,4).loss[!own] == 0.);
        Trajectory trace;
        const auto hit = project(f,obs,11,{},&trace);
        assert(hit.loss[!own] > 510.);
        if (!own) {
            const auto& points = trace.samples[5];
            assert(!points.empty() && std::abs(points.front().p.x-4.) < 1.e-6);
        }
        const auto* evolved = find_stats(Firecracker.id,1);
        assert(evolved);
        f[0] = body(evolved,{5.,20.},486.,486.,3.,own,false);
        f[0].speed = 0.;
        assert(project(f,obs,11).loss[!own] > hit.loss[!own]);
        Field zones;
        zones.push_back(tower({9.,20.},!own));
        zones.fireworks.push_back({{9.,20.},0.,2.5,3.,own});
        zones.fireworks.push_back({{9.,20.},0.,1.2,2.5,own});
        assert(project(zones,obs,3).loss[!own] == 12.);
    }
    auto observed = obs;
    History history;
    history.update(observed);
    observed.tick += 5;
    cr::Entity shooter{};
    shooter.entity_id = 100;
    shooter.owner = obs.owner;
    shooter.name = "Firecracker";
    shooter.entity_kind = "character";
    shooter.position = cr::Point{5000,obs.own_y(20000)};
    shooter.hitpoints = shooter.max_hitpoints = 486;
    cr::Entity rocket{};
    rocket.entity_id = 101;
    rocket.owner = shooter.owner;
    rocket.name = "FirecrackerProjectile";
    rocket.entity_kind = "projectile";
    rocket.position = cr::Point{6500,obs.own_y(20000)};
    rocket.visible_aim = cr::Point{9500,obs.own_y(20000)};
    observed.entities = {shooter,rocket};
    auto snapshot = observe(observed,history);
    assert(snapshot.rockets.size() == 1 && std::abs(snapshot.rockets[0].at-.3) < 1.e-6);
    auto who = std::ranges::find(snapshot,shooter.entity_id,&Piece::entity);
    assert(who != snapshot.end() && std::abs(who->next-2.875) < 1.e-6);
    history.update(observed);
    observed.tick += 5;
    observed.entities = {shooter};
    snapshot = observe(observed,history);
    who = std::ranges::find(snapshot,shooter.entity_id,&Piece::entity);
    assert(who != snapshot.end() && std::abs(who->next-2.625) < 1.e-6);
}

void check_zap(const cr::Observation& obs) {
    using namespace contact;
    Field line;
    Piece tower{{3.5,25.5},4800.,4800.,0.,false,true};
    tower.tower = true;
    tower.size = 1.;
    line.push_back(tower);
    auto clock = tower;
    clock.next = 2.;
    clock.flight = 1.75;
    clock.stun_for(1.25,.5);
    assert(clock.next == 2.5 && clock.ready == 1.75 && clock.flight == 1.75);
    clock.stun_for(1.50,.5);
    assert(clock.next == 2.75 && clock.ready == 2.);
    clock.stun_for(1.50,.5);
    assert(clock.next == 2.75);
    auto mobile = clock;
    mobile.tower = mobile.building = false;
    mobile.stun_for(2.5,.5);
    assert(mobile.ready == 3. && mobile.next == 2.75);
    line.cast(&Zap,&Zap.stats,tower.p,0.);
    assert(project(line,obs,20).loss[0] == 77.);
    line.committed.clear();
    line.cast(&Zap,find_stats(Zap.id,1),tower.p,0.);
    assert(project(line,obs,12).loss[0] == 77.);
    assert(project(line,obs,15).loss[0] == 154.);
    for (auto& cast : line.committed) cast.p.x += 3.75;
    assert(project(line,obs,12).loss[0] == 0.);
    assert(project(line,obs,15).loss[0] == 77.);
}

void check_cannon_barrage(const cr::Observation& obs) {
    using namespace contact;
    const auto* evolved = find_stats(Cannon.id,1);
    assert(evolved && evolved->unit == "Cannon_EV1");
    for (bool own : {false,true}) {
        Field normal, deployed;
        deploy(normal,Cannon,Cannon.stats,{3.5,11.},3.,own,0.);
        deploy(deployed,Cannon,*evolved,{14.5,11.},3.,own,0.);
        assert(normal.barrages.empty() && deployed.barrages.size() == 1);
        const auto& bombs = deployed.barrages.front().bombs;
        assert(bombs.size() == 9);
        assert(bombs[0].p.x == 1.5 && bombs[0].p.y == (own ? 12.5 : 9.5));
        assert(bombs[6].p.x == 9. && bombs[6].p.y == (own ? 19.5 : 2.5));
        assert(std::abs(bombs[6].at-2.1) < 1.e-6 && std::abs(bombs[0].at-2.3) < 1.e-6);

        Field volley;
        cannon_barrage(volley,11.,own,1.);
        // The target square is covered by the first two near-row bombs.
        Piece tower{{4.,own ? 12.5 : 9.5},4858.,4858.,0.,!own,true};
        tower.tower = true;
        tower.damage = tower.speed = 0.;
        tower.size = 1.;
        volley.push_back(tower);
        assert(project(volley,obs,10).loss[!own] == 0.);
        assert(project(volley,obs,12).loss[!own] == 85.);
        volley[0].p.y += 3.;
        assert(project(volley,obs,12).loss[!own] == 0.);
        volley[0].p.y -= 3.;
        volley[0].own = own;
        assert(project(volley,obs,12).loss[own] == 0.);
    }

    Field sky;
    cannon_barrage(sky,11.,true,1.);
    sky.push_back(body(&Balloon.stats,{9.,19.8},2000.,2000.,5.,false,false));
    sky.back().damage = sky.back().speed = 0.;
    Trajectory trace;
    project(sky,obs,16,{},&trace);
    assert(trace.samples[15].size() == 1);
    assert(trace.samples[15][0].hp == 1583.);
    assert(std::abs(trace.samples[15][0].p.y-20.8) < 1.e-6);
    sky[0] = body(&Giant.stats,{9.,19.8},2000.,2000.,5.,false,false);
    sky[0].damage = sky[0].speed = 0.;
    trace = {};
    project(sky,obs,16,{},&trace);
    assert(trace.samples[15][0].hp == 1583. && std::abs(trace.samples[15][0].p.y-19.8) < 1.e-6);

    auto observed = obs;
    cr::Entity bomb{};
    bomb.entity_id = 201;
    bomb.owner = obs.owner;
    bomb.name = "Cannon_EV1_barrage_projectile";
    bomb.entity_kind = "projectile";
    bomb.position = cr::Point{6500,obs.own_y(10500)};
    bomb.visible_aim = bomb.position;
    auto marker = bomb;
    marker.entity_id = 202;
    marker.name = "Cannon_EV1_barrage_visualizer_fast";
    marker.entity_kind = "area";
    auto slow = bomb;
    slow.entity_id = 203;
    slow.position = cr::Point{1500,obs.own_y(10500)};
    slow.visible_aim = slow.position;
    cr::Entity enemy{};
    enemy.entity_id = 204;
    enemy.owner = 1-obs.owner;
    enemy.name = "Giant";
    enemy.entity_kind = "character";
    enemy.position = cr::Point{4000,obs.own_y(10500)};
    enemy.hitpoints = enemy.max_hitpoints = 2000;
    observed.entities = {bomb,marker,slow,enemy};
    History history;
    auto view = observe(observed,history);
    assert(view.barrages.size() == 1 && view.barrages[0].bombs.size() == 2 && view.committed.empty());
    history.update(observed);
    observed.tick += 5;
    view = observe(observed,history);
    assert(std::abs(view.barrages[0].bombs[0].at-.725) < 1.e-6);
    observed.entities = {slow,enemy};
    view = observe(observed,history);
    assert(view.barrages.size() == 1 && view.barrages[0].bombs.size() == 1);
    assert(view.barrages[0].hit.size() == 1);
    assert(view[view.barrages[0].hit.front()].entity == enemy.entity_id);
}

void check_royal_ghost(const cr::Observation& obs) {
    using namespace contact;
    const auto* evolved = find_stats(Ghost.id,1);
    assert(evolved && evolved->unit == "Ghost_EV1");
    auto tower = [](Point p, bool own, double d = 0.) {
        Piece unit{p,4858.,4858.,0.,own,true};
        unit.tower = unit.vs_air = true;
        unit.damage = d;
        unit.size = 1.;
        unit.speed = 0.;
        unit.range = 7.5;
        unit.period = unit.windup = .8;
        return unit;
    };

    Field approach;
    approach.push_back(tower({9.,8.5},true,173.));
    approach.push_back(body(&Ghost.stats,{9.,18.5},1840.,1840.,3.,false,false));
    assert(!approach[1].air && !approach[1].bridges_only());
    assert(choose(approach[0],approach,0.) == -1);
    assert(approach[0].accepts(approach[1],0.,true));
    Trajectory trace;
    project(approach,obs,16,{},&trace);
    assert(trace.samples[14].size() == 1);
    assert(std::abs(trace.samples[14][0].p.x-9.) < 1.e-6 && trace.samples[14][0].p.y < 15.);
    assert(trace.samples[14][0].hp == 1840.);

    Field attack;
    attack.push_back(tower({9.,16.2},true));
    attack.push_back(body(evolved,{9.,18.},1840.,1840.,3.,false,false));
    trace = {};
    assert(project(attack,obs,8,{},&trace).loss[1] == 551.);
    const auto& children = trace.samples[5];
    assert(children.size() == 3);
    assert(children[1].hp == 130. && children[2].hp == 130.);
    assert(std::abs(children[1].p.gap2(children[2].p)-16.) < 1.e-6);
    trace = {};
    project(attack,obs,14,{},&trace);
    assert(trace.samples[13].size() == 3); // Repeated visible hits summon nothing.
    attack[1] = body(&Ghost.stats,{9.,18.},1840.,1840.,3.,false,false);
    assert(project(attack,obs,8).loss[1] == 421.);

    attack[0] = tower({9.,16.2},true,173.);
    trace = {};
    project(attack,obs,12,{},&trace);
    assert(trace.samples[5][0].hp == 1840.);
    assert(trace.samples[11][0].hp < 1840.);

    Field quiet;
    quiet.push_back(tower({9.,12.},true,173.));
    auto retreat = body(&Ghost.stats,{9.,17.},1840.,1840.,3.,false,false);
    retreat.ghost_invisible = false;
    retreat.speed = 0.;
    quiet.push_back(retreat);
    trace = {};
    project(quiet,obs,25,{},&trace);
    assert(trace.samples[16][0].hp < 1840.); // It was targetable while visible.
    assert(trace.samples[16][0].hp == trace.samples[24][0].hp); // It recloaks outside melee range.

    auto visible = obs;
    cr::Entity royal{};
    royal.entity_id = 301;
    royal.owner = 1 - obs.owner;
    royal.name = "Ghost_EV1";
    royal.entity_kind = "character";
    royal.position = cr::Point{9000,obs.own_y(18000)};
    royal.hitpoints = royal.max_hitpoints = 1840;
    auto child = royal;
    child.entity_id = 302;
    child.name = "Ghost_EV1_Summon_Left";
    child.hitpoints = child.max_hitpoints = 130;
    auto overlay = royal;
    overlay.entity_id = 303;
    overlay.name = "GhostOverlay";
    visible.entities = {royal,child,overlay};
    const auto actual = observe(visible,{});
    const auto parent = std::ranges::find(actual,royal.entity_id,&Piece::entity);
    const auto summoned = std::ranges::find(actual,child.entity_id,&Piece::entity);
    assert(parent != actual.end() && parent->ghost == GhostForm::evolved && !parent->ghost_invisible);
    assert(summoned != actual.end() && summoned->ghost == GhostForm::summon &&
           summoned->damage == 130. && summoned->windup == .9 && !summoned->ghost_invisible);
    assert(std::ranges::find(actual,overlay.entity_id,&Piece::entity) == actual.end());
}

void check_future_river_jump(const cr::Observation& obs) {
    using namespace contact;
    for (bool forward : {false,true}) {
        const auto y = [&](double p) { return forward ? p : 32.-p; };
        Piece tower{{3.5,y(25.5)},4858.,4858.,0.,true,true};
        tower.tower = tower.vs_air = true;
        tower.speed = tower.damage = 0.;
        tower.size = 1.;
        auto hog = body(&HogRider.stats,{6.5,y(14.5)},2500.,2500.,4.,false,false);
        assert(jump_to_tower(hog,tower));
        assert(jump_to_tower(body(&RamRider.stats,hog.p,2500.,2500.,5.,false,false),tower));
        assert(!jump_to_tower(body(&Knight.stats,hog.p,2500.,2500.,3.,false,false),tower));
        auto bridge_hog = hog;
        bridge_hog.p.x = 4.;
        assert(!jump_to_tower(bridge_hog,tower));
        auto other_tower = tower;
        other_tower.p.x = 14.5;
        assert(!jump_to_tower(hog,other_tower));
        other_tower = tower;
        other_tower.king = true;
        assert(!jump_to_tower(hog,other_tower));

        Trajectory trace;
        Field f;
        f.push_back(tower);
        f.push_back(hog);
        // The candidate starts on dry ground with no observed jump velocity.
        assert(!hog.across.y);
        project(f,obs,8,{},&trace);
        const auto& landing = trace.samples[6].front().p;
        assert(landing.x > 4. && y(landing.y) >= 17.25 - 1.e-6);
        f[1] = bridge_hog;
        trace = {};
        project(f,obs,8,{},&trace);
        assert(trace.samples[5].front().p.x < 4.);
    }
}

void check_bandit_dash(const cr::Observation& obs) {
    using namespace contact;
    for (bool forward : {false,true}) {
        const auto y = [&](double p) { return forward ? p : 32.-p; };
        Piece tower{{3.75,y(23.5)},4858.,4858.,0.,true,true};
        tower.tower = tower.vs_air = true;
        tower.speed = tower.damage = 0.;
        tower.size = 1.;
        auto bandit = body(&Assassin.stats,{3.75,y(17.)},1447.,1447.,3.,false,false);
        auto knight = body(&MegaKnight.stats,bandit.p,3000.,3000.,7.,false,false);
        assert(bandit.bandit && bandit.jump == 0.);
        assert(!knight.bandit && knight.jump == 5. && !knight.dash_immune(1.));
        Field f;
        f.push_back(tower);
        f.push_back(bandit);
        auto p = bandit.p;
        int hit = -1;
        auto short_dash = bandit;
        short_dash.p.y = y(18.5); // 5 tiles leaves less than 3.5 between collision edges.
        auto q = short_dash.p;
        assert(!bandit_step(short_dash,f,0,0.,.2,q,hit));
        auto long_dash = bandit;
        long_dash.p.y = y(16.45);
        q = long_dash.p;
        assert(!bandit_step(long_dash,f,0,0.,.2,q,hit));
        assert(bandit_step(bandit,f,0,0.,.2,p,hit));
        assert(bandit_step(bandit,f,0,.6,.8,p,hit));
        assert(p.y == bandit.p.y && hit < 0 && !bandit.dash_immune(.799));
        assert(bandit_step(bandit,f,0,.8,1.,p,hit));
        assert(std::abs(y(p.y)-19.) < 1.e-6 && hit < 0 && bandit.dash_immune(.9));
        assert(bandit_step(bandit,f,0,1.,1.2,p,hit));
        assert(std::abs(y(p.y)-21.) < 1.e-6 && hit < 0);
        assert(bandit_step(bandit,f,0,1.2,1.4,p,hit));
        assert(hit == 0 && std::abs(y(p.y)-21.25) < 1.e-6 && !bandit.bandit_dashing);
        assert(bandit.dash_immune(1.35) && !bandit.dash_immune(1.4));

        // An existing projectile reaches the Bandit during the dash; a
        // later one arrives outside immunity. The dash deals ranked 621.
        Piece first{{17.,y(31.)},1000.,1000.,0.,true,true};
        first.speed = 0.;
        first.damage = 173.;
        first.destination = 1;
        first.flight = 1.;
        auto later = first;
        later.flight = 1.8;
        f.push_back(first);
        f.push_back(later);
        Trajectory trace;
        assert(project(f,obs,11,{},&trace).loss[1] == 621.);
        assert(trace.samples[6][0].hp == 1447.);
        assert(trace.samples[10][0].hp == 1274.);
    }
}

void check_phoenix(const cr::Observation& obs) {
    using namespace contact;
    const auto stats = combat::profile("Phoenix");
    assert(stats.stats && stats.stats->ranked_hitpoints == 1680);
    for (bool own : {false,true}) {
        const Point p{3.5,own ? 23. : 9.}, crown{3.5,own ? 25. : 7.};
        Piece tower{crown,1200.,1200.,0.,!own,true};
        tower.tower = tower.vs_air = true;
        tower.damage = 0.;
        tower.speed = tower.windup = 0.;
        tower.range = 7.5;
        auto bird = body(stats.stats,p,1.,1680.,4.,own,false);
        Field fight;
        fight.push_back(tower);
        fight.push_back(bird);
        fight.blasts.push_back({p,.05,3.,!own,.25});
        assert(project(fight,obs,8).loss[!own] == 261.);

        Field children;
        release(children,bird,.2);
        assert(children.size() == 1 && children.blasts.size() == 1);
        auto& egg = children.front();
        assert(egg.hp == 507. && egg.speed == 0. && egg.damage == 0.);
        assert(!tower.accepts(egg,.4) && tower.accepts(egg,.6));
        assert(!tower.accepts(egg,.4,true));
        assert(std::abs(egg.birth-4.05) < 1.e-6);
        produce(children,egg,4.05);
        assert(children.size() == 2 && children[0].hp == 0.);
        const auto reborn = children.back();
        assert(reborn.hp == 1680. && reborn.damage == 347. && reborn.air && reborn.vs_air);
        assert(reborn.spawn == Spawn::none && std::abs(reborn.ready-4.8) < 1.e-6);
        assert(std::abs(reborn.p.y-p.y-(own ? 1.1 : -1.1)) < 1.e-6);
        release(children,reborn,5.);
        assert(children.size() == 2 && children.blasts.size() == 1);
        bird.full = 1.;
        release(children,bird,.2);
        assert(children.back().full == 1.);
        produce(children,children.back(),4.05);
        assert(children.back().full == 1. && children.back().spawn == Spawn::none);

        Field bank;
        bank.push_back(phoenix_egg({9.,own ? 14.5 : 17.5},own,507.,507.,0.));
        produce(bank,bank.front(),3.8);
        assert(std::abs(bank.back().p.x-7.9) < 1.e-6);
        assert(bank.back().p.y == (own ? 14.5 : 17.5));

        auto scene = obs;
        cr::Entity shell{};
        shell.entity_id = 771;
        shell.name = "PhoenixEgg";
        shell.entity_kind = "character";
        shell.owner = own ? scene.owner : 1-scene.owner;
        shell.position = cr::Point{3500,scene.own_y(int(p.y*1000.))};
        shell.hitpoints = 1;
        shell.max_hitpoints = 507;
        scene.entities = {shell};
        History history;
        history.update(scene);
        scene.tick += 5;
        history.update(scene);
        scene.tick += 5;
        auto observed = observe(scene,history);
        const auto found = std::ranges::find(observed,shell.entity_id,&Piece::entity);
        assert(found != observed.end() && std::abs(found->birth-3.3) < 1.e-6);
        assert(found->p.gap2(p) < 1.e-6 && found->untargetable_until == 0.);
        assert(found->damage == 0. && found->speed == 0. && found->size == .6);

        Field hatch;
        hatch.push_back(tower);
        hatch.push_back(phoenix_egg(p,own,1.,507.,0.));
        assert(project(hatch,obs,24).loss[!own] == 0.);
        assert(project(hatch,obs,32).loss[!own] > 0.);
        assert(project(hatch,obs,32,{&Zap,p,-1.2,!own}).loss[!own] == 0.);

        scene.entities[0].name = "PhoenixNoRespawn";
        scene.entities[0].entity_id = 772;
        scene.entities[0].hitpoints = scene.entities[0].max_hitpoints = 1680;
        observed = observe(scene,history);
        const auto revived = std::ranges::find(observed,scene.entities[0].entity_id,&Piece::entity);
        assert(revived != observed.end() && revived->air && revived->damage == 347.);
        assert(revived->spawn == Spawn::none && revived->windup == .5 && revived->ready == .625);

        scene.entities[0].name = "PhoenixFireball";
        scene.entities[0].entity_kind = "projectile";
        observed = observe(scene,{});
        assert(observed.blasts.size() == 1 && observed.blasts[0].own == own);
        assert(observed.blasts[0].p.gap2(p) < 1.e-6);
        assert(observed.back().spawn == Spawn::phoenix_egg);
    }
}

void check_observed_assassin_dash(const cr::Observation& obs) {
    using namespace contact;
    for (bool own : {false,true}) {
        auto current = obs;
        cr::Entity assassin{};
        assassin.entity_id = 221;
        assassin.owner = own ? current.owner : 1-current.owner;
        assassin.name = "Assassin";
        assassin.entity_kind = "character";
        assassin.hitpoints = assassin.max_hitpoints = 1447;
        const int crown = own ? 25500 : 6500;
        const int forward = own ? 1 : -1;
        assassin.position = cr::Point{3500,current.own_y(crown-forward*6000)};
        current.entities = {assassin};
        History history;
        history.update(current);
        current.tick += 5;
        assassin.position = cr::Point{3500,current.own_y(crown-forward*4000)};
        current.entities = {assassin};
        auto field = observe(current,history);
        auto attacker = std::ranges::find(field,assassin.entity_id,&Piece::entity);
        assert(attacker != field.end() && attacker->bandit_dashing);
        assert(attacker->target >= 0 && field[attacker->target].tower);
        assert(project(field,current,3).loss[!own] == 621.);

        // A nearby alternative target leaves the actual dash aim ambiguous.
        auto guard = assassin;
        guard.entity_id = 222;
        guard.owner = 1-assassin.owner;
        guard.name = "Knight";
        guard.position = cr::Point{3600,current.own_y(crown-forward*2800)};
        current.entities.push_back(guard);
        field = observe(current,history);
        attacker = std::ranges::find(field,assassin.entity_id,&Piece::entity);
        assert(attacker != field.end() && !attacker->bandit_dashing);

        // A stationary attacker has already spent part of the wind-up.
        History stationary;
        assassin.position = cr::Point{3500,current.own_y(crown-forward*6000)};
        current.entities = {assassin};
        for (int k = 0; k < 3; ++k) {
            stationary.update(current);
            current.tick += 5;
        }
        field = observe(current,stationary);
        attacker = std::ranges::find(field,assassin.entity_id,&Piece::entity);
        assert(attacker != field.end() && !attacker->bandit_dashing);
        assert(std::abs(attacker->bandit_windup-.15) < 1.e-6);
        assert(project(field,current,5).loss[!own] == 621.);

        current.tick += 10; // A gap in the public observations invalidates the timing.
        field = observe(current,stationary);
        attacker = std::ranges::find(field,assassin.entity_id,&Piece::entity);
        assert(attacker != field.end() && attacker->bandit_windup < 0.);
    }
}

cr::Action decide(const cr::Observation& obs) {
    check_contacts(obs);
    check_phoenix(obs);
    check_observed_assassin_dash(obs);
    check_bandit_dash(obs);
    check_future_river_jump(obs);
    check_royal_ghost(obs);
    check_fans(obs);
    check_cannon_barrage(obs);
    check_zap(obs);
    return cr::wait();
}
'''


QUEUE_PROBE = r'''
#include "search.hpp"
#include <cassert>

using namespace s1;

void init(int) {}

void check_spell_deadlines(const cr::Observation& obs) {
    auto bare = obs;
    for (auto& t : bare.towers)
        if (t.owner == obs.owner && t.tower_kind == "princess_left")
            t.hitpoints = 220;
    for (auto& player : bare.players)
        if (player.owner == obs.owner)
            player.next_card = Log.id;
    bare.entities.clear();
    bare.events.clear();
    bare.placements = {};
    bare.hand_slots = {};
    {
        auto chase = bare;
        chase.phase = "normal";
        chase.remaining_ms = 18000;
        chase.elapsed_ms = 162000;
        chase.effective_elixir = 6.;
        for (auto& player : chase.players) {
            player.crowns = 0;
            if (player.owner == chase.owner)
                player.hand = {Fireball.id,Zap.id,Knight.id,Cannon.id};
        }
        for (auto& t : chase.towers)
            if (t.owner != chase.owner && t.position && (*t.position)[0] == 3500) {
                t.active = true;
                t.hitpoints = 320;
            }
        const std::vector<Candidate> casts{
            {cr::play(0,3,chase.own_row(25)),&Fireball,&Fireball.stats,{3.5,25.5},0.,4.,1012.},
            {cr::play(1,3,chase.own_row(25)),&Zap,&Zap.stats,{3.5,25.5},0.,2.,306.}
        };
        auto attempt = [&] { return finish::choose(Board(chase),{},casts,{}); };
        const auto play = attempt();
        assert(play && std::get<cr::Play>(*play).slot == 0);
        chase.remaining_ms = 30000;
        assert(!attempt());
        for (auto& player : chase.players)
            if (player.owner != chase.owner) player.crowns = 1;
        assert(attempt());
        chase.remaining_ms = 1500;
        assert(!attempt());
    }
    {
        auto clock = bare;
        clock.phase = "overtime";
        clock.elapsed_ms = 280000;
        clock.remaining_ms = 20000;
        clock.effective_elixir = 9.;
        for (auto& player : clock.players)
            if (player.owner == clock.owner) {
                player.hand = {Fireball.id,Knight.id,Cannon.id,Skeletons.id};
                player.next_card = Zap.id;
            }
        for (auto& tower : clock.towers)
            if (tower.position && (*tower.position)[0] == 3500)
                tower.hitpoints = tower.owner == clock.owner ? 900 : 1200;
        Ledger rival;
        const auto cast = cr::play(0,3,clock.own_row(25));
        const std::vector<Candidate> spells{
            {cast,&Fireball,&Fireball.stats,{3.5,25.5},10.,4.,1100.}
        };
        auto attempt = [&] {
            clock.elapsed_ms = 300000 - *clock.remaining_ms;
            clock.tick = *clock.elapsed_ms / 50;
            return finish::choose(Board(clock),rival,spells,{});
        };
        const auto gain = attempt();
        assert(gain && plans::same(*gain,cast));
        clock.effective_elixir = 6.5;
        assert(!attempt());  // The first cast would spend the reserve.
        clock.effective_elixir = 9.;
        for (auto& player : clock.players)
            if (player.owner == clock.owner) player.next_card = Log.id;
        assert(attempt());  // The verified draw of Log is enough too.
        for (auto& player : clock.players)
            if (player.owner == clock.owner) player.next_card = Archer.id;
        assert(!attempt());  // An unknown future spell cannot cover the gap.
        for (auto& player : clock.players)
            if (player.owner == clock.owner) player.next_card = Zap.id;
        rival.seen[Fireball.id] = 1;
        rival.plays = 5;
        assert(!attempt());  // The opposing spell can restore their lead.
        rival = {};
        clock.remaining_ms = 1000;
        assert(!attempt());  // The spell arrives after time expires.
        clock.remaining_ms = 38000;
        assert(!attempt());  // Keep the defensive options earlier in overtime.
        clock.remaining_ms = 29000;
        for (auto& player : clock.players)
            if (player.owner == clock.owner) player.next_card = Archer.id;
        for (auto& tower : clock.towers)
            if (tower.owner != clock.owner && tower.position && (*tower.position)[0] == 3500)
                tower.hitpoints = 1508.;
        assert(!attempt());  // The other spell is not confirmed.
        rival.recent = {Archer.id,IceSpirits.id,Goblins.id,MiniPekka.id};
        assert(attempt());   // Three casts of 253 overcome 608 missing health.
        assert(rival.full_cycle(clock.own_player()));
        auto repeat = clock.own_player();
        repeat.hand[1] = rival.recent.back();
        assert(!rival.full_cycle(repeat));
        repeat.hand[1] = Mirror.id;
        assert(!rival.full_cycle(repeat));
        --rival.recent[0];
        assert(!attempt());  // An unverified rotation cannot promise the return.

        // A 35 HP lead holds without a reply, but not against Earthquake.
        clock.remaining_ms = 6000;
        for (auto& tower : clock.towers)
            if (tower.position && (*tower.position)[0] == 3500)
                tower.hitpoints = tower.owner == clock.owner ? 2665 : 2630;
        rival = {};
        rival.seen[Earthquake.id] = 1;
        rival.lower = rival.upper = 3.;
        rival.plays = 4;
        assert(!attempt());
        rival.plays = 5;
        const auto protect = attempt();
        assert(protect && plans::same(*protect,cast));
    }
}

cr::Action decide(const cr::Observation& obs) {
    check_spell_deadlines(obs);
    {
        auto queued = obs;
        queued.entities.clear();
        queued.events.clear();
        queued.placements = {};
        queued.hand_slots = {};
        queued.tick = 1705;
        queued.phase = "normal";
        queued.elapsed_ms = 85250;
        queued.remaining_ms = 94750;
        queued.elixir_multiplier = 1.;
        queued.effective_elixir = 4.;
        for (auto& t : queued.towers)
            if (t.owner == queued.owner && t.position && (*t.position)[0] == 3500)
                t.hitpoints = 1600;
        auto unit = [&](int id,int owner, std::string name,int x,int y,int hp) {
            cr::Entity e{};
            e.entity_id = id;
            e.owner = owner;
            e.name = std::move(name);
            e.entity_kind = "character";
            e.position = cr::Point{x,queued.own_y(y)};
            e.hitpoints = e.max_hitpoints = hp;
            return e;
        };
        auto hero = unit(40,queued.owner,"KnightHero",4500,7500,500);
        auto charge = unit(41,1-queued.owner,"Prince",3500,12500,2600);
        queued.entities = {hero,charge};
        constexpr auto skill = "Knight_hero_Ability";
        queued.ability_sources = {40};
        for (auto& player : queued.players)
            if (player.owner == queued.owner)
                player.abilities = {cr::Ability{40,skill,2.,true,0,0,1}};
        cr::PendingAction first{};
        first.owner = queued.owner;
        first.kind = "play_card";
        first.status = "queued";
        first.requested_tick = queued.tick-5;
        first.expected_execution_tick = queued.tick+16;
        first.hand_slot = 0;
        first.card_id = HogRider.id;
        first.target_grid = cr::Cell{14,queued.own_row(14)};
        first.effective_cost = 4.;
        queued.pending_actions = {first};
        const auto protect = [&] { return contact::in_transit(queued,{},10.); };
        const auto active = protect();
        const auto* tap = std::get_if<cr::ActivateAbility>(&active);
        assert(tap && tap->source_entity == 40 && tap->ability_id == skill);
        const auto hold = [&] { return std::holds_alternative<cr::Wait>(protect()); };
        queued.ability_sources.clear();
        assert(hold());
        queued.ability_sources = {40};
        queued.effective_elixir = 1.;
        assert(hold());
        queued.effective_elixir = 4.;
        queued.pending_actions[0].expected_execution_tick = queued.tick+1;
        queued.pending_actions[0].requested_tick = queued.tick-20;
        assert(hold());

        // An already paid skill off lane does not stop the incoming
        // Hog. Its occupied source must not block a fresh legal Cannon.
        first.kind = "activate_ability";
        first.hand_slot.reset();
        first.card_id.reset();
        first.target_grid.reset();
        first.effective_cost = 2.;
        first.ability_id = skill;
        first.source_entity = 40;
        queued.pending_actions = {first};
        queued.ability_sources.clear();
        queued.effective_elixir = 3.2;
        queued.entities = {unit(40,queued.owner,"KnightHero",14500,3500,1700),
                           unit(41,1-queued.owner,"HogRider",3500,16400,2700)};
        queued.hand_slots[1] = true;
        auto& cannon = queued.placements[1].emplace();
        cannon.visible_card_id = cannon.effective_card_id = Cannon.id;
        cannon.effective_cost = 3.;
        cannon.bitmap.fill(0);
        for (int y = 0; y < 15; ++y)
            for (int x = 0; x < cr::columns; ++x) {
                const int bit = queued.own_row(y)*cr::columns+x;
                cannon.bitmap[bit/8] |= 1 << (bit%8);
            }
        const auto guard = protect();
        const auto* play = std::get_if<cr::Play>(&guard);
        assert(play && play->slot == 1 && play->cell[0] < 9);
        queued.pending_actions[0].expected_execution_tick = queued.tick+1;
        queued.pending_actions[0].requested_tick = queued.tick-20;
        assert(hold());
    }
    return cr::wait();
}
'''


@unittest.skipUnless(anchors.DOCKER or shutil.which("g++"), "requires g++ or CR_TEST_DOCKER=1")
class S1MasterSearchTests(unittest.TestCase):
    def test_exchange_and_economy(self):
        self.run_probe(EXCHANGE_PROBE)

    def test_contact_mechanics_and_projectile_spread(self):
        self.run_probe(CONTACT_PROBE)

    def test_available_continuation_changes_after_first_play(self):
        self.run_probe(PROBE)

    def test_paid_orders_do_not_hide_urgent_hero_and_card_defenses(self):
        self.run_probe(QUEUE_PROBE)

    def run_probe(self, program):
        with tempfile.TemporaryDirectory() as folder:
            package = Path(folder) / "probe"
            package.mkdir()
            for header in PACKAGE.glob("*.hpp"):
                shutil.copyfile(header, package / header.name)
            (package / "bot.cpp").write_text(program)
            binary = Path(folder) / "bot"
            command = [sys.executable, "workspace/cpp/build.py", str(package), "--output", str(binary)]
            if not anchors.DOCKER:
                command.append("--local")
            result = subprocess.run(command, cwd=anchors.ROOT, timeout=60, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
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
