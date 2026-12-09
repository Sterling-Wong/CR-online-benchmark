#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

double distance(cr::Cell cell, double column, double row) {
    return std::abs(cell[0] + 0.5 - column) + std::abs(cell[1] + 0.5 - row);
}

}  // namespace

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& obs) {
    const auto forward = [&obs](int y) {
        return obs.owner == 0 ? y : cr::rows * cr::units_per_cell - y;
    };

    const cr::Entity* threat = nullptr;
    for (const auto& unit : obs.entities) {
        if (unit.owner != obs.owner && unit.entity_kind == "character" && unit.position
            && forward((*unit.position)[1]) < 15500
            && (!threat || forward((*unit.position)[1]) < forward((*threat->position)[1]))) {
            threat = &unit;
        }
    }

    if (threat) {
        for (const auto& ability : obs.own_player().abilities) {
            if (std::ranges::find(obs.ability_sources, ability.source_entity) != obs.ability_sources.end()) {
                return cr::activate_ability(ability.source_entity, ability.ability_id);
            }
        }
    } else if (obs.effective_elixir.value_or(0) < 7) {
        return cr::wait();
    }

    const cr::Tower* target = nullptr;
    for (const auto& tower : obs.towers) {
        if (tower.owner == obs.owner || !tower.position || !tower.active.value_or(false)) {
            continue;
        }
        const auto priority = [](const cr::Tower& item) {
            return std::pair(item.tower_kind == "king", item.hitpoints.value_or(std::numeric_limits<int>::max()));
        };
        if (!target || priority(tower) < priority(*target)) {
            target = &tower;
        }
    }
    if (!threat && !target) {
        return cr::wait();
    }

    const auto [x, y] = threat ? *threat->position : *target->position;
    cr::Action best = cr::wait();
    double best_score = 0;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!obs.hand_slots[slot] || !obs.placements[slot]) {
            continue;
        }
        const auto& placement = *obs.placements[slot];
        const auto id = placement.visible_card_id.value_or(0);
        const auto* card = cr::cards::find(id);
        const bool spell = card ? card->kind == cr::cards::Kind::spell : id / 1000000 == 28;
        const bool building = id != cr::cards::GoblinDrill.id
            && (card ? card->kind == cr::cards::Kind::building : id / 1000000 == 27);
        const double cost = placement.effective_cost.value_or(card ? card->base_cost : 0);
        const double depth = forward(y) / 1000.0;
        const double column = threat && building ? 9 : x / 1000.0;
        double row = spell || id == cr::cards::GoblinDrill.id ? depth : 12;
        double priority = cost + (spell ? 0 : 3) - (building ? 6 : 0);
        if (threat) {
            row = spell ? depth : std::max(4.0, depth - 2);
            priority = 3 - 0.3 * cost + (spell ? -1 : 1);
        }
        if (obs.owner == 1) {
            row = cr::rows - row;
        }
        for (const auto& cell : obs.legal_cells(slot)) {
            const double score = priority - 0.25 * distance(cell, column, row);
            if (score > best_score) {
                best_score = score;
                best = cr::play(slot, cell[0], cell[1]);
            }
        }
    }
    return best;
}
