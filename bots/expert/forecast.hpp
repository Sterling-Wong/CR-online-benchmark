// Contact model reused from the official Strong package at 7c3b6ca.
#pragma once
#include "cards.hpp"
#include "cr_arena.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
namespace combat {
using cr::cards::Stats;
struct Fighter {
    double x, y, health, max_health, damage_per_second, range, speed, min_range, value;
    bool friendly, flying, air, ground, only_buildings, splash, building, tower, king;
};
using Field = std::vector<Fighter>;
struct Profile {
    const Stats *stats;
    double cost;
};
inline Profile profile(std::string_view name) {
    static const auto catalogue = [] {
        std::map<std::string_view, Profile> data;
        for (const auto &card : cr::cards::s2_cards) {
            if (card.stats.unit.empty())
                continue;
            data.try_emplace(card.stats.unit,
                             Profile{&card.stats, double(card.base_cost) /
                                                      std::max(1, card.stats.count.value_or(1))});
        }
        for (const auto &form : cr::cards::variants)
            if (!form.stats.unit.empty())
                data.try_emplace(form.stats.unit,
                                 Profile{&form.stats, 3.0 / std::max(1, form.stats.count.value_or(1))});
        return data;
    }();
    auto it = catalogue.find(name);
    return it == catalogue.end() ? Profile{nullptr, 1.6} : it->second;
}
inline Fighter piece(const Stats *s, double x, double y, double health, double full, double value,
                     bool own, bool building) {
    Fighter u{x,   y,     health, full, 135,   1.2,   1.,       0.,    value,
              own, false, false,  true, false, false, building, false, false};
    if (s) {
        u.damage_per_second = s->base_damage_per_second.value_or(0) > 0
                                  ? 4.1 * s->base_damage_per_second.value()
                                  : 4.1 * s->base_damage.value_or(60) * 1000. /
                                        std::max(500, s->hit_speed_ms.value_or(1200));
        u.range = s->range.value_or(1250) / 1000.;
        u.min_range = s->minimum_range.value_or(0) / 1000.;
        u.speed = std::clamp(s->move_speed.value_or(60) / 60., .4, 2.3);
        u.flying = s->flying.value_or(false);
        u.air = s->targets_air.value_or(false);
        u.ground = s->targets_ground.value_or(true);
        u.only_buildings = s->buildings_only.value_or(false);
        u.splash = s->splash.value_or(false);
    }
    if (building)
        u.speed = 0;
    return u;
}
inline Field observe(const cr::Observation &o) {
    auto forward = [&](int y) { return o.owner == 0 ? y / 1000. : 32. - y / 1000.; };
    Field field;
    for (const auto &t : o.towers)
        if (t.active.value_or(false) && t.position) {
            const bool own = t.owner == o.owner, king = t.tower_kind == "king";
            bool awake = !king || t.hitpoints != t.max_hitpoints;
            if (king)
                for (const auto& player : o.players)
                    if (player.owner != t.owner && player.crowns > 0)
                        awake = true;
            if (king)
                for (const auto &side : o.towers)
                    if (side.owner == t.owner && side.tower_kind != "king" &&
                        !side.active.value_or(false))
                        awake = true;
            double rate = awake ? (king ? 187. : 208.) : 0;
            field.push_back({(*t.position)[0] / 1000., forward((*t.position)[1]),
                             double(t.hitpoints.value_or(4000)), double(t.max_hitpoints.value_or(4858)),
                             rate, king ? 7.0 : 7.5, 0, 0, 0, own, false, true, true, false, false, true,
                             true, king});
        }
    for (const auto &e : o.entities)
        if (e.position && e.hitpoints && (e.entity_kind == "character" || e.entity_kind == "building")) {
            auto [s, v] = profile(e.name);
            field.push_back(piece(s, (*e.position)[0] / 1000., forward((*e.position)[1]),
                                  *e.hitpoints + e.shield.value_or(0),
                                  e.max_hitpoints.value_or(*e.hitpoints) + e.shield.value_or(0), v,
                                  e.owner == o.owner, e.entity_kind == "building"));
        }
    return field;
}
// Each interval moves pieces toward actor legal opposing target, then applies
// simultaneous damage. Ground units cross the river through actor bridge.
inline void advance(Field &field, int steps) {
    const double interval = .7;
    std::vector<double> damage(field.size());
    for (int step = 0; step < steps; ++step) {
        std::fill(damage.begin(), damage.end(), 0.);
        for (std::size_t index = 0; index < field.size(); ++index) {
            auto &actor = field[index];
            if (actor.health <= 0)
                continue;
            int best = -1;
            double nearest_distance = 100, actual = 0;
            for (std::size_t candidate = 0; candidate < field.size(); ++candidate) {
                const auto &target = field[candidate];
                if (target.friendly == actor.friendly || target.health <= 0 ||
                    (actor.only_buildings && !target.building) ||
                    (target.flying ? !actor.air : !actor.ground))
                    continue;
                const double dx = actor.x - target.x, dy = actor.y - target.y,
                             distance = std::sqrt(dx * dx + dy * dy);
                if (!target.building && distance > std::max(actor.range + 1., 5.3))
                    continue;
                if ((actor.speed == 0 && (distance > actor.range + .7 || distance < actor.min_range)) ||
                    distance >= nearest_distance)
                    continue;
                nearest_distance = distance;
                actual = distance;
                best = static_cast<int>(candidate);
            }
            if (best < 0)
                continue;
            const auto &target = field[best];
            if (actual <= actor.range + (target.building ? 1.05 : .35) && actual >= actor.min_range) {
                damage[best] += actor.damage_per_second * interval;
                if (actor.splash)
                    for (std::size_t candidate = 0; candidate < field.size(); ++candidate) {
                        const auto &e = field[candidate];
                        if (candidate != std::size_t(best) && e.friendly != actor.friendly &&
                            e.health > 0 && (e.flying ? actor.air : actor.ground) &&
                            std::abs(e.x - target.x) < 1.45 && std::abs(e.y - target.y) < 1.45)
                            damage[candidate] += .72 * actor.damage_per_second * interval;
                    }
            } else if (actor.speed > 0 && actual > .01) {
                double target_x = target.x, target_y = target.y;
                if (!actor.flying && (actor.y - 16.) * (target_y - 16.) < 0 &&
                    std::abs(actor.y - 16.) > 1.) {
                    target_x = actor.x < 9 ? 3.5 : 14.5;
                    target_y = actor.y < 16 ? 16.7 : 15.3;
                }
                const double dx = target_x - actor.x, dy = target_y - actor.y,
                             d = std::max(.01, std::hypot(dx, dy)),
                             move = std::min(d, interval * actor.speed);
                actor.x += dx / d * move;
                actor.y += dy / d * move;
            }
        }
        for (std::size_t index = 0; index < field.size(); ++index)
            field[index].health -= damage[index];
    }
}
inline double value(Field field, int steps) {
    advance(field, steps);
    double score = 0;
    for (const auto &actor : field) {
        double v = 0;
        if (actor.tower) {
            v = std::max(0., actor.health) / 125. + (actor.health > 0 ? (actor.king ? 65. : 12.) : 0.);
        } else if (actor.health > 0) {
            const double forward = actor.friendly ? actor.y : 32. - actor.y;
            v = actor.value * 2.2 * (.2 + .8 * actor.health / std::max(1., actor.max_health)) *
                (.75 + std::clamp(forward / 24., 0., 1.));
        }
        score += actor.friendly ? v : -v;
    }
    return score;
}
inline void deploy(Field &field, const Stats &s, cr::Id id, double x, double y, double cost,
                   bool building) {
    const int count = std::clamp(s.count.value_or(1), 1, 5);
    const double health = 4.1 * s.base_hitpoints.value_or(175);
    for (int index = 0; index < count; ++index) {
        auto actor = piece(&s, x + (index % 3 - 1) * .48, y - (index / 3) * .54, health, health,
                           cost / count, true, building);
        if (id == cr::cards::ZapMachine.id)
            actor.damage_per_second = 410.;
        if (id == cr::cards::InfernoTower.id || id == cr::cards::InfernoDragon.id)
            actor.damage_per_second = 435.;
        field.push_back(actor);
    }
}
inline double deployed(const Field &snapshot, const Stats &s, cr::Id id, double x, double y, double cost,
                       bool building, int steps, double idle) {
    Field field = snapshot;
    deploy(field, s, id, x, y, cost, building);
    return value(std::move(field), steps) - idle - cost * 2.12;
}

// Put the unspent card, the tower damage avoided and the survivors of
// the first engagement on the same elixir scale. A building cannot cross
// the bridge, so give it less credit for surviving the exchange.
struct Exchange {
    Field arrival;
    double baseline = 0., exposure = 0.;

    static double equity(const Field &field) {
        double result = 0.;
        for (const auto &u : field) {
            if (u.health <= 0.)
                continue;
            if (u.tower) {
                if (u.friendly)
                    result += u.health / 235. + (u.king ? 40. : 12.);
                continue;
            }
            const double fraction = std::min(1., u.health / std::max(1., u.max_health));
            result += (u.friendly ? 1. : -1.) * u.value * (.25 + .75 * fraction) *
                      (u.building ? .4 : 1.);
        }
        return result;
    }

    explicit Exchange(const Field &field) : arrival(field) {
        // The command must go through the queue before it can absorb hits.
        advance(arrival, 2);
        auto idle = arrival;
        advance(idle, 6);
        baseline = equity(idle);
        for (std::size_t i = 0; i < field.size(); ++i)
            if (field[i].friendly && field[i].tower)
                exposure += field[i].health - std::max(0., idle[i].health);
    }

    double bid(const Stats &stats, cr::Id id, double x, double y, double cost, bool building) const {
        auto with = arrival;
        deploy(with, stats, id, x, y, cost, building);
        advance(with, 6);
        return equity(with) - baseline - cost;
    }
};
} // namespace combat
