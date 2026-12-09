#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace {

constexpr cr::Id miner = 26'000'032;

int forward_depth(int owner, int y) {
    return owner == 0 ? y : cr::rows * cr::units_per_cell - y;
}

const cr::Entity* closest_intruder(const cr::Observation& observation) {
    const cr::Entity* threat = nullptr;
    int closest_depth = 15'500;
    for (const auto& entity : observation.entities) {
        if (entity.owner == observation.owner || entity.entity_kind != "character" || !entity.position) {
            continue;
        }
        const int depth = forward_depth(observation.owner, (*entity.position)[1]);
        if (depth < closest_depth) {
            threat = &entity;
            closest_depth = depth;
        }
    }
    return threat;
}

const cr::Tower* weakest_tower(const cr::Observation& observation) {
    const auto priority = [](const cr::Tower& tower) {
        const double health = tower.hitpoints
            ? *tower.hitpoints : std::numeric_limits<double>::infinity();
        return std::pair{tower.tower_kind == "king", health};
    };

    const cr::Tower* target = nullptr;
    for (const auto& tower : observation.towers) {
        if (tower.owner != observation.owner && tower.active.value_or(false) && tower.position
            && (!target || priority(tower) < priority(*target))) {
            target = &tower;
        }
    }
    return target;
}

}  // namespace

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& observation) {
    const auto* threat = closest_intruder(observation);
    if (threat) {
        for (const auto& ability : observation.own_player().abilities) {
            if (std::ranges::find(observation.ability_sources, ability.source_entity)
                != observation.ability_sources.end()) {
                return cr::activate_ability(ability.source_entity, ability.ability_id);
            }
        }
    }

    const auto* tower = weakest_tower(observation);
    if (!tower || (!threat && observation.effective_elixir.value_or(0) < 7)) {
        return cr::wait();
    }

    const auto [x, y] = threat ? *threat->position : *tower->position;
    const double depth = forward_depth(observation.owner, y) / double(cr::units_per_cell);
    std::tuple<double, int, cr::Cell> best{0.0, -1, {}};
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!observation.hand_slots[slot] || !observation.placements[slot]) {
            continue;
        }
        const auto& card = *observation.placements[slot];
        const cr::Id card_id = card.effective_card_id.value_or(card.visible_card_id.value_or(0));
        const double cost = card.effective_cost.value_or(0);
        const auto group = card_id / 1'000'000;
        const bool spell = group == 28 && card_id != cr::cards::Heal.id;
        const bool building = group == 27 && card_id != cr::cards::GoblinDrill.id;

        const double column = threat && building ? 8.5 : x / double(cr::units_per_cell);
        double row;
        double score;
        if (threat) {
            // Defenders land between the intruder and the tower. Buildings pull toward the center.
            row = spell ? depth : std::max(4.0, depth - 2);
            score = 3 - 0.3 * cost + (spell ? -1 : 1);
        } else {
            row = (spell || card_id == miner || card_id == cr::cards::GoblinDrill.id) ? depth : 12;
            score = cost + (spell ? 0 : 3) - (building ? 6 : 0);
        }
        const double grid_row = observation.owner == 0 ? row : cr::rows - row;
        const auto distance = [column, grid_row](cr::Cell cell) {
            return std::abs(cell[0] + 0.5 - column) + std::abs(cell[1] + 0.5 - grid_row);
        };
        const auto cells = observation.legal_cells(slot);
        const auto target = std::ranges::min_element(cells, {}, distance);
        if (target != cells.end()) {
            best = std::max(best, std::tuple{score - 0.25 * distance(*target), slot, *target});
        }
    }

    const auto& [score, slot, target] = best;
    return score > 0 ? cr::play(slot, target[0], target[1]) : cr::wait();
}
