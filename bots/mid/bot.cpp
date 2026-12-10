#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace {
double depth(int owner, int y) { return owner == 0 ? y / 1000.0 : cr::rows - y / 1000.0; }
} // namespace

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation &obs) {
    if (obs.tick % (obs.elixir_multiplier.value_or(1) > 1 ? 15 : 55) != 0)
        return cr::wait();
    const cr::Tower *target = nullptr;
    for (const auto &tower : obs.towers) {
        if (tower.owner == obs.owner || !tower.active.value_or(false) || !tower.position)
            continue;
        auto priority = [&](const cr::Tower &tower_state) {
            return std::tuple(tower_state.tower_kind == "king",
                              ((*tower_state.position)[0] > 9000) != (obs.owner == 1),
                              tower_state.hitpoints);
        };
        if (!target || priority(tower) < priority(*target))
            target = &tower;
    }
    if (!target)
        return cr::wait();
    const cr::Entity *threat = nullptr;
    double nearest = 8;
    for (const auto &unit : obs.entities) {
        if (unit.owner == obs.owner || unit.entity_kind != "character" || !unit.position)
            continue;
        const double ahead = depth(obs.owner, (*unit.position)[1]);
        if (ahead < nearest) {
            nearest = ahead;
            threat = &unit;
        }
    }

    // Prefer a tower finish or a useful splash before sending troops forward.
    double best = 0;
    cr::Action action = cr::wait();
    const double elixir = obs.effective_elixir.value_or(0);
    const double reserve = obs.elixir_multiplier.value_or(1) > 1 ? 4.5 : 6.;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto &placement = obs.placements[slot];
        if (!placement || !obs.hand_slots[slot])
            continue;
        const auto id = placement->effective_card_id.value_or(placement->visible_card_id.value_or(0));
        const auto *card = cr::cards::find(id);
        if (!card)
            continue;
        const double cost = placement->effective_cost.value_or(card->base_cost);
        const auto &stats = card->stats;
        const double tower_x = (*target->position)[0] / 1000.0;
        const double tower_y = depth(obs.owner, (*target->position)[1]);
        double x = tower_x, y = 9;
        const double remaining = elixir - cost;
        bool can_advance =
            elixir >= 9.7 ||
            (elixir >= reserve && remaining >= 3.0 - (obs.elixir_multiplier.value_or(1) > 1 ? .8 : 0.));
        double value = can_advance ? 3. - slot * .3 - cost * 0.2 : -1.;
        if (card->ranked_crown_damage && target->hitpoints &&
            *target->hitpoints <= card->ranked_crown_damage) {
            y = tower_y;
            value = 100;
        } else if (card->kind == cr::cards::Kind::spell && id != cr::cards::GoblinBarrel.id &&
                   id != cr::cards::Graveyard.id) {
            if (!stats.splash.value_or(false))
                continue;
            const cr::Entity *cluster = nullptr;
            double cluster_score = 0;
            const double radius = stats.spell_radius.value_or(2250);
            for (const auto &anchor : obs.entities) {
                if (anchor.owner == obs.owner || anchor.entity_kind != "character" || !anchor.position ||
                    depth(obs.owner, (*anchor.position)[1]) > 30.0)
                    continue;
                int count = 0;
                double material = 0.;
                for (const auto &unit : obs.entities) {
                    if (unit.owner == obs.owner || unit.entity_kind != "character" || !unit.position)
                        continue;
                    if (cr::cards::airborne(unit.name) && !stats.targets_air.value_or(true))
                        continue;
                    if (std::hypot((*unit.position)[0] - (*anchor.position)[0],
                                   (*unit.position)[1] - (*anchor.position)[1]) <= radius) {
                        ++count;
                        material += std::min(750, unit.hitpoints.value_or(400));
                    }
                }
                if (count >= 3 && material >= cost * 300) {
                    double worth = count + std::min(4., material / 650.);
                    if (worth > cluster_score) {
                        cluster_score = worth;
                        cluster = &anchor;
                    }
                }
            }
            if (!cluster)
                continue;
            x = (*cluster->position)[0] / 1000.;
            y = depth(obs.owner, (*cluster->position)[1]);
            value = 16. + cluster_score - cost * .15;
        } else if (card->kind == cr::cards::Kind::building && id != cr::cards::GoblinDrill.id) {
            if (!threat)
                continue;
            x = (*threat->position)[0] < 9000 ? 8.5 : 9.5;
            y = 10;
            value = 9.5;
        } else if (threat && !stats.buildings_only.value_or(false) &&
                   card->kind == cr::cards::Kind::troop) {
            x = (*threat->position)[0] / 1000.0;
            y = std::max(3.0, nearest - 2);
            const bool can_hit = !cr::cards::airborne(threat->name) || stats.targets_air.value_or(false);
            value = can_hit ? 9.0 - cost * .5 - slot * .1 : -1;
        } else if (id == cr::cards::Miner.id || id == cr::cards::GoblinDrill.id ||
                   card->kind == cr::cards::Kind::spell) {
            y = tower_y;
        }
        const auto cells = obs.legal_cells(slot);
        auto distance = [=](cr::Cell c) {
            double cy = obs.owner == 0 ? c[1] + 0.5 : cr::rows - c[1] - 0.5;
            return std::hypot(c[0] + 0.5 - x, cy - y);
        };
        const auto cell = std::ranges::min_element(cells, {}, distance);
        if (cell == cells.end())
            continue;
        value -= 0.05 * distance(*cell);
        if (value > best) {
            best = value;
            action = cr::play(slot, (*cell)[0], (*cell)[1]);
        }
    }
    return action;
}
