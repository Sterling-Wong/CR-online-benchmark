#pragma once
#include "forecast.hpp"

namespace expert {
// Towers normally keep firing at the first surviving target. A projectile
// and a healthy ally inside range make a short window for a second attacker.
inline std::optional<cr::Action> reinforce(const cr::Observation& obs) {
    using namespace cr::cards;
    const double elixir = obs.effective_elixir.value_or(0.);
    for (const auto& e : obs.entities)
        if (e.owner != obs.owner && e.position && e.entity_kind == "character" &&
            obs.own_y((*e.position)[1]) < 13000)
            return std::nullopt;
    double best = 0.;
    std::optional<cr::Action> selected;
    for (const auto& tower : obs.towers) {
        if (!tower.position || tower.owner == obs.owner || !tower.active.value_or(false))
            continue;
        const bool king = tower.tower_kind == "king";
        const auto projectile = king ? "KingProjectile" : "TowerPrincessProjectile";
        const bool open = obs.own_player().crowns > 0;
        if (king && !open)
            continue;
        const auto centre = *tower.position;
        bool fired = false;
        double cover = 0.;
        bool right = centre[0] > 9000;
        for (const auto& e : obs.entities) {
            if (!e.position)
                continue;
            const auto p = *e.position;
            const double d = std::hypot(p[0] - centre[0], p[1] - centre[1]);
            if (e.owner == tower.owner && e.entity_kind == "projectile" &&
                e.name == projectile && d < 7300.)
                fired = true;
            if (e.owner != obs.owner || e.entity_kind != "character" ||
                d > (king ? 7350. : 7800.) || e.hitpoints.value_or(0) <= cover)
                continue;
            cover = *e.hitpoints;
            if (king)
                right = p[0] > 9000;
        }
        if (!fired || cover < 750.)
            continue;
        const auto col = [&](int x) { return right ? 17 - x : x; };
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto& p = obs.placements[slot];
            if (!p || !obs.hand_slots[slot])
                continue;
            const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
            const auto* card = find(id);
            if (!card)
                continue;
            const double cost = p->effective_cost.value_or(card->base_cost);
            if (cost > elixir || cost > 5.)
                continue;
            auto offer = [&](int x, int y, double score) {
                const int row = obs.own_row(y);
                if (score > best && obs.is_legal_cell(slot, x, row)) {
                    best = score;
                    selected = cr::play(slot, x, row);
                }
            };
            if (!king && (id == Graveyard.id || id == GoblinBarrel.id ||
                          id == GoblinDrill.id || id == Miner.id)) {
                offer(col(id == Graveyard.id ? 1 : 3), id == GoblinDrill.id ? 23 : 25, 9.);
                continue;
            }
            if (card->kind != Kind::troop || id == Miner.id)
                continue;
            const auto* variant = find_stats(id, p->form_code.value_or(0));
            const auto& s = variant ? *variant : card->stats;
            const double speed = s.move_speed.value_or(60) / 50.;
            const double range = s.range.value_or(1200) / 1000.;
            const double dps = 1000. * s.ranked_damage.value_or(0) * std::min(5, s.count.value_or(1)) /
                               std::max(600, s.hit_speed_ms.value_or(1200));
            const bool direct = s.buildings_only.value_or(false);
            if (!direct && dps < 155. && s.count.value_or(1) == 1)
                continue;
            const double score = std::min(5., dps / 100.) + (direct ? 2. : 0.) - .42 * cost;
            if (open && (speed >= 1.8 || range >= 4.5 || direct))
                offer(col(king ? 5 : 9), 20, score + 1.);
            if (!king && (range >= 5.5 || speed >= 2.3) && (cost <= 3. || cover > 1500.))
                offer(col(3), 14, score);
        }
    }
    return selected;
}
} // namespace expert
