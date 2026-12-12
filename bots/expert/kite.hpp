#pragma once

#include "forecast.hpp"

namespace expert {
using namespace cr::cards;

// Track velocity only over adjacent public observations. A hidden unit
// returning to view must establish a fresh trajectory.
struct Footwork {
    int tick = -1;
    using Key = std::pair<int, cr::Id>;
    std::map<Key, cr::Point> previous;
    struct Crossing {
        double x, y;
        bool close;
        bool splash;
    };
    std::optional<Crossing> target;

    void observe(const cr::Observation& obs) {
        decltype(previous) next;
        target.reset();
        double worst = 0.;
        for (const auto& e : obs.entities) {
            if (e.owner == obs.owner || !e.position || e.entity_kind != "character" || airborne(e.name))
                continue;
            const Key key{e.owner, e.entity_id};
            const auto p = *e.position;
            next[key] = p;
            const auto it = previous.find(key);
            if (it == previous.end() || obs.tick <= tick || obs.tick - tick > 10)
                continue;
            const auto* s = combat::profile(e.name).stats;
            if (!s || s->range.value_or(5000) > 2000 || s->buildings_only.value_or(false) ||
                !s->targets_ground.value_or(true) || e.hitpoints.value_or(e.max_hitpoints.value_or(0)) < 600)
                continue;
            const double dt = (obs.tick - tick) / 20.;
            const double x = p[0] / 1000., y = obs.own_y(p[1]) / 1000.;
            const double vx = (p[0] - it->second[0]) / (1000. * dt);
            const double approach = (obs.own_y(it->second[1]) - obs.own_y(p[1])) / (1000. * dt);
            // A stopped attacker may already have locked onto another unit.
            // Never extrapolate a dash/jump or assume it can be redirected.
            if (approach < .45 || std::hypot(vx, approach) > 3.2 || std::abs(vx) > 1.2 ||
                std::abs(x - 9.) < 3. || y > 17.)
                continue;
            const bool close = e.name == Assassin.stats.unit || e.name.starts_with("MegaKnight");
            // Predict the location when the command reaches the arena.
            const double arrival = y - approach;
            if (arrival < (close ? 10.5 : 11.8) || arrival > (close ? 15. : 14.8))
                continue;
            const double danger = s->ranked_damage.value_or(200) / std::max(1., arrival - 8.);
            if (danger > worst) {
                worst = danger;
                target = Crossing{x + vx, arrival, close, s->splash.value_or(false)};
            }
        }
        previous.swap(next);
        tick = obs.tick;
    }

    std::optional<cr::Action> lure(const cr::Observation& obs) const {
        if (!target)
            return std::nullopt;
        const auto [x, y, close, splash] = *target;
        const bool right = x > 9.;
        const double from_edge = right ? 18. - x : x;
        for (const auto& e : obs.entities) {
            if (!e.position || e.owner != obs.owner || airborne(e.name) ||
                (e.entity_kind != "building" && e.entity_kind != "character"))
                continue;
            const double dx = (*e.position)[0] * .001 - x;
            const double dy = obs.own_y((*e.position)[1]) * .001 - y;
            if (std::hypot(dx, dy) < 5.6)
                return std::nullopt;
        }
        double best = 0.;
        std::optional<cr::Action> choice;
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto& p = obs.placements[slot];
            if (!p || !obs.hand_slots[slot])
                continue;
            const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
            const auto* card = find(id);
            if (!card || card->kind != Kind::troop || card->stats.flying.value_or(false))
                continue;
            const double cost = p->effective_cost.value_or(card->base_cost);
            if (cost > obs.effective_elixir.value_or(0.) || cost > 3. || id == Miner.id ||
                (card->stats.buildings_only.value_or(false) && id != IceGolemite.id))
                continue;
            const bool sturdy = card->stats.ranked_hitpoints.value_or(0) > 1200;
            if (cost > 2. && !sturdy)
                continue;
            const double priority = 7. - cost + (sturdy && splash ? 2. : 0.) +
                                    (id == IceGolemite.id ? 1. : 0.);
            // Ordinary melee: pull inwards at the edge of sight. Against a
            // jumper or a Bandit, land inside its minimum launch distance.
            for (int col = 3; col <= 9; ++col) {
                for (int row = 9; row <= 14; ++row) {
                    const int cx = right ? 17 - col : col, cy = obs.own_row(row);
                    if (!obs.is_legal_cell(slot, cx, cy))
                        continue;
                    const double inward = col + .5 - from_edge;
                    const double distance = std::hypot(inward, row + .5 - y);
                    if (close ? (distance > 2.6 || distance < 1.) :
                        (inward < 3.2 || distance > 5.45 || row > 12))
                        continue;
                    const double score = priority - std::abs(distance - (close ? 1.8 : 5.1)) -
                        .35 * std::abs(row + .5 - (close ? y - 1. : 10.5)) + .2 * inward;
                    if (score > best) {
                        best = score;
                        choice = cr::play(slot, cx, cy);
                    }
                }
            }
        }
        return choice;
    }
};
} // namespace expert
