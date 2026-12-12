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

inline bool supported(const Candidate& action) {
    if (!action.card)
        return false;
    const auto id = action.card->id;
    return action.spell_damage <= 0. ||
           (id != Lightning.id && id != Freeze.id && id != Tornado.id && id != Rage.id && id != RoyalDelivery.id);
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
            consider(*next, next->stats, {lane_x(side), forward}, next->base_cost, score);
        }
    }
    std::ranges::stable_sort(result, std::greater{}, &Continuation::priority);
    if (result.size() > 1)
        result.resize(1);
    return result;
}

inline const Card* rush_reply(const Ledger& ledger) {
    if (ledger.upper < 3.)
        return nullptr;
    const Card* reply = nullptr;
    double best = 0.;
    for (const auto& [id, _] : ledger.seen) {
        const auto* card = find(id);
        if (!card || card->kind != Kind::troop || remote(id) || ledger.out_of_cycle(id) ||
            card->base_cost > ledger.upper || !card->stats.buildings_only.value_or(false) ||
            card->stats.move_speed.value_or(0) < 80)
            continue;
        const double score = card->stats.ranked_damage.value_or(130) * std::min(3, card->stats.count.value_or(1)) /
                             std::max(1, card->base_cost);
        if (score > best) {
            best = score;
            reply = card;
        }
    }
    return reply;
}

struct Reply {
    const Card* card = nullptr;
    Position point{};
};

inline std::optional<double> line(const Board& board, const forecast::Field& initial, const Candidate* first,
                                  const Continuation* next, Reply response, forecast::Deadline deadline) {
    constexpr int horizon_steps = 21;
    const double elixir = board.obs.effective_elixir.value_or(0.);
    const double spent = first ? first->cost : 0.;
    const double rate = regen(board);
    constexpr double reserve_window = 4.5;
    double future = std::min(10., elixir - spent + reserve_window * rate);
    const Candidate* cast = first && first->spell_damage > 0. ? first : nullptr;
    auto field = initial;
    if (first && !forecast::apply(field, *first))
        return std::nullopt;
    if (next) {
        const double delay = std::max(first ? 1.3 : .8, (spent + next->cost + .15 - elixir) / rate);
        const double available = std::min(10., elixir - spent + delay * rate);
        if (delay > reserve_window || available < next->cost)
            return std::nullopt;
        future = std::min(10., available - next->cost + (reserve_window - delay) * rate);
        forecast::deploy(field, *next->stats, next->card->id, next->point, next->cost, true,
                         next->card->kind == Kind::building, delay + forecast::deployment_time(next->card->id),
                         delay + forecast::queue_seconds);
    }
    if (response.card) {
        const auto& card = *response.card;
        constexpr double reaction = .65;
        forecast::deploy(field, card.stats, card.id, response.point, card.base_cost,
                         false, card.kind == Kind::building, reaction + forecast::deployment_time(card.id),
                         reaction + forecast::queue_seconds);
    }
    const auto score = forecast::value(std::move(field), board, deadline, horizon_steps, cast);
    if (!score)
        return std::nullopt;
    return *score + 1.08 * future;
}

inline cr::Action choose(const Board& board, const Ledger& ledger, const std::vector<Candidate>& actions,
                         cr::Action baseline, forecast::Deadline deadline) {
    if (actions.empty() || board.units.size() > 22 || actions.front().score >= 90. ||
        std::holds_alternative<cr::ActivateAbility>(baseline) || forecast::Clock::now() >= deadline)
        return baseline;
    const double elixir = board.obs.effective_elixir.value_or(0.);
    if (elixir < 3. || (board.units.empty() && elixir < 7.9))
        return baseline;

    const auto* vulnerable = forecast::vulnerable_tower(board, ledger);
    const auto accepted = [&](const Candidate& c) {
        return supported(c) && forecast::preserves_reserve(board, vulnerable, c);
    };
    std::vector<const Candidate*> alternatives{nullptr};
    const Candidate* incumbent = nullptr;
    for (const auto& candidate : actions)
        if (equals(candidate.action, baseline)) {
            if (!accepted(candidate))
                return baseline;
            incumbent = &candidate;
            alternatives.insert(alternatives.begin(), incumbent);
            break;
        }
    std::array<bool, cr::hand_size> seen{};
    if (incumbent)
        seen[std::get<cr::Play>(incumbent->action).slot] = true;
    for (const auto& candidate : actions) {
        if (alternatives.size() >= 4 || candidate.score < -1.5)
            break;
        if (!accepted(candidate))
            continue;
        const int slot = std::get<cr::Play>(candidate.action).slot;
        if (!seen[slot]) {
            alternatives.push_back(&candidate);
            seen[slot] = true;
        }
    }

    if (incumbent && alternatives.size() < 5) {
        const int root_slot = std::get<cr::Play>(incumbent->action).slot;
        for (const auto& candidate : actions) {
            if (accepted(candidate) && std::get<cr::Play>(candidate.action).slot == root_slot &&
                lane(candidate.point) != lane(incumbent->point) && candidate.score >= incumbent->score - 2.) {
                alternatives.push_back(&candidate);
                break;
            }
        }
    }

    const auto* rush = rush_reply(ledger);
    // Without a credible response the second ply assumes a passive rival.
    // Keep the one-step choice, which already models observed counters.
    if (!rush)
        return baseline;
    const auto initial = forecast::observe(board);
    const std::array replies{
        Reply{rush, {lane_x(0), 17.5}},
        Reply{rush, {lane_x(1), 17.5}},
    };
    const Candidate* selected = incumbent;
    double best = -1e9, incumbent_score = -1e9;
    for (const auto* candidate : alternatives) {
        if (forecast::Clock::now() >= deadline)
            break;
        const auto options = continuations(board, actions, candidate);
        auto minimax = [&](const Continuation* next) -> std::optional<double> {
            const auto free = line(board, initial, candidate, next, {}, deadline);
            if (!free)
                return std::nullopt;
            double guarded = *free;
            for (std::size_t i = 0; i < replies.size(); ++i) {
                const auto rebuttal = line(board, initial, candidate, next, replies[i], deadline);
                if (!rebuttal)
                    return std::nullopt;
                // Compare every root against the same opposite-seat rushes.
                // Subtracting a separate waiting line erases the damage cost of an uncovered lane.
                guarded = std::min(guarded, *rebuttal);
            }
            return .50 * *free + .50 * guarded;
        };
        auto best_line = minimax(nullptr);
        if (!best_line)
            break;
        for (const auto& extension : options) {
            const auto score = minimax(&extension);
            if (!score)
                break;
            *best_line = std::max(*best_line, *score);
        }

        double score = *best_line;
        if (candidate) {
            score += .35 * std::clamp(candidate->score, -3., 8.);
            const double left = elixir - candidate->cost;
            if (ledger.plays == 0 && candidate->point.y > 12. && candidate->point.y < 16. && candidate->cost >= 5.)
                score -= 1.6 * std::max(0., 4. - left);
        }
        if (candidate == incumbent)
            incumbent_score = score;
        if (score > best) {
            best = score;
            selected = candidate;
        }
    }
    if (incumbent_score < -1e8 || best < incumbent_score + 1.15)
        return baseline;
    return selected ? selected->action : cr::wait();
}

// Revisit a defensive order just before execution. The published balance
// already reserves its cost. Compare a cheap second hand slot with letting
// the queued defender handle the wave alone.
inline cr::Action reinforce(const Board& board, forecast::Deadline deadline) {
    const auto& obs = board.obs;
    if (obs.pending_actions.size() != 1 || board.units.size() > 22)
        return cr::wait();
    const auto& first = obs.pending_actions.front();
    const auto* lead = find(first.card_id.value_or(0));
    if (!lead || lead->base_cost < 3 || first.owner != obs.owner || first.status != "queued" || first.kind != "play_card" ||
        !first.hand_slot || !first.target_grid || first.expected_execution_tick <= obs.tick ||
        obs.tick - first.requested_tick < 15 || lead->kind == Kind::spell || remote(lead->id) ||
        lead->stats.buildings_only.value_or(false))
        return cr::wait();
    const auto point = cell_position(obs, *first.target_grid);
    if (point.y > 14.5)
        return cr::wait();
    const auto under_attack = std::ranges::any_of(board.lanes, [](const Lane& side) {
        return side.threat && side.threat->point.y < 16. && side.danger >= 1.5;
    });
    if (!under_attack)
        return cr::wait();

    auto field = forecast::observe(board);
    const double wait = (first.expected_execution_tick - obs.tick) / 20.;
    forecast::deploy(field, lead->stats, lead->id, point, lead->base_cost, true,
                     lead->kind == Kind::building, wait + forecast::deployment_time(lead->id) -
                     forecast::queue_seconds, wait);
    constexpr int window = 15;
    const auto idle = forecast::value(field, board, deadline, window);
    if (!idle || *idle == forecast::finish_value)
        return cr::wait();

    cr::Action selected = cr::wait();
    double best = 1.5;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (slot == first.hand_slot || !obs.hand_slots[slot] || !p)
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card || card->kind != Kind::troop || remote(id))
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > 2. || cost > obs.effective_elixir.value_or(0.))
            continue;
        const auto* stats = find_stats(id, p->form_code.value_or(0));
        if (!stats)
            stats = &card->stats;
        const auto cells = obs.legal_cells(slot);
        for (const auto& side : board.lanes) {
            if (!side.threat || side.threat->point.y >= 16. ||
                (side.threat->flying && !stats->targets_air.value_or(false)))
                continue;
            const auto enemy = side.threat->point;
            const double y = std::clamp(enemy.y - 2.5, 4.5, 13.5);
            for (Position spot : {Position{enemy.x, y}, Position{(enemy.x + 9.) * .5, y}, point}) {
                const auto cell = nearest(obs, cells, spot, 1.5);
                if (!cell)
                    continue;
                auto together = field;
                forecast::deploy(together, *stats, id, cell_position(obs, *cell), cost, true, false,
                                 forecast::deployment_time(id), forecast::queue_seconds);
                const auto after = forecast::value(std::move(together), board, deadline, window);
                if (!after)
                    return selected;
                const double gain = *after - *idle - cost;
                if (gain > best) {
                    best = gain;
                    selected = cr::play(slot, (*cell)[0], (*cell)[1]);
                }
            }
        }
    }
    return selected;
}
}  // namespace s1::beam
