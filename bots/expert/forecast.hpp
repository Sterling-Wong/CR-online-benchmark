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
inline void advance(Field& field, int steps, double interval, bool deploying_last = false) {
    std::vector<double> damage(field.size());
    for (int step = 0; step < steps; ++step) {
        std::fill(damage.begin(), damage.end(), 0.);
        for (std::size_t index = 0; index < field.size(); ++index) {
            auto &actor = field[index];
            if (actor.health <= 0 || (deploying_last && index + 1 == field.size()))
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
inline double score(const Field& field) {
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
inline double value(Field field, int steps) {
    advance(field, steps, .7);
    return score(field);
}
// Compare alternative defensive cells for the chosen card. Keep the original
// unless the same alternative saves material in both approach scenarios.
inline cr::Cell refine(const cr::Observation& obs, const Field& field, const cr::Play& order,
                       const cr::Entity& threat) {
    using namespace cr::cards;
    if (field.size() > 20 || !threat.position || threat.hitpoints.value_or(0) < 450)
        return order.cell;
    const auto& mask = *obs.placements[order.slot];
    const auto id = mask.effective_card_id.value_or(mask.visible_card_id.value_or(0));
    const auto* card = find(id);
    const auto* s = find_stats(id, mask.form_code.value_or(0));
    if (!card || !s || card->kind != Kind::troop || id == Miner.id || s->buildings_only.value_or(false) ||
        s->count.value_or(1) != 1 || !s->ranked_hitpoints || !s->ranked_damage)
        return order.cell;
    const int x = (*threat.position)[0] / 1000;
    const int y = obs.own_y((*threat.position)[1]) / 1000;
    const int start = obs.own_row(order.cell[1]);
    if (y < 6 || y > 15 || std::abs(x - order.cell[0]) > 5 || start > y + 2)
        return order.cell;

    // The order takes one second to enter the arena. The deployed body
    // can be targeted during its next second of preparation.
    std::array<Field, 2> arrivals{field, field};
    for (auto& f : arrivals[1])
        if (!f.friendly)
            f.speed *= 1.2;
    for (auto& f : arrivals)
        advance(f, 2, .5);
    auto evaluate = [&](int scenario, cr::Cell cell) {
        auto f = arrivals[scenario];
        auto defender = piece(s, cell[0] + .5, obs.own_row(cell[1]) + .5,
                              *s->ranked_hitpoints, *s->ranked_hitpoints, card->base_cost, true, false);
        f.push_back(defender);
        advance(f, 2, .5, true);
        advance(f, 9, .5);
        return score(f);
    };
    const double baseline[] = {evaluate(0, order.cell), evaluate(1, order.cell)};
    const int inward = x < 9 ? 1 : -1;
    const int behind = s->range.value_or(1000) >= 3500 ? 5 : 2;
    const int line = std::clamp(y - behind, 3, 14);
    double floor = 1.6;
    cr::Cell best = order.cell;
    for (auto [col, row] : std::array<cr::Cell, 7>{{
             {x, line}, {x + 2 * inward, line}, {x - 2 * inward, line},
             {x + 4 * inward, line}, {x, line - 2}, {x + 3 * inward, line - 2},
             {x + inward, std::min(14, line + 2)}}}) {
        const cr::Cell cell{col, obs.own_row(row)};
        if (cell == order.cell || !obs.is_legal_cell(order.slot, cell[0], cell[1]))
            continue;
        const double first = evaluate(0, cell) - baseline[0];
        if (first <= floor)
            continue;
        const double minimum = std::min(first, evaluate(1, cell) - baseline[1]);
        if (minimum > floor) {
            best = cell;
            floor = minimum;
        }
    }
    return best;
}
inline double deployed(const Field &snapshot, const Stats &s, cr::Id id, double x, double y, double cost,
                       bool building, int steps, double idle) {
    Field field = snapshot;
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
    return value(std::move(field), steps) - idle - cost * 2.12;
}
} // namespace combat
