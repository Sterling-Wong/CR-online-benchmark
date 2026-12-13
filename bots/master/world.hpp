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

// Current margin, unopposed trend, access to another attack and cost of being wrong.
struct ValueHead {
    int target, flank;
    double margin, trend, danger, opportunity, risk, reserve, deadline;
    const Card* win_card = nullptr;
    double access = 100.;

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
