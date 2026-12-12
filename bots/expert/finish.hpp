#pragma once
#include "defense.hpp"

namespace expert {
// Once a tower falls the newly legal forward cells let a second wave
// reach the King before a bridge reinforcement could get there.
inline std::optional<cr::Action> exploit_open_lane(const cr::Observation& obs, const Approach& incoming,
                                                   double elixir) {
    if (obs.own_player().crowns < 1)
        return std::nullopt;
    // A destroyed tower can disappear from observations. The replay
    // renderer reconstructs that row, so only count the surviving towers.
    int side = -1, king_hp = 0, other_hp = 0;
    for (const auto& t : obs.towers) {
        if (t.owner == obs.owner || !t.position)
            continue;
        if (t.tower_kind == "king")
            king_hp = t.hitpoints.value_or(7728);
        else if (t.active.value_or(false)) {
            side = (*t.position)[0] < 9000 ? 1 : 0;
            other_hp = t.hitpoints.value_or(4858);
        }
    }
    if (side < 0 || king_hp <= 0 || king_hp > other_hp)
        return std::nullopt;
    const bool urgent = obs.phase == "overtime" || obs.remaining_ms.value_or(180000) < 16000;
    const bool ahead = std::ranges::any_of(obs.players, [&](const cr::Player& player) {
        return player.owner != obs.owner && obs.own_player().crowns > player.crowns;
    });
    if (incoming.lead && incoming.risk() > 1.5 && incoming.eta < 2. &&
        (urgent || ahead))
        return std::nullopt;
    double support = 0.;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner && e.position && e.entity_kind == "character" &&
            obs.own_y((*e.position)[1]) > 17000 && ((*e.position)[0] > 9000) == side)
            support += e.hitpoints.value_or(e.max_hitpoints.value_or(350));
    }
    const bool inner = other_hp > 0 && (other_hp < 1800 || (urgent && king_hp > other_hp + 1500));
    const bool connected = support >= 800;
    const int col = inner ? (side ? 9 : 8) : (side ? 13 : 4);
    double best = 0.;
    std::optional<cr::Action> answer;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card || card->kind != Kind::troop || id == Miner.id)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > elixir || (!connected && elixir < 5.5 && !urgent))
            continue;
        const auto* form = find_stats(id, p->form_code.value_or(0));
        const auto& stats = form ? *form : card->stats;
        const double hp = stats.ranked_hitpoints.value_or(500);
        const double bodies = std::min(6, stats.count.value_or(1));
        if (!connected && hp < 500 && elixir < 8. && !stats.buildings_only.value_or(false))
            continue;
        double score = std::min(4., bodies * dps(stats) / 160.);
        if (stats.buildings_only.value_or(false))
            score += 2.;
        if (p->form_code.value_or(0) > 0)
            score += .8;
        if (!connected)
            score += std::min(4., hp / 850.);
        else if (stats.range.value_or(0) >= 3000 || stats.flying.value_or(false) || bodies >= 3.)
            score += 2.;
        score -= .22 * cost;
        for (int offset : {0, -1, 1, -2, 2}) {
            const int x = col + offset, y = obs.own_row(20);
            if (!obs.is_legal_cell(slot, x, y))
                continue;
            if (score > best) {
                best = score;
                answer = cr::play(slot, x, y);
            }
            break;
        }
    }
    return answer;
}
} // namespace expert
