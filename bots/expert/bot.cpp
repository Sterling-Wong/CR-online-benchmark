#include "contact.hpp"
#include "tactics.hpp"

namespace {
s1::Ledger ledger;

cr::Action choose(const s1::Board& board, const std::vector<s1::Candidate>& actions) {
    const auto fallback = actions.empty() || actions.front().score <= 0. ? cr::wait() : actions.front().action;
    const bool fighting = std::ranges::any_of(board.lanes, [](const auto& lane) { return lane.threat != nullptr; });
    if (actions.empty() || actions.front().score >= 90. || !fighting || board.units.size() > 22)
        return fallback;

    const auto field = combat::observe(board.obs);
    constexpr int steps = 13;
    const double idle = combat::value(field, steps);
    std::array<int, cr::hand_size> placements{};
    cr::Action best = cr::wait();
    double merit = 0.;
    for (const auto& candidate : actions) {
        if (candidate.score < -1.75)
            break;
        double score = candidate.score;
        if (candidate.card && !s1::remote(candidate.card->id) && candidate.spell_damage == 0.) {
            const auto slot = std::get<cr::Play>(candidate.action).slot;
            // Two legal field placements per slot bound the contact simulation.
            if (placements[slot]++ >= 2)
                continue;
            const auto point = candidate.point;
            const bool building = candidate.card->kind == cr::cards::Kind::building;
            const auto gain = combat::deployed(field, *candidate.stats, candidate.card->id,
                                               point.x, point.y, candidate.cost, building, steps, idle);
            score += .95 * std::clamp(gain, -9., 9.);
        }
        if (score > merit) {
            merit = score;
            best = candidate.action;
        }
    }
    return best;
}
}

void init(int /*seat*/) { ledger = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    if (!obs.pending_actions.empty() || obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const s1::Board board(obs);
    return choose(board, s1::candidates(board, ledger));
}
