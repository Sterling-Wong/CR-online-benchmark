// Master keeps the wide strategic candidate set and evaluates live
// exchanges with a self-contained copy of the public contact model.
#include "beam.hpp"
#include "screen.hpp"
#include "decision.hpp"

namespace {
s1::Ledger ledger;
s1::Screen screen;
contact::History history;
strategy::PublicCycle cycle;

struct Belief {
    double enemy_elixir;
    int enemy_plays;
    const std::map<cr::Id, int>& last_seen;
};

bool needs_long_view(const s1::Board& board, const std::vector<s1::Candidate>& choices) {
    if (board.obs.remaining_ms.value_or(180000) <= 6000 ||
        s1::forecast::vulnerable_tower(board, ledger))
        return true;
    for (const auto& lane : board.lanes) {
        if (!lane.threat)
            continue;
        const auto& threat = *lane.threat;
        if (threat.entity->entity_kind == "building" && threat.point.y > 16.)
            return true;
        // Once heavyweight melee has reached a tower, the next
        // activation frame can decide a full crown. The strategic
        // search can also cycle into the visible next card.
        if (lane.own && lane.own->position && threat.stats && threat.stats->range.value_or(0) <= 2000 &&
            threat.health > 3000. &&
            s1::distance_squared(threat.point, s1::position(board.obs, *lane.own->position)) < 16.)
            return true;
        // A ground-only pull against an air wave depends on how far
        // the carrier travels after the initial engagement.
        if (threat.flying && std::ranges::none_of(choices, [](const auto& c) {
                return c.stats && c.stats->targets_air.value_or(false);
            }))
            return true;
    }
    return false;
}
}

void init(int /*seat*/) { ledger = {}; screen = {}; history = {}; cycle = {}; }

cr::Action decide(const cr::Observation& obs) {
    struct Capture {
        const cr::Observation& view;
        ~Capture() { history.update(view); }
    } capture{obs};
    ledger.update(obs);
    screen.update(obs);
    cycle.update(obs);
    if (obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    if (!obs.pending_actions.empty())
        return contact::in_transit(obs, history, ledger.estimate());
    const auto deadline = s1::forecast::Clock::now() + std::chrono::milliseconds(8);
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    if (!actions.empty() && actions.front().score >= 90.)
        return actions.front().action;
    if (auto block = screen.block(board))
        return *block;
    if (!needs_long_view(board, actions)) {
        const Belief belief{ledger.estimate(), ledger.plays, ledger.seen};
        auto order = contact::respond(obs, history, belief, std::nullopt);
        if (!order)
            order = s1::forecast::choose(board, ledger, actions);
        return strategy::decide(board, cycle, ledger, actions, history, *order, deadline);
    }
    auto baseline = s1::forecast::choose(board, ledger, actions);
    return s1::beam::choose(board, ledger, actions, std::move(baseline), deadline);
}
