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

// Clear defenders while a building attacker can still use the opening.
// Damage, knockback and tower chip compete against retaining the elixir.
inline std::optional<cr::Action> clear_path(const cr::Observation& obs) {
    std::array<double, 2> front{};
    for (const auto& u : obs.entities) {
        if (!u.position || u.entity_kind != "character")
            continue;
        const double y = obs.own_y((*u.position)[1]) / 1000.;
        if (u.owner != obs.owner) {
            if (y < 14.)
                return std::nullopt;
            continue;
        }
        const auto* s = combat::profile(u.name).stats;
        if (!s || !s->buildings_only.value_or(false) || s->unit == IceGolemite.stats.unit ||
            y < 14. || y > 24. || u.hitpoints.value_or(0) < 500)
            continue;
        const int side = (*u.position)[0] >= 9000;
        front[side] = std::max(front[side], y);
    }
    if (!front[0] && !front[1])
        return std::nullopt;

    const double elixir = obs.effective_elixir.value_or(0.);
    double best = 0.;
    std::optional<cr::Action> cast;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& mask = obs.placements[slot];
        if (!mask || !obs.hand_slots[slot])
            continue;
        const auto id = mask->effective_card_id.value_or(mask->visible_card_id.value_or(0));
        if (!rolling(id) && id != Fireball.id && id != Arrows.id &&
            id != Zap.id && id != Snowball.id && id != Poison.id)
            continue;
        const auto& card = *find(id);
        const double cost = mask->effective_cost.value_or(card.base_cost);
        if (cost + 1. > elixir)
            continue;
        const auto* variant = find_stats(id, mask->form_code.value_or(0));
        const auto& stats = variant ? *variant : card.stats;
        const double radius = stats.spell_radius.value_or(2000) / 1000.;
        std::vector<SpellTarget> defenders;
        for (const auto& u : obs.entities) {
            if (u.owner == obs.owner || !u.position || u.entity_kind != "character" ||
                (airborne(u.name) && !stats.targets_air.value_or(false)))
                continue;
            const auto [s, price] = combat::profile(u.name);
            const double x = (*u.position)[0] / 1000., y = obs.own_y((*u.position)[1]) / 1000.;
            const double push = front[x >= 9.];
            const double hp = u.hitpoints.value_or(u.max_hitpoints.value_or(0)) + u.shield.value_or(0);
            if (!push || hp <= 0. || y < push - 2.5 || y > push + 7.5 ||
                (s && s->buildings_only.value_or(false)))
                continue;
            const double fraction = std::min(1., damage(id, stats) / hp);
            double worth = std::min(price, 4.) * fraction;
            if (rolling(id) || id == Snowball.id || id == Zap.id)
                worth += std::min(.7, price * .35);
            defenders.push_back({x, y, hp, worth, false, false, false, true, false});
        }
        if (defenders.empty())
            continue;
        for (auto cell : obs.legal_cells(slot)) {
            const double x = cell[0] + .5, y = obs.own_row(cell[1]) + .5;
            if (rolling(id) ? y != 14.5 : y < 15.)
                continue;
            double value = 0.;
            for (const auto& d : defenders)
                if (contact(id, x, y, d, radius))
                    value += d.value;
            if (value == 0.)
                continue;
            for (const auto& t : obs.towers) {
                if (t.owner == obs.owner || !t.position || !t.active.value_or(false))
                    continue;
                const SpellTarget target{(*t.position)[0] / 1000., obs.own_y((*t.position)[1]) / 1000.,
                                         0., 0., false, true, true, true, t.tower_kind == "king"};
                if (contact(id, x, y, target, radius))
                    value += target.king ? -4. : card.ranked_crown_damage / 270.;
            }
            value -= .82 * cost + .08 * std::abs(std::min(x, 18. - x) - 3.5);
            if (value > best) {
                best = value;
                cast = cr::play(slot, cell[0], cell[1]);
            }
        }
    }
    return cast;
}
}  // namespace expert
