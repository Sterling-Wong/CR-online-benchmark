#include "campaign.hpp"

namespace {
plans::Mission mission;
s1::Ledger ledger;
s1::Screen screen;
contact::History history;
}

void init(int) { mission = {}; ledger = {}; screen = {}; history = {}; }

cr::Action decide(const cr::Observation& obs) {
    struct Capture {
        const cr::Observation& view;
        ~Capture() { history.update(view); }
    } capture{obs};
    ledger.update(obs);
    screen.update(obs);
    if (obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    if (!obs.pending_actions.empty()) {
        auto urgent = contact::in_transit(obs, history, ledger.estimate());
        if (std::holds_alternative<cr::Wait>(urgent) && mission.phase == plans::Phase::free)
            urgent = plans::join_push(obs,history,ledger);
        if (!std::holds_alternative<cr::Wait>(urgent))
            mission = {};
        return urgent;
    }
    const auto deadline = plans::Timer::now() + plans::Search::search_time(obs.entities.size());
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    if (!actions.empty() && actions.front().score >= 90.) {
        mission = {};
        return actions.front().action;
    }
    const auto field = contact::observe(obs, history);
    if (field.size() > 40) {
        mission = {};
        return !actions.empty() && actions.front().score > 0. ? actions.front().action : cr::wait();
    }
    auto finish = s1::finish::choose(board, ledger, actions, history);
    if (obs.phase == "normal" && obs.remaining_ms.value_or(180000) <= 6000) {
        auto chase = s1::forecast::last_chance(board, actions);
        if (!std::holds_alternative<cr::Wait>(chase))
            finish = chase;
    }
    auto block = screen.block(board);
    const auto options = plans::propose(board, actions, field, block, finish);
    if (options.size() < 2)
        return cr::wait();
    plans::Search search{board, obs, ledger, field, options, deadline, block, finish};
    return plans::Campaign(search, mission).decide();
}
