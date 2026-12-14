#pragma once
#include "beam.hpp"
#include "exchange.hpp"

namespace s1::initiative {
using contact::Point;

struct Belief {
    double enemy_elixir;
    int enemy_plays;
    const std::map<cr::Id, int>& last_seen;
};

struct Reply {
    const Card* card = nullptr;
    Point at{};
    double delay = 0., priority = 0.;

    void add(contact::Field& f) const {
        if (card->kind == Kind::spell)
            f.committed.push_back({card, at, delay, false});
        else
            contact::deploy(f, *card, card->stats, at, card->base_cost, false, delay);
    }
};

// A reply can be chosen only after the attack is revealed. Competing
// responses must individually fit the opponent's bank at issue time.
inline std::array<Reply, 3> answers(const Ledger& m, const Card& attack, const Stats& stats,
                                     Point p, double refill, double reveal) {
    std::array<Reply, 3> result{};
    const bool air = stats.flying.value_or(false);
    const bool direct = remote(attack.id);
    const bool rush = stats.buildings_only.value_or(false) && !direct;
    const bool many = stats.count.value_or(1) >= 2 || (direct && attack.id != Miner.id);
    const bool right = p.x >= 9.;
    const double x = lane_x(right);
    auto consider = [&](const Card& c, bool known) {
        const auto& s = c.stats;
        if (remote(c.id) || c.id == Mirror.id || c.id == ElixirCollector.id ||
            s.buildings_only.value_or(false))
            return;
        const double cost = c.base_cost;
        const double start = std::max(reveal, .25 * std::ceil(4. * (cost - m.upper) / refill));
        if (start > reveal + 2.5)
            return;
        const bool pull = rush && c.kind == Kind::building;
        const bool spell = c.kind == Kind::spell;
        if (air && !pull && !s.targets_air.value_or(false))
            return;
        double value = 0.;
        Point q{x, rush ? 21.5 : 18.5};
        if (spell) {
            double hit = expert::damage(c.id, s);
            if (hit <= 0. || (!many && hit < 300.))
                return;
            value = hit * (many ? 2. : .45);
            q.y = direct ? 25.5 : 20.5;
            if (expert::rolling(c.id))
                q.y += 3.;
        } else {
            const int count = std::clamp(s.count.value_or(1), 1, 6);
            const double rate = air && !s.targets_air.value_or(false) ? 0. : hit_rate(s);
            value = rate * (stats.splash.value_or(false) ? 1 : count);
            if (many && s.splash.value_or(false))
                value *= 1.8;
            if (pull) {
                value += 1100.;
                q = {right ? 10.5 : 7.5, 21.5};
            } else if (direct)
                q = {p.x, std::clamp(p.y - 1., 20.5, 28.5)};
            else if (s.range.value_or(0) >= 3500)
                q = {right ? 12.5 : 5.5, 23.5};
            if (!rush)
                value += .15 * std::min(2600, s.ranked_hitpoints.value_or(0));
        }
        const double priority = value / ((cost + .5) * (1. + start - reveal));
        auto& slot = result[known ? int(spell) : 2];
        if (priority > slot.priority)
            slot = {&c, q, start, priority};
    };
    for (auto [id, last] : m.seen)
        if (m.plays - last >= 4)
            if (const auto* c = find(id))
                consider(*c, true);
    if (m.seen.size() < 8) {
        // Unknown slots model a role, never an observed card.
        const auto& proxy = air ? Musketeer : many ? Valkyrie : rush ? Cannon : Knight;
        if (!m.seen.contains(proxy.id))
            consider(proxy, false);
    }
    return result;
}

// A quick spell issued on sight can miss every Goblin. Schedule its
// first pulse after landing, using the same clock for wait and attack.
inline void meet_drop(Reply& reply, const contact::Drop& drop) {
    if (!reply.card || !drop.card)
        return;
    // The card name precedes the public landing event. A defender
    // casting into the flight can cover the tower on that flank, but
    // only a later cast can aim at the exact offset behind the tower.
    const bool blind = drop.card->id == GoblinBarrel.id &&
                       std::max(reply.delay,drop.reveal) < drop.landing;
    reply.at = blind ? Point{lane_x(drop.center.x >= 9.),25.5} : drop.center;
    const auto id = reply.card->id;
    if (expert::rolling(id))
        reply.at.y = std::min(31.5, reply.at.y + 3.);
    const double distance = std::sqrt(reply.at.gap2({9., 29.}));
    const double travel = expert::rolling(id) ? 1.3 : id == Arrows.id ? 1. + distance / 22. :
                    id == Fireball.id ? 1. + distance / 12. :
                    id == Snowball.id ? 1. + distance / 16. :
                    id == Poison.id ? 2.5 : id == Earthquake.id ? 2. : 1.25;
    const double ready = .25 * std::ceil(4. * (drop.landing + .2 - travel));
    reply.delay = std::max({reply.delay, drop.reveal, ready});
}

} // namespace s1::initiative
