#include "beam.hpp"
#include "screen.hpp"

namespace {
s1::Ledger ledger;
s1::Screen screen;
}

void init(int /*seat*/) { ledger = {}; screen = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    screen.update(obs);
    if (obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const auto deadline = s1::forecast::Clock::now() + std::chrono::milliseconds(9);
    const s1::Board board(obs);
    if (!obs.pending_actions.empty())
        return s1::beam::reinforce(board, deadline);
    const auto actions = s1::candidates(board, ledger);
    if (actions.empty() || actions.front().score < 90.) {
        if (auto block = screen.block(board))
            return *block;
    }
    auto baseline = s1::forecast::choose(board, ledger, actions);
    return s1::beam::choose(board, ledger, actions, std::move(baseline), deadline);
}
