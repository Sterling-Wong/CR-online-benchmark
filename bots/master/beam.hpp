#pragma once
#include "forecast.hpp"

namespace s1::beam {
struct Continuation {
    const Card* card;
    const Stats* stats;
    Position point;
    double cost;
    double priority;
};

inline bool equals(const cr::Action& left, const cr::Action& right) {
    const auto* a = std::get_if<cr::Play>(&left);
    const auto* b = std::get_if<cr::Play>(&right);
    return a && b && a->slot == b->slot && a->cell == b->cell;
}

inline double regen(const Board& board) {
    return board.obs.elixir_multiplier.value_or(1.) / 2.8;
}

inline std::vector<Continuation> continuations(const Board& board, const std::vector<Candidate>& actions,
                                               const Candidate* first) {
    const int spent_slot = first ? std::get<cr::Play>(first->action).slot : -1;
    const double remaining = board.obs.effective_elixir.value_or(0.) - (first ? first->cost : 0.);
    const double available = remaining + 4.5 * regen(board);
    std::vector<Continuation> result;
    std::array<bool, cr::hand_size> seen{};
    auto consider = [&](const Card& card, const Stats& stats, Position point, double cost, double score) {
        if (card.kind == Kind::spell || remote(card.id) || cost > available || point.y >= 16.)
            return;
        if (first && lane(first->point) == lane(point) && stats.range.value_or(0) >= 3300 &&
            first->point.y > 10. && first->point.y <= 15.)
            score += .8;
        result.push_back({&card, &stats, point, cost, score});
    };
    for (const auto& candidate : actions) {
        if (!candidate.card || candidate.score < -2.)
            continue;
        const int slot = std::get<cr::Play>(candidate.action).slot;
        if (slot == spent_slot || seen[slot])
            continue;
        const auto count = result.size();
        consider(*candidate.card, *candidate.stats, candidate.point, candidate.cost, candidate.score);
        if (result.size() != count)
            seen[slot] = true;
    }
    if (first) {
        const auto* next = find(board.obs.own_player().next_card.value_or(0));
        if (next && next->kind == Kind::troop && !remote(next->id)) {
            const int side = lane(first->point);
            const double forward = first->point.y > 15. ? 11.5 : std::clamp(first->point.y - 1.5, 5.5, 12.5);
            const double score = Board::residual(board.lanes[side]) + .3 * board.lanes[side].support;
            consider(*next, *draw_stats(board.obs.own_player(),next), {lane_x(side), forward}, next->base_cost, score);
        }
    }
    std::ranges::stable_sort(result, std::greater{}, &Continuation::priority);
    if (result.size() > 1)
        result.resize(1);
    return result;
}

struct Reply {
    const Card* card = nullptr;
    Position point{};
};

// A defender can react to the revealed lane. Spending a card now removes
// that option, but also draws the public preview. Never issue the forecast
// action directly: the next real decision checks its new placement mask.
inline std::optional<Continuation> response_to(const Board& board, const Candidate* first,
                                                const Reply& rush, double budget = -1.,
                                                const Card* skip = nullptr) {
    const auto& obs = board.obs;
    const int spent = first ? std::get<cr::Play>(first->action).slot : -1;
    const double bank = obs.effective_elixir.value_or(0.) - (first ? first->cost : 0.);
    const bool flying = rush.card->stats.flying.value_or(false);
    std::optional<Continuation> best;
    const int side = lane(rush.point);
    auto assess = [&](const Card& card, const Stats& stats, double cost) {
        if (&card == skip || (budget >= 0. ? budget : bank + regen(board) * 3. - .15) < cost)
            return;
        if (card.kind == Kind::spell) {
            if (rush.card->id != GoblinBarrel.id && rush.card->id != Graveyard.id)
                return;
            if (card.id != Log.id && card.id != Arrows.id && card.id != Zap.id && card.id != Snowball.id &&
                card.id != BarbLog.id && card.id != Poison.id)
                return;
            const double grade = (card.id == Poison.id && rush.card->id == Graveyard.id ? 1150. : 600.) / cost;
            const Position aim{rush.point.x,card.id == Log.id || card.id == BarbLog.id ? 4.5 : rush.point.y};
            if (!best || grade > best->priority)
                best = Continuation{&card,&stats,aim,cost,grade};
            return;
        }
        const bool building = card.kind == Kind::building;
        if (remote(card.id) || card.id == ElixirCollector.id ||
            (!building && (stats.buildings_only.value_or(false) ||
             (flying && !stats.targets_air.value_or(false)))))
            return;
        const double dps = flying && !stats.targets_air.value_or(false) ? 0. :
                           hit_rate(stats) * std::min(4, stats.count.value_or(1));
        const double grade = (dps + (building ? 290. : 0.)) / (cost + .75);
        if (best && best->priority >= grade)
            return;
        const bool ranged = stats.range.value_or(0) >= 3500;
        const Position point = remote(rush.card->id) ? Position{lane_x(side),7.5} :
                               building ? Position{side ? 10.5 : 7.5, 10.5} :
                               Position{lane_x(side) + (side ? -1. : 1.), ranged ? 8.5 : 11.5};
        best = Continuation{&card, &stats, point, cost, grade};
    };
    for (int i = 0; i < cr::hand_size; ++i) {
        const auto& p = obs.placements[i];
        if (i == spent)
            continue;
        if (!p)
            continue;
        if (!obs.hand_slots[i] && p->effective_cost.value_or(0.) <= obs.effective_elixir.value_or(0.))
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card)
            continue;
        const auto* stats = find_stats(id, p->form_code.value_or(0));
        assess(*card, stats ? *stats : card->stats, p->effective_cost.value_or(card->base_cost));
    }
    if (first)
        if (const auto* next = find(obs.own_player().next_card.value_or(0)); next && next->id != Mirror.id)
            assess(*next, *draw_stats(obs.own_player(),next), next->base_cost);
    return best;
}

}  // namespace s1::beam
