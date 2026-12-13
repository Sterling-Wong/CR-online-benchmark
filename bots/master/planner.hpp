#pragma once
#include "rotation.hpp"

namespace strategy {
struct Play {
    Tile tile;
    Point p{};
    int slot = -1;
    double at = 0.;
    bool own = false;
    explicit operator bool() const { return bool(tile); }
    void add(contact::Field& f) const {
        if (tile.spell())
            f.committed.push_back({tile.card, p, at, own});
        else
            contact::deploy(f, *tile.card, *tile.stats, p, tile.cost, own, at);
    }
};

struct Branch {
    Pack us, foe;
    std::array<Play, 4> orders{};
    int n = 0;
    void put(const Clock& time, Play a) {
        if (!a)
            return;
        orders[n++] = a;
        (a.own ? us : foe).spend(time, a.slot, a.at, a.tile);
    }
};

inline double match(const Tile& answer, const Tile& attack) {
    if (!answer || !attack || answer.direct() || answer.stats->buildings_only.value_or(false))
        return 0.;
    const bool air = attack.stats->flying.value_or(false);
    const bool rush = attack.stats->buildings_only.value_or(false) && !attack.direct();
    const bool many = attack.stats->count.value_or(1) >= 3 ||
                      (attack.direct() && attack.card->id != Miner.id);
    if (answer.spell()) {
        if (air && !answer.stats->targets_air.value_or(false))
            return 0.;
        const double hit = expert::damage(answer.card->id, *answer.stats);
        if (hit <= 0.)
            return 0.;
        return hit * (many ? 2. : .45) / (answer.cost + .5);
    }
    double pull = answer.pull() && rush ? 1100. : 0.;
    if (air && !answer.stats->targets_air.value_or(false))
        return pull / (answer.cost + .5);
    double rate = answer.dps();
    if (many && answer.stats->splash.value_or(false))
        rate *= 1.8;
    if (attack.stats->splash.value_or(false) && answer.stats->count.value_or(1) > 1)
        rate /= answer.stats->count.value_or(1);
    const double life = answer.stats->ranked_hitpoints.value_or(0);
    return (rate + pull + (rush ? 0. : .15 * std::min(life, 2600.))) / (answer.cost + .5);
}

// A revealed counter that is still in the queue cannot be deployed
// simply by regenerating its face cost. Price the intervening plays.
inline double window(const Pack& lead, const Pack& defense, double cash, double opposing) {
    double best = 0.;
    for (auto a : lead.hand) {
        if (!a || !a.runner() || a.cost > cash + 2.)
            continue;
        double total = 8., quality = 0.;
        auto consider = [&](Tile d) {
            double strength = match(d, a);
            if (strength < 95.)
                return;
            total = std::min(total, defense.recover(d.card->id));
            quality = std::max(quality, strength);
        };
        for (auto d : defense.hand)
            consider(d);
        for (auto d : defense.queue)
            consider(d);
        // No specific answer observed is weaker evidence than seeing
        // one spent. Do not assume that an unknown slot is useless.
        if (quality == 0.)
            continue;
        int unknown = std::ranges::count_if(defense.hand, [](Tile d) { return !d; });
        double gap = std::max(0., total - opposing) - std::max(0., a.cost - cash);
        best = std::max(best, std::min(4., gap) / (1. + unknown));
    }
    return best;
}

struct Planner {
    using Time = std::chrono::steady_clock;
    const cr::Observation& obs;
    const contact::Field& field;
    Clock time;
    Time::time_point deadline;
    int steps;
    bool expired = false;
    Play advance{}; // Already on board. Never added to a simulated hand or field.
    static double row(double y, bool own) { return own ? y : 32. - y; }

    Point goal(bool own, bool right) const {
        Point king{9., row(29., own)};
        for (const auto& t : field)
            if (t.tower && t.own != own) {
                if (t.king)
                    king = t.p;
                else if ((t.p.x > 9.) == right)
                    return t.p;
            }
        return king;
    }
    Point launch(Tile a, bool own, bool right) const {
        if (a.direct()) {
            auto g = goal(own, right);
            return {std::floor(g.x) + (right ? 1.5 : -.5), std::floor(g.y) + .5};
        }
        double x = a.card->id == HogRider.id ? 1.5 : 3.5;
        return {right ? 18. - x : x, row(14.5, own)};
    }

    // A defensive response is selected from the responder's current
    // rotation. Its coordinates are approximate until the mask is public.
    Play guard(const Branch& b, const Play& push) const {
        if (!push || push.tile.spell())
            return {};
        bool own = !push.own;
        const auto& pack = own ? b.us : b.foe;
        const bool right = push.p.x > 9.;
        const double y = row(push.p.y, own);
        const double speed = push.tile.stats->move_speed.value_or(60) / 50.;
        double visible = std::max(0., push.at + 1.25);
        if (!push.tile.direct() && speed > .01)
            visible = std::max(visible, push.at + (y - 18.) / speed);
        double best = 0.;
        Play chosen;
        auto offer = [&](Tile a, int i) {
            double strength = match(a, push.tile);
            if (strength <= 0.)
                return;
            double at = pack.ready(time, a.cost, visible);
            if (at > visible + 2.5 || at > steps * .2 - 2.)
                return;
            strength /= 1. + .65 * (at - visible);
            if (strength <= best)
                return;
            double x = push.p.x;
            double z = push.tile.direct() ? y : std::clamp(y - speed * (at - push.at), 8.5, 13.5);
            if (a.pull()) {
                x = right ? 10.5 : 7.5;
                z = 10.5;
            } else if (a.spell()) {
                if (expert::rolling(a.card->id))
                    z -= 2.;
            } else if (a.stats->range.value_or(0) >= 3500) {
                z -= 2.;
                x += right ? -2. : 2.;
            } else if (push.tile.direct()) {
                z += 1.;
            }
            Point p{std::floor(std::clamp(x, 0., 17.)) + .5,
                    row(std::floor(std::clamp(z, .5, 14.5)) + .5, own)};
            best = strength;
            chosen = {a, p, i, at, own};
        };
        for (int i = 0; i < 4; ++i)
            offer(pack.hand[i], i);
        if (!own && !chosen) {
            for (int i = 0; i < 4; ++i) {
                if (pack.hand[i])
                    continue;
                const bool air = push.tile.stats->flying.value_or(false);
                const auto guards = air ? std::array{Minions.id, Musketeer.id}
                                        : std::array{Knight.id, Valkyrie.id};
                for (auto id : guards) {
                    if (pack.recover(id) < 100.)
                        continue;
                    offer(Tile::basic(id), i);
                    break;
                }
                break;
            }
        }
        return chosen;
    }

    Play raid(const Branch& b, bool own, double earliest, bool right) const {
        const auto& pack = own ? b.us : b.foe;
        Play chosen;
        double high = 0.;
        for (int i = 0; i < 4; ++i) {
            auto a = pack.hand[i];
            if (!a || !a.runner())
                continue;
            double at = pack.ready(time, a.cost, earliest);
            if (at > earliest + 3.5)
                continue;
            double arrival = a.direct() ? 3.5 : 2. + 8. / std::max(.6, a.stats->move_speed.value_or(60)/50.);
            if (at + arrival > steps * .2)
                continue;
            double rank = (a.direct() ? 400. : a.dps()) / (a.cost + 1.) / (1. + at - earliest);
            if (rank > high) {
                high = rank;
                chosen = {a, launch(a, own, right), i, at, own};
            }
        }
        return chosen;
    }

    double leaf(const Branch& b) {
        if (Time::now() >= deadline) {
            expired = true;
            return 0.;
        }
        auto f = field;
        for (int i = 0; i < b.n; ++i)
            b.orders[i].add(f);
        auto r = contact::project(std::move(f), obs, steps);
        // Preserve terminal precedence without treating a long,
        // unopposed projection as a certain win.
        double lead = 0.;
        for (const auto& p : obs.players)
            lead += (p.owner == obs.owner ? 1. : -1.) * p.crowns;
        const double diff = r.destroyed[0] - r.destroyed[1];
        const double focus = std::min(2600., r.nearest[1]) - std::min(2600., r.nearest[0]);
        const double race = std::clamp(lead + diff, -1., 1.) - std::clamp(lead, -1., 1.);
        double result = 1600. * diff + 1100. * race + .5 * focus +
                        r.progress[0] - r.progress[1] + .25 * (r.early[0] - r.early[1]);
        if (r.won) {
            const double certainty = 1. / (1. + .033 * std::pow(std::max(0., r.end - 3.), 2));
            result += r.won * (4200. + 19000. * certainty);
        }
        // After a projected terminal there is no remaining resource
        // advantage, nor any debit for scheduled but unreachable orders.
        if (r.won || r.end < b.us.last || r.end < b.foe.last)
            return result;
        const double us = b.us.funds(time, r.end), them = b.foe.funds(time, r.end);
        const double options = window(b.us, b.foe, us, them) - window(b.foe, b.us, them, us);
        const double material = r.survivors[1] - r.survivors[0];
        const double position = r.pressure[1] - r.pressure[0];
        const double reserve = (b.us.integral(time, r.end) - b.foe.integral(time, r.end)) /
                               std::max(1., r.end);
        return result + 120. * (us - them + reserve) + 185. * material + 55. * position + 125. * options;
    }

    double continuation(const Branch& base, Play lead, Play response) {
        Branch b = base;
        b.put(time, response);
        double best = leaf(b);
        if (expired)
            return 0.;
        // The second play is chosen AFTER the opponent's response
        // is public. A new attack can still draw their next defender.
        const double start = response ? response.at + 1.25 : 2.;
        auto consider = [&](Play follow, bool attack) {
            if (!follow || expired)
                return;
            auto next = b;
            next.put(time, follow);
            double value = leaf(next);
            if (attack && !expired) {
                if (auto reply = guard(next, follow)) {
                    next.put(time, reply);
                    value += .8 * std::min(0., leaf(next) - value);
                }
            }
            if (!expired)
                best = std::max(best, value);
        };
        if (response && response.tile.runner())
            consider(guard(b, response), false);
        bool right = lead && lead.p.x > 9.;
        for (bool lane : {right, !right})
            consider(raid(b, true, start, lane), true);
        if (response && !response.tile.runner() && lead) {
            for (int i = 0; i < 4; ++i) {
                auto a = b.us.hand[i];
                if (!a || !a.spell() || expert::damage(a.card->id, *a.stats) <= 0.)
                    continue;
                double at = b.us.ready(time, a.cost, start);
                if (at > start + 1.75 || at + 1. >= steps * .2)
                    continue;
                auto p = response.p;
                if (expert::rolling(a.card->id)) {
                    p.y = std::min(14.5, p.y - 2.);
                    if (response.p.y - p.y > (a.card->id == Log.id ? 10.7 : 5.1))
                        continue;
                }
                consider({a, p, i, at, true}, false);
            }
        }
        return best;
    }

    double plan(Branch b, Play lead) {
        b.put(time, lead);
        const double pass = continuation(b, lead, {});
        if (expired)
            return 0.;
        double worst = pass;
        // The enemy can respond to an existing push even if we pass
        // or send a distraction on the other lane.
        auto defend = [&](const Branch& state, Play threat) {
            if (auto reply = guard(state, threat))
                worst = std::min(worst, continuation(state, lead, reply));
        };
        if (advance)
            defend(b, advance);
        if (lead && !expired)
            defend(b, lead);
        // A few observed rotations return a card after three plays.
        // Stress the plan against that possibility without treating the
        // early draw as certain or allowing it in the normal branch.
        if (lead && !expired && b.foe.queue[0] && match(b.foe.queue[0], lead.tile) > 95.) {
            auto early = b;
            auto& hand = early.foe.hand;
            auto least = std::ranges::min_element(hand, {}, [&](Tile a) { return match(a, lead.tile); });
            std::swap(*least, early.foe.queue[0]);
            double regular = worst;
            defend(early, lead);
            worst = regular + .1 * (worst - regular);
        }
        // Compare waiting and spending against the same two attacks.
        for (bool right : {false, true}) {
            auto pressure = raid(b, false, .5, right);
            if (pressure && !expired)
                worst = std::min(worst, continuation(b, lead, pressure));
        }
        return .25 * pass + .75 * worst;
    }
};
} // namespace strategy
