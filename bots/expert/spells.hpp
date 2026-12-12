// Public spell contacts, retaining Strong's tactical scoring as a fallback.
#pragma once

#include "forecast.hpp"

namespace expert {
using namespace cr::cards;

// Track only visible samples, keyed by both owner and entity ID. Skip
// velocity extrapolation across stealth, lane switches, jumps and deaths.
struct Motion {
    struct Track {
        int tick;
        cr::Point position;
        double vx, vy;
    };
    std::map<std::pair<int, cr::Id>, Track> tracks;

    void update(const cr::Observation& obs) {
        decltype(tracks) next;
        for (const auto& e : obs.entities) {
            if (!e.position || e.owner == obs.owner || e.entity_kind != "character")
                continue;
            const auto key = std::pair{e.owner, e.entity_id};
            auto& t = next[key];
            t = {obs.tick, *e.position, 0., 0.};
            const auto old = tracks.find(key);
            if (old == tracks.end())
                continue;
            const auto& past = old->second;
            const double dt = (obs.tick - past.tick) / 20.;
            if (dt <= 0. || dt > .5)
                continue;
            const double dx = (t.position[0] - past.position[0]) / (1000. * dt);
            const double dy = (obs.own_y(t.position[1]) - obs.own_y(past.position[1])) / (1000. * dt);
            if (std::hypot(dx, dy) <= 3.6) {
                t.vx = dx;
                t.vy = dy;
            }
        }
        tracks.swap(next);
    }
};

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
                                          const Stats& stats, double cost, const Motion& motion) {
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
        double tx = x, ty = y;
        const auto track = motion.tracks.find({enemy.owner, enemy.entity_id});
        if (track != motion.tracks.end()) {
            const double time = card.id == Rocket.id ? 2.25 :
                                (card.id == Fireball.id || card.id == Arrows.id ? 1.55 : 1.2);
            const auto& v = track->second;
            // The unit will stop to attack. Limit the lead near a friendly
            // defender or a tower and avoid projecting through the back line.
            double limit = time;
            const double speed = std::hypot(v.vx, v.vy);
            const double reach = profile ? .001 * profile->range.value_or(1000) : 1.;
            auto contact_time = [&](const cr::Entity& e, double radius) {
                if (!e.position || e.owner != obs.owner || speed < .3)
                    return;
                const double dx = (*e.position)[0] * .001 - x, dy = own_y((*e.position)[1]) - y;
                if (dx * v.vx + dy * v.vy <= 0.)
                    return;
                limit = std::min(limit, std::max(0., (std::hypot(dx, dy) - reach - radius) / speed));
            };
            for (const auto& t : obs.towers)
                if (t.active.value_or(false))
                    contact_time(t, 1.5);
            for (const auto& e : obs.entities)
                if (e.entity_kind == "building" || (e.entity_kind == "character" && !rushing))
                    contact_time(e, .4);
            tx += v.vx * limit;
            ty += v.vy * limit;
        }
        units.push_back({tx, ty, health, value, rushing && ty < 13.5, enemy.entity_kind == "building",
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
