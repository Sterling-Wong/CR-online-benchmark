#include "beam.hpp"

namespace {
s1::Ledger ledger;

// A plan is a proposal, not another queued action. Only the public execution
// event arms the follow-up. All masks and threats are read again on each tick.
struct Sequence {
    cr::Id lead, follow;
    int first_x, first_y, next_x, next_y;
    int spacing; // ticks between executions, including the second input delay
};
using namespace cr::cards;
constexpr std::array combinations{
    Sequence{RageBarbarian.id, Balloon.id, 3, 14, 1, 14, 28},
    Sequence{IceGolemite.id, HogRider.id, 2, 14, 1, 14, 36},
    Sequence{Knight.id, Graveyard.id, 3, 14, 1, 25, 40},
    Sequence{Giant.id, Graveyard.id, 3, 14, 1, 25, 48},
    Sequence{BattleRam.id, Heal.id, 3, 14, 3, 14, 40},
    Sequence{GoblinBarrel.id, Princess.id, 3, 25, 2, 14, 32},
    Sequence{Miner.id, Bats.id, 3, 27, 1, 14, 26},
    Sequence{Knight.id, MinionGiant.id, 3, 14, 1, 14, 36},
    Sequence{GoblinBarrel.id, IceSpirits.id, 3, 25, 3, 14, 30},
};

struct LastPlay {
    cr::Id id = 0;
    int tick = 0;
    int side = 0;
    void update(const cr::Observation& obs) {
        for (const auto& event : obs.events) {
            if (event.owner != obs.owner || event.event_type != "action_executed" || event.tick <= tick)
                continue;
            tick = event.tick;
            id = 0;
            if (event.position && obs.own_y((*event.position)[1]) >= 12000) {
                id = event.card_id.value_or(0);
                side = (*event.position)[0] >= 9000;
            }
        }
    }
} last;

struct Option {
    cr::Action action;
    double cost;
};

std::optional<Option> offer(const cr::Observation& obs, cr::Id id, int side, int x, int y) {
    const int col = side ? 17 - x : x, row = obs.own_row(y);
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot] || p->effective_card_id.value_or(p->visible_card_id.value_or(0)) != id ||
            !obs.is_legal_cell(slot, col, row))
            continue;
        const double cost = p->effective_cost.value_or(find(id)->base_cost);
        if (cost <= obs.effective_elixir.value_or(0.))
            return Option{cr::play(slot, col, row), cost};
    }
    return std::nullopt;
}

std::optional<cr::Action> combine(const s1::Board& board, const std::vector<s1::Candidate>& actions) {
    const auto& obs = board.obs;
    if (board.late || actions.empty() || actions.front().score >= 90. || !actions.front().card ||
        board.lanes[0].threat || board.lanes[1].threat) {
        last.id = 0;
        return std::nullopt;
    }
    const double elixir = obs.effective_elixir.value_or(0.);
    const int age = obs.tick - last.tick;
    for (const auto& pair : combinations) {
        if (pair.lead != last.id || age < 0 || age > pair.spacing ||
            !board.lanes[last.side].enemy || board.lanes[last.side].enemy->tower_kind == "king")
            continue;
        auto follow = offer(obs, pair.follow, last.side, pair.next_x, pair.next_y);
        if (follow) {
            if (age + 20 < pair.spacing)
                return cr::wait();
            return follow->action;
        }
    }
    const int side = board.focus;
    const auto& lane = board.lanes[side];
    if (!lane.enemy || lane.enemy->tower_kind == "king" || lane.attack > 2. || elixir < 8.)
        return std::nullopt;
    for (const auto& pair : combinations) {
        auto first = offer(obs, pair.lead, side, pair.first_x, pair.first_y);
        if (!first)
            continue;
        auto second = offer(obs, pair.follow, side, pair.next_x, pair.next_y);
        if (second && elixir >= first->cost + second->cost)
            return first->action;
    }
    return std::nullopt;
}

}

void init(int /*seat*/) { ledger = {}; last = {}; }

cr::Action decide(const cr::Observation& obs) {
    ledger.update(obs);
    last.update(obs);
    if (!obs.pending_actions.empty() || obs.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const auto deadline = s1::forecast::Clock::now() + std::chrono::milliseconds(9);
    const s1::Board board(obs);
    const auto actions = s1::candidates(board, ledger);
    if (auto plan = combine(board, actions))
        return *plan;
    auto baseline = s1::forecast::choose(board, ledger, actions);
    return s1::beam::choose(board, ledger, actions, std::move(baseline), deadline);
}
