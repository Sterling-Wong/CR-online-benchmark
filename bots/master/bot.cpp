#include "beam.hpp"

namespace {
s1::Ledger ledger;

// On a quiet board the short forecast only sees the first few seconds
// of an unanswered push. Keep the option to respond until close to cap.
bool bank_elixir(const s1::Board& board, const std::vector<s1::Candidate>& actions) {
    const auto& obs = board.obs;
    if (board.late || !obs.entities.empty() ||
        obs.effective_elixir.value_or(0.) >= 9.5 - .4 * obs.elixir_multiplier.value_or(1.) ||
        ledger.upper < 5. || (!actions.empty() && actions.front().score >= 90.))
        return false;
    return true;
}
}

void init(int /*seat*/) { ledger = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    if (!obs.pending_actions.empty() || obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const auto deadline = s1::forecast::Clock::now() + std::chrono::milliseconds(9);
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    if (bank_elixir(board, actions))
        return cr::wait();
    auto baseline = s1::forecast::choose(board, ledger, actions);
    return s1::beam::choose(board, ledger, actions, std::move(baseline), deadline);
}
