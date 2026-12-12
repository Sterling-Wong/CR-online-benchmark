#pragma once
#include "defense.hpp"

namespace expert {
// In a cheap rotation, preserve the building and the ranged defender.
// Cycle expendable cards between tower threats instead of spending the
// entire hand in the first exchange.
inline std::optional<cr::Action> rotate(const cr::Observation& obs, const cr::Tower& tower,
                                        bool supported, double enemy, bool log_spent) {
    const double elixir = obs.effective_elixir.value_or(0.);
    const bool right = (*tower.position)[0] > 9000;
    const bool fast = obs.elixir_multiplier.value_or(1.) > 1.;
    const bool window = supported || enemy < 3.;
    bool building = false;
    for (const auto& u : obs.entities) {
        if (!u.position || u.owner == obs.owner)
            continue;
        const double y = obs.own_y((*u.position)[1]) / 1000.;
        if (u.entity_kind == "character" && y < 17.5)
            return std::nullopt;
        if (u.entity_kind == "building" && y < 24. &&
            std::abs((*u.position)[0] - (*tower.position)[0]) < 7000)
            building = true;
    }
    int rank = 0;
    cr::Action selected = cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > elixir)
            continue;
        auto offer = [&](int priority, int col, int row) {
            const int x = right ? 17 - col : col;
            if (priority > rank && obs.is_legal_cell(slot, x, obs.own_row(row))) {
                rank = priority;
                selected = cr::play(slot, x, obs.own_row(row));
            }
        };
        if (building && id == Earthquake.id && elixir >= cost + 1.)
            offer(12, 5, 21);
        if (id == GoblinBarrel.id && (window || elixir >= 6.))
            offer(log_spent ? 12 : 9, 3, 25);
        if (id == GoblinDrill.id && (window || elixir >= 7.))
            offer(9, 3, 22);
        if (id == Miner.id && (window || elixir >= 7.))
            offer(8, 3, 27);
        if ((!building || window || elixir >= 9.5) &&
            elixir >= cost + (window ? 0. : fast ? 1.5 : 2.5)) {
            if (id == HogRider.id || id == SkeletonBalloon.id)
                offer(10, 1, 14);
            if (id == RoyalHogs.id)
                offer(10, 2, 14);
            if (id == Wallbreakers.id)
                offer(9, 3, 14);
            if ((id == Xbow.id || id == Mortar.id) && (window || elixir >= 9.))
                offer(8, 2, 12);
        }
        if (elixir - cost < (window ? 1. : fast ? 2. : 3.))
            continue;
        if (id == IceSpirits.id || id == ElectroSpirit.id || id == FireSpirits.id)
            offer(6, 3, 14);
        if (id == Skeletons.id)
            offer(5, window ? 3 : 8, window ? 14 : 0);
        if (id == IceGolemite.id && elixir >= 7.)
            offer(5, 3, 14);
        if (id == Princess.id && elixir >= 7.)
            offer(7, 2, 14);
        if (id == Archer.id && !window && elixir > 8.5)
            offer(4, 8, 0);
        if (id == Log.id && elixir > 8.5)
            offer(2, 3, 14);
    }
    if (rank || elixir < (fast ? 6.5 : 8.5))
        return selected;
    return std::nullopt;
}
} // namespace expert
