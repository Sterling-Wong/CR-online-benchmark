// Public spell contacts, retaining Strong's tactical scoring as a fallback.
#pragma once

#include "forecast.hpp"

namespace expert {
using namespace cr::cards;

struct SpellCast {
    cr::Cell cell;
    double value;
};

struct SpellTarget {
    double x, y, health, value;
    bool urgent, stationary, tower, awake, king;
};

// Earthquake checks a circle against the square collision box. Only
// spend early if the runner can still benefit and both targets overlap.
inline bool quake_covers(double x, double y, double cx, double cy, double extent) {
    const double dx = std::max(0., std::abs(cx - x) - extent);
    const double dy = std::max(0., std::abs(cy - y) - extent);
    return dx * dx + dy * dy < 3.5 * 3.5;
}

inline std::optional<cr::Action> break_pull(const cr::Observation& obs) {
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot] ||
            p->effective_card_id.value_or(p->visible_card_id.value_or(0)) != Earthquake.id ||
            p->effective_cost.value_or(Earthquake.base_cost) > obs.effective_elixir.value_or(0.))
            continue;
        std::array<int, 2> health{};
        for (const auto& u : obs.entities) {
            if (!u.position || u.entity_kind != "character")
                continue;
            const int y = obs.own_y((*u.position)[1]);
            if (u.owner != obs.owner) {
                if (y < 15000)
                    return std::nullopt;
            } else if (y >= 14000 && y <= 20000 &&
                       (u.name == HogRider.stats.unit || u.name.starts_with(RoyalHogs.stats.unit))) {
                health[(*u.position)[0] >= 9000] += u.hitpoints.value_or(0);
            }
        }
        for (const auto& t : obs.towers) {
            if (t.owner == obs.owner || !t.position || t.tower_kind == "king" || !t.active.value_or(false))
                continue;
            const bool right = (*t.position)[0] >= 9000;
            if (health[right] < 950)
                continue;
            for (const auto& b : obs.entities) {
                if (b.owner == obs.owner || b.entity_kind != "building" || !b.position ||
                    b.hitpoints.value_or(b.max_hitpoints.value_or(0)) < 450)
                    continue;
                const double bx = (*b.position)[0] / 1000., by = obs.own_y((*b.position)[1]) / 1000.;
                const double tx = (*t.position)[0] / 1000., ty = obs.own_y((*t.position)[1]) / 1000.;
                if (by < 17. || by > 24. || std::abs(bx - tx) > 6.)
                    continue;
                const double half = b.name.starts_with("Tesla") ? .5 :
                    b.name.starts_with("Tombstone") || b.name.starts_with("GoblinCage") ? 1. : .6;
                for (int row : {21, 22, 20, 23}) {
                    for (int col : {5, 4, 6, 3, 7}) {
                        const int x = right ? 17 - col : col;
                        if (quake_covers(x + .5, row + .5, bx, by, half) &&
                            quake_covers(x + .5, row + .5, tx, ty, 1.) &&
                            obs.is_legal_cell(slot, x, obs.own_row(row)))
                            return cr::play(slot, x, obs.own_row(row));
                    }
                }
            }
        }
    }
    return std::nullopt;
}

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
