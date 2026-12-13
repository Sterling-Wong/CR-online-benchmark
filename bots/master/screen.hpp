#pragma once
#include "tactics.hpp"

namespace s1 {
// Watch only announced bridge deployments. A hidden attacker creates a
// short-lived risk on a lane, never an extra visible entity in the forecast.
struct Screen {
    struct Arrival {
        int tick = 0;
        cr::Id id = 0;
        double entry = 0.;
    };
    std::array<Arrival, 2> arrivals{};
    cr::Id sequence = 0;
    std::vector<std::string> seen;

    void update(const cr::Observation& obs) {
        for (const auto& e : obs.events) {
            if (e.seq <= sequence)
                continue;
            sequence = e.seq;
            if (e.owner != 1 - obs.owner || !e.position || !e.card_id ||
                (e.event_type != "action_executed" && e.event_type != "action_position_revealed"))
                continue;
            const auto id = *e.card_id;
            if (id != Ghost.id && id != Assassin.id && id != MegaKnight.id &&
                id != Prince.id && id != DarkPrince.id && id != AngryBarbarians.id)
                continue;
            const auto& native = e.data.get("native_event_id");
            if (!native.is_null()) {
                auto key = native.as<std::string>();
                if (std::ranges::find(seen,key) != seen.end()) continue;
                seen.push_back(std::move(key));
            }
            const auto p = position(obs, *e.position);
            if (p.y >= 17. && p.y <= 20. && std::abs(p.x - 9.) >= 2.)
                arrivals[lane(p)] = {e.tick, id, p.y};
        }
    }

    std::optional<cr::Action> block(const Board& board) {
        const auto& obs = board.obs;
        for (int side = 0; side < 2; ++side) {
            auto& a = arrivals[side];
            if (!a.id)
                continue;
            const double elapsed = (obs.tick - a.tick) / 20.;
            if (elapsed > 3.75 || !board.lanes[side].own || board.lanes[side].own->tower_kind == "king") {
                a = {};
                continue;
            }
            const bool ghost = a.id == Ghost.id;
            const bool dash = a.id == Assassin.id || a.id == MegaKnight.id;
            const bool group = a.id == AngryBarbarians.id;
            const auto* attack = find(a.id);
            const double speed = attack->stats.move_speed.value_or(60) / 50.;
            // Approximate where the attacker will be after one second of
            // command latency. Its own initial deployment also costs a second.
            double y = a.entry - elapsed * speed;
            bool covered = false, visible = false;
            for (const auto& u : board.units) {
                if (std::abs(u.point.x - lane_x(side)) > 4.5)
                    continue;
                if (u.entity->owner == obs.owner) {
                    if (!u.flying && u.point.y >= 8. && u.point.y < 19.)
                        covered = true;
                } else if (u.entity->name.starts_with(attack->stats.unit)) {
                    visible = true;
                    y = std::min(y, u.point.y - speed);
                }
            }
            if (covered || (board.lanes[1-side].threat && board.lanes[1-side].threat->point.y < 11.)) {
                a = {};
                continue;
            }
            if ((!visible && !ghost) || y > (dash ? 16. : 15.5) || y < 10.5)
                continue;
            const Position aim{side ? (dash ? 13.5 : 11.5) : (dash ? 4.5 : 6.5),
                               dash ? std::clamp(y - 1.5, 9.5, 14.5) : 11.5};
            double best = 0.;
            std::optional<cr::Action> play;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                const auto& p = obs.placements[slot];
                if (!obs.hand_slots[slot] || !p)
                    continue;
                const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
                const auto* c = find(id);
                if (!c || c->kind != Kind::troop || remote(id))
                    continue;
                const auto& s = c->stats;
                const double cost = p->effective_cost.value_or(c->base_cost);
                const int bodies = s.count.value_or(1);
                const bool durable = s.ranked_hitpoints.value_or(0) >= 1450;
                if (cost > obs.effective_elixir.value_or(0.) || cost > (group ? 6. : 4.) ||
                    s.flying.value_or(false) || (s.buildings_only.value_or(false) && id != IceGolemite.id) ||
                    (!durable && bodies < 2 && cost > 1.))
                    continue;
                const auto cell = nearest(obs, obs.legal_cells(slot), aim, 1.3);
                if (!cell)
                    continue;
                const auto point = cell_position(obs, *cell);
                const double r = std::sqrt(distance_squared(point, {lane_x(side), y}));
                if (r > (dash ? 2.9 : 5.35))
                    continue;
                const double score = 4. - cost + (durable ? 2. : 0.) +
                    (group && s.splash.value_or(false) ? 3. : 0.) +
                    (bodies >= 3 && !attack->stats.splash.value_or(false) ? 3. : 0.);
                if (score > best) {
                    best = score;
                    play = cr::play(slot, (*cell)[0], (*cell)[1]);
                }
            }
            if (play) {
                a = {};
                return play;
            }
        }
        return std::nullopt;
    }
};
} // namespace s1
