#pragma once
#include "exchange.hpp"
#include "assault.hpp"

namespace formation {
using namespace cr::cards;

// Plan a rendezvous just before the front unit enters princess range.
// Keep the second card optional. A new threat cancels the appointment.
struct Rendezvous {
    cr::Id lead = 0, support = 0, body = -1;
    int started = 0, col = 0;
    std::string_view name;
    double start_y = 0.;
    int last_y = 0, last_tick = -1;

    static bool carrier(const Stats& s) {
        return s.ranked_hitpoints.value_or(0) >= 3000 && s.range.value_or(0) < 3500 &&
               s.move_speed.value_or(60) <= 60;
    }
    static bool escort(const Stats& s) {
        return !s.buildings_only.value_or(false) && s.move_speed.value_or(0) &&
               (s.range.value_or(0) >= 3500 || s.flying.value_or(false) || s.count.value_or(1) >= 3);
    }
    static double speed(const Stats& s) { return .02 * std::max(35, s.move_speed.value_or(60)); }
    static double setup(const Card& c) { return c.id == Golem.id ? 4. : 2.; }
    static double arrival(const Stats& s, double row) { return (16.5 - row) / speed(s); }
    static double reserve(double enemy, double rate) {
        return std::max(0., std::min(3.5, enemy) - rate * 1.5);
    }
    std::optional<cr::Action> cancel() {
        lead = 0;
        return std::nullopt;
    }
    std::optional<cr::Action> follow(const cr::Observation& o, double enemy) {
        if (!lead)
            return std::nullopt;
        if (o.tick - started > 340 || !assault::safe(o, col > 9))
            return cancel();
        // No commitment until the first card actually becomes visible.
        const cr::Entity* front = nullptr;
        for (const auto& a : o.entities) {
            if (a.owner != o.owner || !a.position || a.entity_kind != "character")
                continue;
            if (body >= 0 ? a.entity_id != body
                          : (a.name != name || std::abs((*a.position)[0] * .001 - col - .5) > 2. ||
                             std::abs(o.own_y((*a.position)[1]) * .001 - start_y) > 2.))
                continue;
            front = &a;
            break;
        }
        if (!front)
            return body < 0 && o.tick - started <= 35 ? std::optional<cr::Action>(cr::wait()) : cancel();
        body = front->entity_id;
        const auto* a = find(lead);
        const auto* b = find(support);
        const int y = o.own_y((*front->position)[1]);
        if (!a || !b || y > 16000 || front->hitpoints.value_or(front->max_hitpoints.value_or(0)) < 800)
            return cancel();
        double travel = speed(a->stats);
        if (last_tick >= 0 && o.tick > last_tick && y > last_y + 50) {
            const double measured = .02 * (y - last_y) / (o.tick - last_tick);
            travel = .5 * (travel + std::clamp(measured, .5 * travel, 1.5 * travel));
        }
        last_tick = o.tick;
        last_y = y;
        double eta = (16.5 - y * .001) / travel;
        if (front->deployment_runtime)
            eta += front->deployment_runtime->remaining_native_ms.value_or(0) * .001;
        double cash = o.effective_elixir.value_or(0.);
        const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
        // Let the first body attract the tower, with the second close
        // enough to fire on a blocker. Use observed motion after a stall.
        bool screen = carrier(b->stats);
        double target = eta + (screen ? -1. : 1.4);
        double want = 16.5 - speed(b->stats) * (target - setup(*b));
        if (target < 1.5)
            return cancel();
        if (want < 8. && cash + refill < 10.)
            return cr::wait();
        if (cash < b->base_cost + reserve(enemy, refill) && cash + refill < 10.)
            return eta > 3. ? std::optional<cr::Action>(cr::wait()) : cancel();
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            auto pick = assault::option(o, slot);
            if (!pick || pick->card->id != support)
                continue;
            int row = std::clamp(int(want), 6, 14);
            for (int dy : {0, -1, 1}) {
                int r = row + dy;
                if (r > 14 || !o.is_legal_cell(slot, col, o.own_row(r)))
                    continue;
                lead = 0;
                return cr::play(slot, col, o.own_row(r));
            }
        }
        return cancel();
    }

    std::optional<cr::Action> start(const cr::Observation& o, bool right, double enemy) {
        const double cash = o.effective_elixir.value_or(0.);
        if (cash < 7. || o.phase != "normal" || o.remaining_ms.value_or(0) < 23000 ||
            !assault::safe(o, right))
            return std::nullopt;
        for (const auto& e : o.entities)
            if (e.entity_kind == "character" || (e.owner != o.owner && e.entity_kind == "building"))
                return std::nullopt;
        const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
        const int lane = right ? 14 : 3;
        double best = 0.;
        std::optional<cr::Action> result;
        for (int i = 0; i < cr::hand_size; ++i) {
            auto a = assault::option(o, i);
            if (!a || a->card->kind != Kind::troop || a->card->id == Miner.id ||
                cash - a->cost + 1.25 * refill < 2.)
                continue;
            for (int j = 0; j < cr::hand_size; ++j) {
                if (i == j)
                    continue;
                auto b = assault::option(o, j);
                if (!b || b->card->kind != Kind::troop || b->card->id == Miner.id)
                    continue;
                bool screen = carrier(*a->stats);
                const auto& rear = screen ? *b : *a;
                const auto& tank = screen ? *a : *b;
                if (!carrier(*tank.stats) || !escort(*rear.stats) || rear.cost < 2.)
                    continue;
                if (!screen && (a->stats->range.value_or(0) < 3500 || speed(*a->stats) > 1.3))
                    continue;
                const double delay =
                    std::max(1.5, (a->cost + b->cost + reserve(enemy, refill) - cash) / refill);
                // If the screen is laid second it must overtake the
                // moving backline. Work backwards from the river.
                double at = delay + setup(*b->card) + arrival(*b->stats, 14.5) + (screen ? -1.4 : 1.);
                int row = std::clamp(int(16.5 - speed(*a->stats) * (at - setup(*a->card))), 3, 12);
                if (!o.is_legal_cell(i, lane, o.own_row(row)))
                    continue;
                double eta = setup(*a->card) + arrival(*a->stats, row + .5);
                if (eta > 15. || eta < at - 1.)
                    continue;
                const auto& s = *rear.stats;
                double dps = s.ranked_damage.value_or(0) * s.count.value_or(1) * 1000. /
                             std::max(400, s.hit_speed_ms.value_or(1200));
                double score = std::min(2.5, dps / 200.) + (s.splash.value_or(false) ? .65 : 0.) +
                               (s.targets_air.value_or(false) ? .55 : 0.) +
                               std::min(1.6, tank.stats->ranked_hitpoints.value_or(0) / 4000.) +
                               .25 * (cash - a->cost) - .16 * eta;
                if (score <= best)
                    continue;
                best = score;
                *this = {a->card->id, b->card->id, -1, o.tick, lane, a->stats->unit, row + .5};
                result = cr::play(i, lane, o.own_row(row));
            }
        }
        return result;
    }
};
} // namespace formation
