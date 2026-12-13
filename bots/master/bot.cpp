#include "strategy.hpp"

namespace {
strategy::Contingency plan;
s1::Ledger ledger;
s1::Screen screen;
contact::History history;
}

void init(int) { plan = {}; ledger = {}; screen = {}; history = {}; }

cr::Action decide(const cr::Observation& obs) {
    const auto stop = strategy::Timer::now() + std::chrono::milliseconds(8);
    ledger.update(obs);
    screen.update(obs);
    const strategy::World world(obs,ledger,history);
    auto action = strategy::Planner{world,plan,stop}.decide(screen,history);
    history.update(obs);
    return action;
}
