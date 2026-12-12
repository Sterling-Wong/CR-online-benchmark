#pragma once
#include "contact.hpp"
#include <chrono>

namespace contact {
struct Order {
    int slot;
    cr::Cell cell;
    const Card* card;
    const Stats* stats;
    double cost;
    Point p;

    bool spell() const {
        return card->kind == Kind::spell && card->id != GoblinBarrel.id && card->id != Graveyard.id;
    }
    bool forward() const {
        return !spell() && p.y >= 13. && (card->kind != Kind::building || card->id == GoblinDrill.id);
    }
    void add(Field& f, double after = 0.) const {
        if (!spell())
            deploy(f, *card, *stats, p, cost, true, after);
    }
};

// A response is a hypothesis, never added to the observed card history.
// Prefer a known affordable pull against building seekers. Otherwise use
// the best available attacker or a generic guard while cards remain unseen.
template <class Memory> const Card* reply(const Memory& m, const Order& move) {
    const bool air = move.stats->flying.value_or(false);
    const bool rush = move.stats->buildings_only.value_or(false);
    const Card* best = nullptr;
    double score = 0.;
    for (auto [id, last] : m.last_seen) {
        const auto* c = find(id);
        if (!c || m.enemy_plays - last < 4 || c->base_cost > m.enemy_elixir + .6 || c->kind == Kind::spell ||
            c->id == GoblinDrill.id || c->id == Miner.id || c->stats.buildings_only.value_or(false))
            continue;
        bool pull = rush && c->kind == Kind::building;
        if (!pull && air && !c->stats.targets_air.value_or(false))
            continue;
        const auto& s = c->stats;
        double dps = s.ranked_damage.value_or(0) * std::min(4, s.count.value_or(1)) * 1000. /
                     std::max(400, s.hit_speed_ms.value_or(1400));
        double priority = (pull ? 3. : 0.) + std::min(3., dps / 180.) - .22 * c->base_cost;
        if (priority > score) {
            best = c;
            score = priority;
        }
    }
    if (!best && m.last_seen.size() < 8 && m.enemy_elixir >= 3.)
        return air ? &Minions : &Knight;
    return best;
}

inline std::vector<Order> orders(const cr::Observation& o, const Field& f) {
    std::vector<Order> choices;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i])
            continue;
        auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        auto* c = find(id);
        if (!c)
            continue;
        const double cost = p->effective_cost.value_or(c->base_cost);
        if (cost > o.effective_elixir.value_or(0.))
            continue;
        const auto* s = find_stats(id, p->form_code.value_or(0));
        if (!s)
            s = &c->stats;
        const auto cells = o.legal_cells(i);
        if (cells.empty())
            continue;
        const auto begin = choices.size();
        auto offer = [&](Point aim, double limit = 2.6) {
            auto dist = [&](cr::Cell cell) { return aim.gap2({cell[0] + .5, o.own_row(cell[1]) + .5}); };
            auto cell = *std::ranges::min_element(cells, {}, dist);
            if (dist(cell) > limit * limit || choices.size() >= begin + 10)
                return;
            for (auto j = begin; j < choices.size(); ++j)
                if (choices[j].cell == cell)
                    return;
            choices.push_back({i, cell, c, s, cost, {cell[0] + .5, o.own_row(cell[1]) + .5}});
        };
        if (id == GoblinBarrel.id || id == Miner.id || id == GoblinDrill.id || id == Graveyard.id) {
            for (auto& a : f)
                if (a.tower && !a.king && !a.own)
                    offer({a.p.x + (a.p.x < 9 ? -1. : 1.), a.p.y});
            continue;
        }
        bool spell = c->kind == Kind::spell;
        if (spell) {
            if (expert::damage(id, *s) <= 0. || id == Lightning.id)
                continue;
            if (auto aim = expert::spell_cast(o, i, *c, *s, cost))
                offer({aim->cell[0] + .5, o.own_row(aim->cell[1]) + .5});
        }
        for (const auto& b : f) {
            if (b.own || b.tower || b.p.y > 19.)
                continue;
            const bool left = b.p.x < 9;
            const double inner = left ? 1. : -1.;
            double y = std::clamp(b.p.y - b.speed, 5., 14.5);
            if (spell) {
                offer({b.p.x, expert::rolling(id) ? std::max(2., y - 3.) : y});
                offer(b.p);
            } else if (c->kind == Kind::building) {
                if (id == ElixirCollector.id)
                    continue;
                offer({9. - 1.5 * inner, 10.5});
                offer({9. - .5 * inner, 9.5});
                offer({b.p.x + 1.5 * inner, std::min(12.5, y)});
            } else if (!s->buildings_only.value_or(false) || id == IceGolemite.id) {
                if (b.air && !s->targets_air.value_or(false) && (b.structures || !b.vs_ground))
                    continue;
                const bool ranged = s->range.value_or(0) >= 3500;
                offer({b.p.x + inner * (ranged ? 2. : .5), std::max(3., y - (ranged ? 3.5 : 1.))});
                offer({9. - .5 * inner, 10.5});
                offer({b.p.x, y});
                offer({b.p.x + inner * 3., std::min(13.5, y + 1.)});
                if (ranged)
                    offer({b.p.x - 1.5 * inner, 6.5});
            }
        }
        if (!spell && (c->kind == Kind::troop || id == Xbow.id || id == Mortar.id)) {
            const double x = id == HogRider.id ? 1.5 : 3.5;
            offer({x, 14.5});
            offer({18. - x, 14.5});
        }
    }
    return choices;
}

// Use tower HP as the exchange unit. Uncommitted elixir buys a future
// defense, so measure surviving troops after the same horizon as waiting.
inline double utility(const Result& r, double enemy_budget) {
    if (r.won)
        return r.won * (30000. - 400. * r.end);
    double attack = r.towers[0] - r.loss[0];
    double defense = r.towers[1] - r.loss[1];
    // Later predictions assume no further plays and are less reliable.
    double confidence = std::clamp(1. - enemy_budget * .065, .42, 1.);
    return attack - defense + r.early[0] + confidence * (r.loss[0] - r.early[0]) - r.early[1] -
           .78 * (r.loss[1] - r.early[1]) + 175. * (r.survivors[1] - r.survivors[0]) +
           60. * (r.pressure[1] - r.pressure[0]);
}

template <class Memory>
std::optional<cr::Action> respond(const cr::Observation& o, const History& history, const Memory& m) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(6);
    const auto elixir = o.effective_elixir.value_or(0.);
    if (elixir < 1. || o.entities.empty())
        return std::nullopt;
    const auto f = observe(o, history);
    if (f.size() > 32)
        return std::nullopt;
    bool contact = false, support = false;
    for (auto& b : f) {
        if (b.tower)
            continue;
        if (b.own) {
            support |= b.p.y >= 15. && b.hp > 450;
            continue;
        }
        if (!b.building && (b.p.y <= 14.75 || (b.range >= 4. && b.p.y <= 17.5)))
            contact = true;
        for (auto& a : f)
            if (a.tower && a.own && b.damage > 0. && b.p.gap2(a.p) <= std::pow(b.reach(a), 2))
                contact = true;
    }
    if (!contact)
        return std::nullopt;
    // A rolling spell against a fresh swarm has value beyond the visible
    // bodies (e.g. more Graveyard spawns). Keep the dedicated spell model
    // for hands with no alternative troop or structure to compare.
    bool bodies = false;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i] || p->effective_cost.value_or(0.) > elixir)
            continue;
        auto* c = find(p->effective_card_id.value_or(p->visible_card_id.value_or(0)));
        if (c && c->kind != Kind::spell)
            bodies = true;
    }
    if (!bodies)
        return std::nullopt;
    constexpr int horizon = 40;
    const auto idle = project(f, o, horizon);
    double best = utility(idle, m.enemy_elixir);
    cr::Action chosen = cr::wait();
    const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
    auto budget = [&](double cost) {
        const double need = std::min(3., m.enemy_elixir);
        return 235. * cost +
               145. * (std::max(0., need - elixir + cost - 2. * refill) -
                       std::max(0., need - elixir - 2. * refill)) -
               260. * std::min(cost, std::max(0., elixir + 1.5 * refill - 10.));
    };
    auto choices = orders(o, f);
    // Evaluate low-cost answers first on crowded frames.
    std::stable_sort(choices.begin(), choices.end(),
                     [](const Order& a, const Order& b) { return a.cost < b.cost; });
    for (const auto& move : choices) {
        if (Clock::now() >= deadline)
            break;
        auto line = f;
        move.add(line);
        Cast cast = move.spell() ? Cast{move.card, move.p} : Cast{};
        auto played = project(line, o, horizon, cast);
        const bool far = move.forward() && !support && played.loss[1] >= idle.loss[1] &&
                         played.survivors[0] >= idle.survivors[0] - .1;
        double value = utility(played, m.enemy_elixir);
        if (move.forward() && (played.loss[0] > idle.loss[0] || far)) {
            if (auto guard = reply(m, move)) {
                bool building = guard->kind == Kind::building;
                Point q{move.p.x < 9 ? (building ? 7.5 : 4.5) : (building ? 10.5 : 13.5),
                        building ? 21.5 : 20.5};
                deploy(line, *guard, guard->stats, q, guard->base_cost, false, 1.5);
                auto stopped = project(line, o, horizon);
                const double answer = utility(stopped, m.enemy_elixir) + guard->base_cost * 200.;
                value += .65 * std::min(0., answer - value);
            }
        }
        value -= budget(move.cost);
        if (far && idle.loss[1] > 0. && !played.won)
            value -= .45 * std::min(2000., idle.loss[1]);
        if (value > best) {
            best = value;
            chosen = cr::play(move.slot, move.cell[0], move.cell[1]);
        }
    }
    return chosen;
}
} // namespace contact
