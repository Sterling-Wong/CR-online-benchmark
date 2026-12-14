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

// Estimate incremental tower and troop value after the command delay. Only
// screen instant damage and the Log here. Spawns and zones outlive the hit.
inline bool saves_material(const combat::Field &field, double idle, const Card &card,
                           const Stats &stats, double x, double y, double cost) {
    if (y > 14.5 || (card.id != Log.id && card.id != Zap.id && card.id != Snowball.id &&
                     card.id != Arrows.id && card.id != Fireball.id))
        return true;
    // Preserve point-blank swarm defense. A snapshot cannot see upcoming spawns.
    if (std::ranges::count_if(field, [](const auto &u) {
            return !u.friendly && !u.building && u.y < 8. && u.health > 0;
        }) >= 3)
        return true;
    auto after = field;
    combat::advance(after, 2);
    const double radius = stats.spell_radius.value_or(2000) / 1000.;
    for (auto &u : after) {
        if (u.friendly || u.health <= 0 || u.tower || (u.flying && !stats.targets_air.value_or(false)))
            continue;
        if (!contact(card.id, x, y, {u.x, u.y, u.health, u.value, false, u.building, false, true, false}, radius))
            continue;
        u.health -= damage(card.id, stats);
        if (!u.building && card.id == Log.id)
            u.y += .8;
    }
    return combat::value(std::move(after), 14) - idle >= cost;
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
    // Resolve successive strikes on the current snapshot. Troops, buildings
    // and crown towers all compete for the same three hits.
    auto lightning_targets = [&](double x, double y) {
        std::array<const SpellTarget*, 3> hits{};
        auto distance = [&](const SpellTarget& t) {
            return (x - t.x) * (x - t.x) + (y - t.y) * (y - t.y);
        };
        auto offer = [&](const SpellTarget& t) {
            if (!contact(card.id, x, y, t, radius))
                return;
            const auto* next = &t;
            for (auto& hit : hits) {
                if (!hit || next->health > hit->health ||
                    (next->health == hit->health && distance(*next) < distance(*hit)))
                    std::swap(next, hit);
                if (!next)
                    break;
            }
        };
        for (const auto& unit : units)
            offer(unit);
        for (const auto& tower : towers)
            offer(tower);
        return hits;
    };
    std::optional<SpellCast> best;
    for (auto cell : obs.legal_cells(slot)) {
        const double x = cell[0] + .5, y = obs.own_row(cell[1]) + .5;
        double value = -cost;
        std::array<const SpellTarget*, 3> hits{};
        if (card.id == Lightning.id)
            hits = lightning_targets(x, y);
        for (const auto& unit : units) {
            if (card.id == Lightning.id ? std::ranges::find(hits, &unit) == hits.end()
                                        : !contact(card.id, x, y, unit, radius))
                continue;
            const double landing = (card.id == Poison.id && !unit.stationary) ? .52 : 1.;
            const double fraction = std::min(1., direct * landing / unit.health);
            // Intercepting a fast building target before its first hit matters
            // more than clipping a support unit still across the river.
            const double ground_defense = unit.urgent ? 3.2 : unit.y < 12. ? 1.45 : unit.y < 17. ? 1.18 : .86;
            const double worth = ground_defense * unit.value * fraction * (fraction == 1. ? 1.13 : .83);
            value += worth;
        }
        for (auto [gx, gy] : graveyards) {
            const double dx = gx - x, dy = gy - y;
            if (dx * dx + dy * dy < radius * radius)
                value += 2.2;
        }
        for (const auto& tower : towers) {
            if (card.id == Lightning.id ? std::ranges::find(hits, &tower) == hits.end()
                                        : !contact(card.id, x, y, tower, radius))
                continue;
            const double crown = card.ranked_crown_damage;
            if (crown <= 0.)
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
