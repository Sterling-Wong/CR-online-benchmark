#pragma once

#include "defense.hpp"

namespace expert {
inline bool heavy_lead(cr::Id id) {
    return id == Golem.id || id == LavaHound.id || id == Giant.id || id == GoblinGiant.id ||
           id == ElectroGiant.id || id == ElixirGolem.id;
}

// Wait for a slow lead to reach the staging area, then release the
// backline on its path. Re-evaluate from visible survivors every turn.
inline std::optional<cr::Action> form_wave(const cr::Observation& obs, bool right, double elixir) {
    if (obs.phase == "overtime" || obs.remaining_ms.value_or(180000) < 27000)
        return std::nullopt;
    const cr::Entity* lead = nullptr;
    double front = 0.;
    for (const auto& e : obs.entities) {
        if (!e.position || e.entity_kind != "character")
            continue;
        const double y = obs.own_y((*e.position)[1]) / 1000.;
        if (e.owner != obs.owner) {
            if (y < 18.)
                return std::nullopt;
            continue;
        }
        const auto* card = find_by_unit(e.name);
        if (card && card->buildings_only.value_or(false) && e.max_hitpoints.value_or(0) >= 3300 &&
            card->move_speed.value_or(60) <= 60 && y > front && y <= 19.) {
            lead = &e;
            front = y;
        }
    }
    if (lead) {
        right = (*lead->position)[0] > 9000;
        if (front < 7.5 && elixir < 9.6)
            return cr::wait();
    }
    const bool double_elixir = obs.elixir_multiplier.value_or(1.) >= 2.;
    std::optional<cr::Action> best;
    double score = 0.;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card || card->kind != Kind::troop)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > elixir)
            continue;
        const bool lava = id == LavaHound.id;
        if (!lead && heavy_lead(id)) {
            if (elixir < (double_elixir ? 8.7 : 9.5))
                return cr::wait();
            const int col = lava ? 0 : 8, row = lava ? 1 : 0;
            const int x = right ? 17 - col : col;
            if (obs.is_legal_cell(slot, x, obs.own_row(row)))
                return cr::play(slot, x, obs.own_row(row));
        }
        if (!lead || cost > elixir - (double_elixir ? .5 : 1.5) || heavy_lead(id) || id == Miner.id)
            continue;
        const auto& stats = card->stats;
        double priority = 0.;
        if (stats.range.value_or(0) >= 3000 || stats.flying.value_or(false))
            priority = 2. + (stats.splash.value_or(false) ? 1. : 0.);
        if (id == DarkWitch.id || id == Witch.id || id == BattleHealer.id ||
            id == ZapMachine.id || id == ElectroDragon.id)
            priority = 5.;
        if (id == Balloon.id && front >= 11.)
            priority = 6.;
        const int row = std::clamp(int(front - 1.), 5, 14);
        const int x = right ? 14 : 3;
        if (priority > score && obs.is_legal_cell(slot, x, obs.own_row(row))) {
            score = priority;
            best = cr::play(slot, x, obs.own_row(row));
        }
    }
    return best;
}
} // namespace expert
