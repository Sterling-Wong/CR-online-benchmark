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

struct Estimate {
    double value;
    double pressure;
};

// Ignore unaffordable future orders. A surviving defender offsets the
// price they pay to stop us. At most one opposing order enters a branch.
inline Estimate assess(const Board& board, const Ledger& ledger, const contact::Field& initial,
                       const Candidate* play, const contact::Result& idle) {
    const auto& obs = board.obs;
    const double rate = beam::regen(board);
    const double bank = obs.effective_elixir.value_or(0.);
    const double cost = play ? play->cost : 0.;
    auto line = initial;
    Point p{};
    if (play) {
        p = {play->point.x, play->point.y};
        contact::deploy(line, *play->card, *play->stats, p, cost, true, 0.);
    }
    const auto open = play ? contact::project(line, obs, 41) : idle;
    auto evaluate = [&](const contact::Result& r, double fee) {
        // Pay for the time a reserve is unavailable while the attack develops.
        const double expense = 210. * (cost - fee) +
            180. * (std::max(0., 3. - bank + cost - 2. * rate) - std::max(0., 3. - bank - 2. * rate));
        return contact::utility(r, ledger.estimate(), true) - expense;
    };
    Estimate result{evaluate(open, 0.), open.loss[0]};
    if (open.priority < 100. || open.won < 0)
        return result;
    auto stop = [&](const auto& reply) {
        auto field = line;
        reply.add(field);
        const auto after = contact::project(field, obs, 41);
        result.value = std::min(result.value, evaluate(after, reply.card->base_cost));
        const double remaining = after.survivors[0] - open.survivors[0];
        const double paid = std::max(0., reply.card->base_cost - remaining);
        result.pressure = std::min(result.pressure, after.loss[0] + 175. * paid);
    };
    if (play && play->point.y >= 13.) {
        auto replies = answers(ledger, *play->card, *play->stats, p, rate, 1.25);
        if (replies[0].card || replies[1].card) {
            for (int i : {0, 1})
                if (replies[i].card)
                    stop(replies[i]);
            // The fewer unknown slots, the less weight a hypothetical
            // additional answer receives relative to demonstrated options.
            if (replies[2].card) {
                const auto known = result;
                stop(replies[2]);
                const double weight = std::min(1., (8. - ledger.seen.size()) / 4.);
                result.value = std::lerp(known.value, result.value, weight);
                result.pressure = std::lerp(known.pressure, result.pressure, weight);
            }
            return result;
        }
    }
    const Belief memory{ledger.estimate(), ledger.plays, ledger.seen};
    if (auto reply = contact::intercept(line, open, memory, rate))
        stop(*reply);
    return result;
}

inline bool attacker(const Candidate& c) {
    if (!c.card || !c.stats || c.point.y < 13.)
        return false;
    if (remote(c.card->id))
        return c.card->id != Graveyard.id;
    return c.card->kind == Kind::troop && c.cost <= 6. && c.card->id != IceGolemite.id &&
           (c.stats->buildings_only.value_or(false) || c.card->id == Prince.id || c.card->id == Assassin.id);
}

inline cr::Action choose(const Board& board, const Ledger& ledger, const contact::History& history,
                         const std::vector<Candidate>& actions, cr::Action prior, forecast::Deadline deadline) {
    const auto& obs = board.obs;
    if (beam::regen(board) <= 0. || obs.remaining_ms.value_or(0) < 9000 || obs.entities.size() > 15 ||
        forecast::vulnerable_tower(board, ledger) ||
        !std::ranges::any_of(actions, attacker) || forecast::Clock::now() >= deadline)
        return prior;
    const Candidate* incumbent = nullptr;
    if (!std::holds_alternative<cr::Wait>(prior)) {
        const auto it = std::ranges::find_if(actions, [&](const auto& a) { return beam::equals(a.action, prior); });
        if (it == actions.end() || !it->card || it->card->kind == Kind::building || it->spell_damage > 0.)
            return prior;
        incumbent = &*it;
    }
    const auto field = contact::observe(obs, history);
    const auto idle = contact::project(field, obs, 41);
    if (idle.won || idle.loss[1] > 250. || idle.exposed > 0.)
        return prior;
    const auto hold = assess(board, ledger, field, nullptr, idle);
    if (forecast::Clock::now() >= deadline)
        return prior;
    const auto base = incumbent ? assess(board, ledger, field, incumbent, idle) : hold;
    // Price the option of using a live runner immediately, before an
    // affordable guard or a counter on the unprotected lane returns.
    const double liquid = obs.effective_elixir.value_or(0.) + 2. * beam::regen(board);
    const double reserve = std::min(3., ledger.estimate());
    double best = std::max(base.value + 160., hold.value + 100.);
    auto choice = prior;
    for (const auto& a : actions) {
        if (!attacker(a) || &a == incumbent)
            continue;
        if (liquid < a.cost + reserve && (!incumbent || a.cost > incumbent->cost))
            continue;
        if (forecast::Clock::now() >= deadline)
            break;
        auto outcome = assess(board, ledger, field, &a, idle);
        if (outcome.pressure >= hold.pressure + 450. && outcome.value > best) {
            choice = a.action;
            best = outcome.value;
        }
    }
    return choice;
}
} // namespace s1::initiative
