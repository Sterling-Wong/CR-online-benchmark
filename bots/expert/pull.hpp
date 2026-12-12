#pragma once
#include "forecast.hpp"

namespace expert {
// A runner first seen at the bridge may already be in tower range by
// the time a defender ordered on our half has finished deploying.
inline std::optional<cr::Action> stop_rush(const cr::Observation& obs) {
    using namespace cr::cards;
    const cr::Entity* runner = nullptr;
    double first_hit = 5.;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner || !e.position || e.entity_kind != "character")
            continue;
        const auto* s = combat::profile(e.name).stats;
        if (!s || !s->buildings_only.value_or(false) || s->move_speed.value_or(0) < 80)
            continue;
        const double y = obs.own_y((*e.position)[1]) / 1000.;
        if (y < 10. || y > 18.)
            continue;
        const double eta = (y - 8. - s->range.value_or(1000) / 1000.) * 50. / *s->move_speed;
        if (eta < first_hit) {
            first_hit = eta;
            runner = &e;
        }
    }
    if (!runner)
        return std::nullopt;
    const double x = (*runner->position)[0] / 1000.;
    const bool right = x >= 9.;
    const bool flying = airborne(runner->name);
    for (const auto& unit : obs.entities) {
        if (unit.owner != obs.owner || !unit.position)
            continue;
        const double dx = std::abs((*unit.position)[0] / 1000. - x);
        const double y = obs.own_y((*unit.position)[1]) / 1000.;
        if (unit.entity_kind == "building" && dx < 6.5 && y > 7. && y < 15.)
            return std::nullopt;
        const auto* s = combat::profile(unit.name).stats;
        if (s && !s->buildings_only.value_or(false) && (!flying || s->targets_air.value_or(false)) &&
            dx < 3. && y > 6. && y < 14. && unit.hitpoints.value_or(500) > 350)
            return std::nullopt;
    }

    const double elixir = obs.effective_elixir.value_or(0.);
    double best = 0.;
    std::optional<cr::Action> result;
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
        auto offer = [&](int col, int row, double score) {
            const int cx = right ? 17 - col : col;
            if (score > best && obs.is_legal_cell(slot, cx, obs.own_row(row))) {
                result = cr::play(slot, cx, obs.own_row(row));
                best = score;
            }
        };
        if (card->kind == Kind::building && id != Xbow.id && id != Mortar.id &&
            id != GoblinDrill.id && id != ElixirCollector.id && first_hit > 1.5) {
            const int col = std::min(x, 18. - x) < 2.5 ? 7 : 8;
            offer(col, id == Tesla.id ? 10 : 9, 20. - cost);
            offer(7, 10, 19. - cost);
            continue;
        }
        const auto* variant = find_stats(id, p->form_code.value_or(0));
        const auto& s = variant ? *variant : card->stats;
        if (card->kind != Kind::troop || s.buildings_only.value_or(false) || id == Miner.id ||
            (flying && !s.targets_air.value_or(false)))
            continue;
        const double dps = 1000. * s.ranked_damage.value_or(0) * std::min(5, s.count.value_or(1)) /
                           std::max(500, s.hit_speed_ms.value_or(1200));
        double score = std::min(9., dps / 85.) - .55 * cost;
        if (id == IceSpirits.id || id == ElectroSpirit.id)
            score += 1.3;
        const bool ranged = s.range.value_or(0) >= 3500;
        offer(ranged ? 5 : 3, ranged ? 9 : 10, score);
        offer(3, 9, score - .1);
    }
    return result;
}
} // namespace expert
