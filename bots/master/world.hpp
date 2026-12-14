// A single public observation and the rotation estimates carried across frames.
#pragma once
#include "requests.hpp"

namespace strategy {
using namespace cr::cards;
using plans::Option;
using plans::Intent;
using plans::Timer;

struct World {
    const cr::Observation& obs;
    const s1::Ledger& enemy;
    s1::Board board;
    contact::Field field;
    plans::Race race;
    plans::Rotation hand, opponent;
    int lead = 0;
    double remaining;

    World(const cr::Observation& o, const s1::Ledger& ledger, const contact::History& history)
        : obs(o), enemy(ledger), board(o), field(contact::observe(o, history)),
          race(o, ledger), hand(plans::Rotation::ours(race)), opponent(plans::Rotation::theirs(race)),
          remaining(o.remaining_ms.value_or(180000) * .001) {
        for (const auto& p : o.players)
            lead += p.owner == o.owner ? p.crowns : -p.crowns;
    }

    static double health(const cr::Tower* t) { return t ? t->hitpoints.value_or(4858) : 7728.; }
    int weakest(bool own) const {
        auto hp = [&](int side) { return health(own ? board.lanes[side].own : board.lanes[side].enemy); };
        return hp(1) < hp(0);
    }
};

// Find a race we can start before a known answer returns or the opponent
// refills. Surviving defenders still count against attacking their lane.
struct Window {
    const Card* card = nullptr;
    int lane = 0;
    double edge = 0.;
};

inline Window initiative(const World& w) {
    Window best;
    if (w.lead > 0 && w.remaining < 20.) return best;
    const auto& wave = w.enemy.assault;
    const auto* answer = find(wave.answer);
    const bool committed = answer && wave.active(w.obs.tick) && w.enemy.out_of_cycle(answer->id);
    const double refill = s1::beam::regen(w.board);
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& mask = w.obs.placements[slot];
        if (!mask || !w.obs.hand_slots[slot]) continue;
        const auto* c = find(mask->effective_card_id.value_or(mask->visible_card_id.value_or(0)));
        if (!c || !(plans::runner(*c) || s1::siege(c->id) ||
                    (c->kind == Kind::troop && plans::detail::runner(*c,c->stats)))) continue;
        const double cost = mask->effective_cost.value_or(c->base_cost);
        if (cost > w.race.bank) continue;
        const double free = w.race.bank - cost + w.race.clock.earn(2.);
        const auto replies = s1::initiative::answers(w.enemy,*c,c->stats,{3.5,14.5},refill,1.25);
        double earliest = 5.;
        for (const auto& r : replies)
            if (r.card) earliest = std::min(earliest,r.delay);
        for (int lane : {0,1}) {
            const auto& l = w.board.lanes[lane];
            if (!l.enemy || l.enemy->tower_kind == "king" || (c->id == Graveyard.id && l.support < 1.)) continue;
            const double switch_bonus = committed && lane != wave.side ? 1.4 : 0.;
            const double backup = std::min(2.,l.support);
            const double delay = std::clamp(earliest-1.25,0.,2.5);
            const double spare = std::clamp(free - w.enemy.upper,-2.,2.);
            const double edge = switch_bonus + backup + delay + .55*spare
                              - .65*l.attack - s1::Board::residual(l);
            if (edge < 1. || free < 1.5) continue;
            const double focus = std::clamp((4858.-World::health(l.enemy))/2400.,0.,1.5);
            if (edge+focus > best.edge) best = {c,lane,edge+focus};
        }
    }
    return best;
}

// Current margin, unopposed trend, access to another attack and cost of being wrong.
struct ValueHead {
    int target, flank;
    double margin, trend, danger, opportunity, risk, reserve, deadline;
    const Card* win_card = nullptr;
    double access = 100.;
    Window window;

    ValueHead(const World& w, const contact::Result& idle) {
        const auto& lanes = w.board.lanes;
        margin = 4858. * w.lead + World::health(lanes[w.weakest(true)].own)
                                    - World::health(lanes[w.weakest(false)].enemy);
        trend = idle.progress[0] - idle.progress[1] + 175. * (idle.survivors[1] - idle.survivors[0]);
        auto exposure = [&](int i) {
            const auto& l = lanes[i];
            return s1::Board::residual(l) + (l.threat ? 1. + 1200. / std::max(400., World::health(l.own)) : 0.)
                   + .22 * l.attack;
        };
        flank = exposure(1) > exposure(0);
        danger = exposure(flank);
        deadline = std::min(idle.first[1], s1::finish::opposing_finish(w.obs, w.enemy));
        target = w.board.focus;
        if (w.obs.phase == "overtime" || w.remaining < 18.) target = w.weakest(false);
        if (deadline > 6. && danger < 1.5) {
            window = initiative(w);
            if (window.card) target = window.lane;
        }
        const auto& goal = lanes[target];
        opportunity = goal.support - .5 * goal.attack + .5 * (w.race.bank - w.enemy.estimate());
        for (auto id : w.obs.own_player().deck) {
            const auto* c = find(id);
            if (!c || (!plans::runner(*c) && c->ranked_crown_damage < World::health(goal.enemy))) continue;
            const double time = w.hand.ready(c);
            if (time < access) { access = time; win_card = c; }
        }
        const bool race = w.obs.phase == "overtime" || w.remaining < 25.;
        risk = std::clamp(.42 - (margin + .35 * trend) / (race ? 4400. : 9500.), .12, .84);
        reserve = w.race.threat && w.opponent.contains(w.race.threat) && w.race.their_order < 2.
            ? std::min(4., double(w.race.threat->base_cost)) : std::min(3., w.enemy.estimate());
        if (w.lead < 0 && w.remaining < 12.) reserve = 0.;
    }

    // All continuations are measured at the same horizon. A terminal crown
    // supersedes surviving material, retained elixir and future cycle access.
    double future(const contact::Result& r, double paid, double counter) const {
        if (r.won) return r.won * (22000. - r.end * 350.);
        return contact::utility(r, 0., true) + 195. * (counter - paid)
            + (risk - .5) * (.35 * r.progress[0] + .55 * r.progress[1]);
    }
};

struct Plan {
    Task task = Task::cycle;
    int lane = 0, due = 0, expires = 0, lead = 0, seen = 0;
    cr::Id next = 0;
    double cost = 0.;
    bool live(const World& w, const ValueHead& v) const {
        if (!next || w.obs.tick > expires || lead != w.lead) return false;
        if (v.deadline < 3. && task != Task::defend) return false;
        if (w.enemy.plays != seen && (v.danger > 1. || w.board.lanes[lane].attack > 1.)) return false;
        if (task == Task::counter && w.board.lanes[lane].support < .25) return false;
        return true;
    }
};

// The two orders share a first move. Never use a predicted defender as
// evidence: only a new public play of that card selects the second branch.
struct Contingency {
    Plan open{}, blocked{};
    cr::Id guard = 0;
    int reveal = 0, seen = 0;

    Plan observe(const World& w, const ValueHead& v) {
        if (guard) {
            auto it = w.enemy.seen.find(guard);
            if (it != w.enemy.seen.end() && it->second > seen && w.enemy.plays == seen + 1) {
                open = blocked;
                open.seen = w.enemy.plays;
                guard = 0;
            } else if (w.enemy.plays != seen || v.deadline < 3. ||
                       (open.next ? open.lead : blocked.lead) != w.lead) {
                *this = {};
            } else if (w.obs.tick < reveal) {
                return {};
            } else {
                guard = 0;
            }
        }
        if (!open.live(w,v)) open = {};
        return open;
    }
};
} // namespace strategy
