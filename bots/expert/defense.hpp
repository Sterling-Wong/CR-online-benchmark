#pragma once

#include "spells.hpp"

namespace expert {
struct Approach {
    const cr::Entity* lead = nullptr;
    double x = 0., y = 0., eta = 100.;
    double demand = 0., cover = 0.;
    int count = 0;
    bool flying = false, direct = false, splash = false;

    double risk() const {
        return (demand - cover) / (1. + .2 * eta);
    }
};

inline double dps(const Stats& stats) {
    return 1000. * stats.ranked_damage.value_or(150) / std::max(650, stats.hit_speed_ms.value_or(1200));
}

// Estimate the next contact independently on each side. Count a defender
// only if it can engage the lead unit before that unit reaches our tower.
inline Approach approach(const cr::Observation& obs) {
    std::array<Approach, 2> lanes;
    for (const auto& e : obs.entities) {
        if (!e.position || e.owner == obs.owner || e.entity_kind != "character")
            continue;
        const double x = (*e.position)[0] / 1000., y = obs.own_y((*e.position)[1]) / 1000.;
        if (y > 19.)
            continue;
        const auto* s = combat::profile(e.name).stats;
        const double speed = s ? std::max(.6, s->move_speed.value_or(60) / 50.) : 1.2;
        const double range = s ? s->range.value_or(1200) / 1000. : 1.2;
        const double eta = std::max(0., (y - 7.6 - range) / speed);
        if (eta > 5.8)
            continue;
        const int hp = e.hitpoints.value_or(e.max_hitpoints.value_or(500)) + e.shield.value_or(0);
        if (hp <= 0)
            continue;
        auto& lane = lanes[x >= 9.];
        const bool direct = s && s->buildings_only.value_or(false);
        const double weight = std::min(4., hp / 900.) + std::min(2.5, (s ? dps(*s) : 150.) / 250.);
        lane.demand += weight * (direct ? 1.35 : 1.) * std::min(1., hp / 350.);
        ++lane.count;
        if (eta < lane.eta || (direct && !lane.direct && eta < lane.eta + 1.)) {
            lane.lead = &e;
            lane.x = x;
            lane.y = y;
            lane.eta = eta;
            lane.flying = airborne(e.name);
            lane.direct = direct;
            lane.splash = s && s->splash.value_or(false);
        }
    }
    for (auto& lane : lanes) {
        if (!lane.lead)
            continue;
        for (const auto& e : obs.entities) {
            if (!e.position || e.owner != obs.owner ||
                (e.entity_kind != "character" && e.entity_kind != "building"))
                continue;
            const auto* s = combat::profile(e.name).stats;
            const bool building = e.entity_kind == "building";
            const double x = (*e.position)[0] / 1000., y = obs.own_y((*e.position)[1]) / 1000.;
            const double range = s ? s->range.value_or(1200) / 1000. : 1.2;
            if (y > 16. || std::abs(x - lane.x) > std::max(4., range + 1.) ||
                std::abs(y - lane.y) > range + 3. + lane.eta * 1.5)
                continue;
            if (lane.flying && (!s || !s->targets_air.value_or(false)) && !building)
                continue;
            const double hp = e.hitpoints.value_or(e.max_hitpoints.value_or(500));
            lane.cover += std::min(2.5, hp / (lane.direct && !building ? 2600. : 900.)) +
                (s && !s->buildings_only.value_or(false) ? dps(*s) / 180. : 0.);
        }
    }
    return lanes[1].risk() > lanes[0].risk() ? lanes[1] : lanes[0];
}

inline cr::Action intercept(const cr::Observation& obs, const Approach& lane, double elixir) {
    double best = 0.;
    cr::Action answer = cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > elixir)
            continue;
        const auto* variant = find_stats(id, p->form_code.value_or(0));
        const Stats& s = variant ? *variant : card->stats;
        if (card->kind == Kind::spell) {
            auto cast = spell_cast(obs, slot, *card, s, cost);
            if (cast && 1.5 + cast->value > best) {
                best = 1.5 + cast->value;
                answer = cr::play(slot, cast->cell[0], cast->cell[1]);
            }
            continue;
        }
        const bool building = card->kind == Kind::building;
        if (id == ElixirCollector.id || id == GoblinDrill.id || id == Miner.id ||
            s.buildings_only.value_or(false) || (lane.flying && !s.targets_air.value_or(false) &&
            !(building && lane.direct && lane.eta > 1.)))
            continue;
        const double sign = lane.x < 9. ? 1. : -1.;
        const double range = s.range.value_or(1000) / 1000.;
        const double hp = s.ranked_hitpoints.value_or(500);
        const int bodies = std::min(6, s.count.value_or(1));
        double x = lane.x, y = std::clamp(lane.y - 2., 3., 12.);
        if (building) {
            x = 9. - 1.5 * sign;
            y = 10.5;
        } else if (range >= 3.5) {
            x += 2.5 * sign;
            y = std::clamp(lane.y - range - 1.5, 3.5, 9.5);
        } else if (!lane.direct && !s.flying.value_or(false) && lane.y > 10.) {
            x += 2. * sign;
            y = std::clamp(lane.y - 2.5, 9., 11.5);
        }
        const auto cells = obs.legal_cells(slot);
        if (cells.empty())
            continue;
        const auto distance = [&](cr::Cell c) {
            return std::hypot(c[0] + .5 - x, obs.own_row(c[1]) + .5 - y);
        };
        const auto cell = std::ranges::min_element(cells, {}, distance);
        const double reach = std::hypot((*cell)[0] + .5 - lane.x, obs.own_row((*cell)[1]) + .5 - lane.y);
        if (distance(*cell) > 4. && reach > range + 1.)
            continue;
        const bool fragile = hp <= 500. && range < 3.;
        double strength = std::min(4., dps(s) * bodies / 180.) + std::min(2., hp * bodies / 1250.);
        if (id == InfernoDragon.id || id == InfernoTower.id)
            strength += 2.5;
        if (lane.splash && fragile)
            strength *= .25;
        if (lane.count >= 2 && s.splash.value_or(false))
            strength += 1.8;
        if (building && lane.direct && lane.eta > 1.)
            strength += 4.;
        if (range >= 3.5 && !building)
            strength += .8;
        const double score = 2. + strength - cost * .65 - distance(*cell) * .28;
        if (score > best) {
            best = score;
            answer = cr::play(slot, (*cell)[0], (*cell)[1]);
        }
    }
    return answer;
}
} // namespace expert
