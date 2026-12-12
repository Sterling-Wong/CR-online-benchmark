#pragma once
#include "cards.hpp"
#include "cr_arena.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace assault {
using namespace cr::cards;

struct Choice {
    int slot;
    const Card* card;
    const Stats* stats;
    double cost;
};

inline std::optional<Choice> option(const cr::Observation& obs, int slot) {
    const auto& p = obs.placements[slot];
    if (!p || !obs.hand_slots[slot])
        return std::nullopt;
    const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
    const auto* card = find(id);
    if (!card || (card->kind != Kind::troop && id != Graveyard.id && id != GoblinBarrel.id))
        return std::nullopt;
    const auto* form = find_stats(id, p->form_code.value_or(0));
    const double cost = p->effective_cost.value_or(card->base_cost);
    if (cost > obs.effective_elixir.value_or(0.))
        return std::nullopt;
    return Choice{slot, card, form ? form : &card->stats, cost};
}

inline bool safe(const cr::Observation& obs, bool right) {
    for (const auto& unit : obs.entities) {
        if (!unit.position || unit.owner == obs.owner)
            continue;
        const int y = obs.own_y((*unit.position)[1]);
        if (unit.entity_kind == "character" && y < 17500)
            return false;
        if (unit.entity_kind == "building" && y < 23500 &&
            std::abs((*unit.position)[0] - (right ? 14500 : 3500)) < 6500)
            return false;
    }
    return true;
}

struct Plan {
    int tick = -1, gap = 0, lead_slot = -1, support_slot = -1;
    cr::Id support_id = 0;
    cr::Cell cell{};

    // The second card can use a different, still playable slot while the
    // first is queued. Discard the plan on any change in legality or risk.
    std::optional<cr::Action> follow(const cr::Observation& obs) {
        if (tick < 0)
            return std::nullopt;
        if (!safe(obs, cell[0] >= 9)) {
            tick = -1;
            return std::nullopt;
        }
        if (obs.tick < tick + gap)
            return cr::wait();
        const int started = tick;
        tick = -1;
        if (obs.tick > started + gap + 5)
            return std::nullopt;
        const auto support = option(obs, support_slot);
        if (!support || support->card->id != support_id ||
            !obs.is_legal_cell(support_slot, cell[0], cell[1]))
            return std::nullopt;
        if (!obs.pending_actions.empty()) {
            const auto& queued = obs.pending_actions.front();
            if (obs.pending_actions.size() != 1 || queued.hand_slot != lead_slot ||
                queued.requested_tick != started)
                return std::nullopt;
        }
        return cr::play(support_slot, cell[0], cell[1]);
    }

    std::optional<cr::Action> start(const cr::Observation& obs, bool right, double enemy) {
        const double elixir = obs.effective_elixir.value_or(0.);
        if (elixir < (enemy < 4. ? 6. : 7.5) || !safe(obs, right))
            return std::nullopt;
        const auto col = [&](int x) { return right ? 17 - x : x; };
        std::optional<cr::Action> selected;
        double best = 0.;
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto a = option(obs, i);
            if (!a || a->card->kind != Kind::troop || a->stats->ranked_hitpoints.value_or(0) < 1350 ||
                a->cost > 5. || a->stats->range.value_or(0) > 3000)
                continue;
            const auto first = a->card->id;
            const bool miner = first == Miner.id;
            const int x = col(miner ? 1 : 3), y = obs.own_row(miner ? 26 : 14);
            if (!obs.is_legal_cell(i, x, y))
                continue;
            for (int j = 0; j < cr::hand_size; ++j) {
                if (j == i)
                    continue;
                const auto b = option(obs, j);
                if (!b || a->cost + b->cost > elixir)
                    continue;
                const auto second = b->card->id;
                const bool remote = second == Graveyard.id || second == GoblinBarrel.id;
                const bool rush = b->stats->buildings_only.value_or(false);
                const bool swarm = b->stats->count.value_or(1) >= 3;
                if (!(remote || rush || swarm || second == Assassin.id || second == Ghost.id))
                    continue;
                if (second == IceGolemite.id || (a->stats->buildings_only.value_or(false) && rush &&
                    first != IceGolemite.id) || (miner && remote))
                    continue;
                const int bx = col(second == Graveyard.id || second == HogRider.id ? 1 : 3);
                const int by = obs.own_row(remote ? 25 : 14);
                if (!obs.is_legal_cell(j, bx, by))
                    continue;
                // Synchronize at the approach to the tower. Remote attackers
                // skip the walk, while a fast runner may overtake its cover.
                const double front = miner ? 2. : 2. + 230. / a->stats->move_speed.value_or(60);
                const double rear = remote ? 2. : 2. + 230. / b->stats->move_speed.value_or(60);
                const int delay = std::clamp(int(std::round(4. * (front - rear + .7))), 1, 9) * 5;
                double grade = (remote ? 5. : rush ? 4. : swarm ? 2. : 3.) - .25 * (a->cost + b->cost);
                if (first == RageBarbarian.id && second == Balloon.id)
                    grade += 3.;
                if (miner || first == IceGolemite.id)
                    grade += 1.;
                if (grade <= best)
                    continue;
                best = grade;
                *this = {obs.tick, delay, i, j, second, {bx, by}};
                selected = cr::play(i, x, y);
            }
        }
        return selected;
    }
};
} // namespace assault
