#include "tactics.hpp"

namespace {
s1::Ledger ledger;
}

void init(int /*seat*/) { ledger = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    if (!obs.pending_actions.empty() || obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    return actions.empty() || actions.front().score <= 0. ? cr::wait() : actions.front().action;
}
