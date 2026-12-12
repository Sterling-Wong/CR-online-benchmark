// Public spell contacts, retaining Strong's tactical scoring as a fallback.
#pragma once

#include "forecast.hpp"

namespace expert {
using namespace cr::cards;

// Estimate a barrel's crossing from its public projectile. The hidden
// destination is not needed. Intersect the flight line with tower depth.
inline std::optional<cr::Action> catch_barrel(const cr::Observation& obs) {
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner || e.entity_kind != "projectile" || !e.position ||
            e.name != "GoblinBarrelSpell")
            continue;
        const double x = (*e.position)[0] / 1000., y = obs.own_y((*e.position)[1]) / 1000.;
        if (y > 16. || y < 9.)
            continue;
        const double impact = 9. + (x - 9.) * 22.5 / (29. - y);
        if (std::abs(impact - (impact < 9. ? 3.5 : 14.5)) > 2.)
            continue;
        const int col = static_cast<int>(impact);
        for (auto id : {Log.id, BarbLog.id, Arrows.id}) {
            const int row = id == Log.id ? 3 : id == BarbLog.id ? 4 : 6;
            if (id == BarbLog.id && y > 14.)
                continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                const auto& p = obs.placements[slot];
                if (!p || !obs.hand_slots[slot] || p->effective_card_id.value_or(p->visible_card_id.value_or(0)) != id ||
                    p->effective_cost.value_or(find(id)->base_cost) > obs.effective_elixir.value_or(0.))
                    continue;
                if (obs.is_legal_cell(slot, col, obs.own_row(row)))
                    return cr::play(slot, col, obs.own_row(row));
            }
        }
    }
    return std::nullopt;
}

struct SpellCast {
    cr::Cell cell;
    double value;
};

struct SpellTarget {
    double x, y, health, value;
    bool urgent, stationary, tower, awake, king;
};

inline bool rolling(cr::Id id) { return id == Log.id || id == BarbLog.id; }

inline double damage(cr::Id id, const Stats& stats) {
    if (id == Poison.id)
        return 750.;
    if (id == Earthquake.id)
        return 355.;
    return stats.ranked_damage.value_or(0) * std::clamp(stats.damage_waves.value_or(1), 1, 3);
}

inline bool contact(cr::Id id, double x, double y, const SpellTarget& target, double radius) {
    const double side = target.x - x, forward = target.y - y;
    const double padding = target.tower ? .65 : 0.;
    if (rolling(id)) {
        // Locked CRForge BarbLogProjectileRolling travels 4.5 tiles with 0.6 depth radius.
        const double front = id == BarbLog.id ? 5.1 : 10.7;
        const double rear = id == BarbLog.id ? .6 : .35;
        return std::abs(side) <= radius + padding && forward >= -rear - padding &&
               forward <= front + padding;
    }
    const double reach = radius + padding;
    return side * side + forward * forward <= reach * reach;
}

inline std::optional<SpellCast> spell_cast(const cr::Observation& obs, int slot, const Card& card,
                                          const Stats& stats, double cost) {
    if (card.kind != Kind::spell || damage(card.id, stats) <= 0.)
        return std::nullopt;
    const double direct = damage(card.id, stats);
    const auto own_y = [&obs](int y) { return obs.own_y(y) / 1000.; };
    const bool opponent_pressure = [&] {
        for (const auto& enemy : obs.entities)
            if (enemy.owner != obs.owner && enemy.position && enemy.entity_kind == "character" &&
                own_y((*enemy.position)[1]) < 11.5)
                return true;
        return false;
    }();
    std::vector<SpellTarget> units, towers;
    std::vector<std::pair<double,double>> graveyards;
    for (const auto& enemy : obs.entities) {
        if (enemy.owner == obs.owner || !enemy.position)
            continue;
        const double x = (*enemy.position)[0] / 1000., y = own_y((*enemy.position)[1]);
        if (card.id == Poison.id && y < 11. && enemy.name == "Graveyard_rework")
            graveyards.emplace_back(x, y);
        if (!enemy.hitpoints || *enemy.hitpoints <= 0 ||
            (enemy.entity_kind != "character" && enemy.entity_kind != "building"))
            continue;
        const bool flying = airborne(enemy.name);
        if (flying && !stats.targets_air.value_or(false))
            continue;
        auto [profile, value] = combat::profile(enemy.name);
        const double health = *enemy.hitpoints + enemy.shield.value_or(0);
        const bool rushing = profile && profile->buildings_only.value_or(false) &&
                             profile->move_speed.value_or(0) >= 90 && enemy.entity_kind == "character";
        const double lead = card.id == BarbLog.id && rushing && y > 8.
            ? std::min(1.05, profile->move_speed.value_or(0) * .008) : 0.;
        units.push_back({x, y - lead, health, value, rushing && y - lead < 13.5, enemy.entity_kind == "building",
                         false, true, false});
    }
    for (const auto& tower : obs.towers) {
        if (tower.owner == obs.owner || !tower.position || !tower.active.value_or(false) ||
            tower.hitpoints.value_or(0) <= 0)
            continue;
        const bool king = tower.tower_kind == "king";
        const bool awake = !king || tower.hitpoints != tower.max_hitpoints || obs.own_player().crowns > 0;
        towers.push_back({(*tower.position)[0] / 1000., own_y((*tower.position)[1]), double(*tower.hitpoints),
                          0., false, true, true, awake, king});
    }

    const double radius = stats.spell_radius.value_or(2000) / 1000.;
    const bool late = obs.phase == "overtime" || obs.remaining_ms.value_or(180000) < 18000;
    std::optional<SpellCast> best;
    for (auto cell : obs.legal_cells(slot)) {
        const double x = cell[0] + .5, y = obs.own_row(cell[1]) + .5;
        double value = -cost;
        std::array<std::pair<double, double>, 3> lightning{};
        for (const auto& unit : units) {
            if (!contact(card.id, x, y, unit, radius))
                continue;
            const double landing = (card.id == Poison.id && !unit.stationary) ? .52 : 1.;
            const double fraction = std::min(1., direct * landing / unit.health);
            // Intercepting a fast building target before its first hit matters
            // more than clipping a support unit still across the river.
            const double ground_defense = unit.urgent ? 3.2 : unit.y < 12. ? 1.45 : unit.y < 17. ? 1.18 : .86;
            const double worth = ground_defense * unit.value * fraction * (fraction == 1. ? 1.13 : .83);
            if (card.id == Lightning.id) {
                auto minimum = std::ranges::min_element(lightning);
                if (minimum->first < unit.health)
                    *minimum = {unit.health, worth};
            } else {
                value += worth;
            }
        }
        for (auto [_, worth] : lightning)
            value += worth;
        for (auto [gx, gy] : graveyards) {
            const double dx = gx - x, dy = gy - y;
            if (dx * dx + dy * dy < radius * radius)
                value += 2.2;
        }
        for (const auto& tower : towers) {
            if (!contact(card.id, x, y, tower, radius))
                continue;
            const double crown = card.ranked_crown_damage;
            if (crown <= 0.)
                continue;
            const bool diverted = card.id == Lightning.id &&
                std::ranges::all_of(lightning, [&](auto hit) { return hit.first >= tower.health; });
            if (diverted)
                continue;
            if (tower.health <= crown) {
                value = tower.king ? 105. : 100.;
                break;
            }
            if (!tower.awake) {
                value -= 3.0;
                continue;
            }
            value += crown / 410.;
            if (late && !tower.king && !opponent_pressure && tower.health < 3.5 * crown &&
                obs.effective_elixir.value_or(0.) - cost >= 2.5)
                value += 1.6 * (3.5 - tower.health / crown);
        }
        if (value > .1 && (!best || value > best->value ||
            (value == best->value && obs.own_row(cell[1]) < obs.own_row(best->cell[1]))))
            best = SpellCast{cell, value};
    }
    return best;
}
}  // namespace expert
