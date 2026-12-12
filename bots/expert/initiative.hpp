#pragma once
#include "exchange.hpp"

namespace contact {
// What could still stop a fresh attack if we committed these hand slots?
// Reuse the defensive forecasts across all first/second play combinations.
struct Insurance {
    double damage = 0.;
    double price[4]{}, saved[4]{};
    double available = 0.;

    double liability(int first, int second, double paid) const {
        double cover = 0.;
        for (int i = 0; i < cr::hand_size; ++i)
            if (i != first && i != second && price[i] + paid <= available)
                cover = std::max(cover, saved[i]);
        return std::max(0., damage - cover);
    }
};

template <class Memory> Insurance insurance(const cr::Observation& o, const Field& f, const Memory& m) {
    Insurance risk;
    const Card* core = nullptr;
    double priority = 0.;
    for (const auto& [id, last] : m.last_seen) {
        auto* c = find(id);
        if (!c || m.enemy_plays - last < 4 || c->base_cost > m.enemy_elixir + .65 || c->kind != Kind::troop ||
            !c->stats.buildings_only.value_or(false))
            continue;
        auto& s = c->stats;
        double value = s.move_speed.value_or(60) * s.ranked_damage.value_or(0) * s.count.value_or(1);
        if (value > priority) {
            core = c;
            priority = value;
        }
    }
    // Until all cards are public, a fast building seeker is one possible
    // stress case. Its identity is never recorded in the opponent history.
    if (!core && !m.last_seen.contains(HogRider.id) && m.last_seen.size() < 8 && m.enemy_elixir >= 4.)
        core = &HogRider;
    if (!core)
        return risk;
    const Piece* weakest = nullptr;
    Field home;
    for (auto& a : f) {
        if (a.tower || (a.own && a.building))
            home.push_back(a);
        if (a.own && a.tower && !a.king && (!weakest || a.hp < weakest->hp))
            weakest = &a;
    }
    if (!weakest)
        return risk;
    const bool left = weakest->p.x < 9.;
    const double x = left ? 3.5 : 14.5;
    deploy(home, *core, core->stats, {x, 17.5}, core->base_cost, false, 0.);
    const auto idle = project(home, o, 43);
    risk.damage = idle.loss[1];
    risk.available = o.effective_elixir.value_or(0.) + o.elixir_multiplier.value_or(1.) * .5;
    if (risk.damage < 300.)
        return risk;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i])
            continue;
        auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* c = find(id);
        if (!c || c->kind == Kind::spell || id == Miner.id || id == GoblinDrill.id)
            continue;
        auto* s = find_stats(id, p->form_code.value_or(0));
        if (!s)
            s = &c->stats;
        bool pull = c->kind == Kind::building;
        if (!pull && (s->buildings_only.value_or(false) ||
                      (core->stats.flying.value_or(false) && !s->targets_air.value_or(false))))
            continue;
        risk.price[i] = p->effective_cost.value_or(c->base_cost);
        const int col = pull ? (left ? 7 : 10) : int(x),
                  row = pull ? 10 : (s->range.value_or(0) > 3000 ? 8 : 11);
        if (!o.is_legal_cell(i, col, o.own_row(row)))
            continue;
        auto line = home;
        deploy(line, *c, *s, {col + .5, row + .5}, risk.price[i], true, 1.25);
        auto guard = project(line, o, 43);
        risk.saved[i] = std::max(0., risk.damage - guard.loss[1] - 75. * risk.price[i]);
    }
    return risk;
}

// Compare one commitment and a timed follow-up before spending the lead
// card. Keep the second play conditional on a fresh public observation.
template <class Memory>
std::optional<cr::Action> initiative(const cr::Observation& o, const History& history, const Memory& m,
                                     assault::Plan& plan, bool right, int reserved, double reserve) {
    using Clock = std::chrono::steady_clock;
    auto deadline = Clock::now() + std::chrono::milliseconds(5);
    const double cash = o.effective_elixir.value_or(0.);
    if (cash < 6. || o.remaining_ms.value_or(0) < 14000)
        return std::nullopt;
    auto f = observe(o, history);
    if (f.size() > 14)
        return std::nullopt;
    for (auto& a : f) {
        if (a.tower)
            continue;
        if ((a.own && a.p.y > 10.) || (!a.own && a.p.y < 19.))
            return std::nullopt;
    }
    auto actions = orders(o, f);
    // Put both lanes of each card in contention, keeping ties on the
    // strategic side selected from tower health and recent pressure.
    std::erase_if(actions, [&](const Order& a) {
        return a.slot == reserved || !a.forward() || a.card->kind == Kind::building ||
               a.card->id == Miner.id || a.cost + reserve > cash;
    });
    if (actions.size() < 2 ||
        std::ranges::all_of(actions, [&](const Order& a) { return a.slot == actions.front().slot; }))
        return std::nullopt;
    std::stable_sort(actions.begin(), actions.end(), [&](const Order& a, const Order& b) {
        return ((a.p.x > 9.) == right) > ((b.p.x > 9.) == right);
    });
    const auto risk = insurance(o, f, m);
    constexpr int horizon = 51;
    const auto idle = project(f, o, horizon);
    if (idle.loss[1] > 0. || idle.won)
        return std::nullopt;
    const double base = utility(idle, m.enemy_elixir);
    const auto risk0 = risk.liability(-1, -1, 0.);
    double best = 0.;
    std::optional<cr::Action> chosen;
    assault::Plan pending;
    auto evaluate = [&](const Order& first, const Order* second, int gap) {
        Field line = f;
        first.add(line);
        if (second)
            second->add(line, gap * .05);
        double cost = first.cost + (second ? second->cost : 0.);
        double exposed = risk.liability(first.slot, second ? second->slot : -1, cost) - risk0;
        double price = 235. * cost + .4 * exposed;
        auto value = [&](const Result& r) {
            if (r.won)
                return r.won * (17000. - 750. * r.end);
            return utility(r, m.enemy_elixir) - base;
        };
        const auto free = project(line, o, horizon);
        const double gain = value(free);
        if (gain - price <= best)
            return;
        double result = gain;
        const Order& attack = second && second->stats->buildings_only.value_or(false) ? *second : first;
        if (const auto* guard = reply(m, attack)) {
            bool pull = guard->kind == Kind::building;
            bool left = first.p.x < 9.;
            Point q{pull ? (left ? 7.5 : 10.5) : (left ? 3.5 : 14.5), pull ? 21.5 : 20.5};
            deploy(line, *guard, guard->stats, q, guard->base_cost, false, 1.25);
            const auto stopped = project(line, o, horizon);
            double net = value(stopped) + 195. * guard->base_cost;
            result += .8 * std::min(0., net - result);
        }
        double score = result - price;
        if (score <= best)
            return;
        best = score;
        chosen = cr::play(first.slot, first.cell[0], first.cell[1]);
        pending = {};
        if (second)
            pending = {o.tick, gap, first.slot, second->slot, second->card->id, second->cell};
    };
    for (auto& a : actions) {
        if (Clock::now() >= deadline)
            break;
        if (a.cost >= 2.)
            evaluate(a, nullptr, 0);
    }
    for (auto& a : actions) {
        if (a.card->kind != Kind::troop || a.stats->ranked_hitpoints.value_or(0) < 1250 ||
            a.stats->range.value_or(0) > 3000)
            continue;
        for (auto& b : actions) {
            if (Clock::now() >= deadline)
                break;
            if (a.slot == b.slot || a.cost + b.cost + reserve > cash || (a.p.x < 9.) != (b.p.x < 9.) ||
                b.card->id == IceGolemite.id || b.cost < 1.)
                continue;
            const bool remote = b.card->kind == Kind::spell;
            const double front = 225. / std::max(1, a.stats->move_speed.value_or(60));
            const double back = remote ? .6 : 225. / std::max(1, b.stats->move_speed.value_or(60));
            int gap = 5 * std::clamp(int(std::round(4. * (front - back + .4))), 1, 8);
            evaluate(a, &b, gap);
        }
    }
    if (chosen) {
        plan = pending;
        return chosen;
    }
    if (cash < 9. && risk.damage >= 750. && m.enemy_elixir + 1. >= cash)
        return cr::wait();
    return std::nullopt;
}
} // namespace contact
