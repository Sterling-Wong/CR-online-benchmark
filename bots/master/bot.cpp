#include "beam.hpp"

namespace {
s1::Ledger ledger;
}

void init(int /*seat*/) { ledger = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    if (!obs.pending_actions.empty() || obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const auto deadline = s1::forecast::Clock::now() + std::chrono::milliseconds(9);
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    if (auto block = s1::forecast::intercept(board, actions, deadline - std::chrono::milliseconds(7)))
        return *block;
    auto baseline = s1::forecast::choose(board, ledger, actions);
    return s1::beam::choose(board, ledger, actions, std::move(baseline), deadline);
}
