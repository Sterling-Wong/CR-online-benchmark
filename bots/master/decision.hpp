#pragma once
#include "planner.hpp"
#include "tactics.hpp"

namespace strategy {
template<class Ledger>
cr::Action decide(const s1::Board& board, const PublicCycle& cycle, const Ledger& ledger,
                  const std::vector<s1::Candidate>& choices, const contact::History& history,
                  const cr::Action& prior, Planner::Time::time_point deadline) {
    const auto& o = board.obs;
    const auto* play = std::get_if<cr::Play>(&prior);
    if ((!play && o.tick % 10) || o.effective_elixir.value_or(0.) < 1. ||
        o.remaining_ms.value_or(0) < 9000 || std::holds_alternative<cr::ActivateAbility>(prior) ||
        Planner::Time::now() >= deadline)
        return prior;
    auto f = contact::observe(o, history);
    if (f.size() > 22)
        return prior;
    constexpr int steps = 75;
    Planner planner{o, f, {o.tick * .05}, deadline, steps};
    Branch root{cycle.ours(o), cycle.theirs(ledger)};
    // Preserve the immediate tactical choice when a single additional
    // command interval is already too late. Otherwise it competes as
    // the first complete plan, with exactly the same reply search.
    auto idle = contact::project(f, o, 40);
    if (idle.won != 0 || idle.first[1] < 2. || idle.loss[1] >= 1000.)
        return prior;
    double priority = 0.;
    for (const auto& unit : board.units) {
        if (unit.entity->owner != o.owner || !unit.stats || unit.point.y < 12. ||
            unit.entity->entity_kind != "character" || unit.material <= priority)
            continue;
        const Card* type = nullptr;
        for (const auto& card : s2_cards)
            if (&card.stats == unit.stats)
                type = &card;
        for (const auto& form : variants)
            if (&form.stats == unit.stats)
                type = find(form.base_id);
        if (type) {
            planner.advance = {{type, unit.stats}, {unit.point.x, unit.point.y}, -1, -1., true};
            priority = unit.material;
        }
    }
    std::vector<Play> plans;
    auto offer = [&](int slot, cr::Cell q) {
        const auto a = root.us.hand[slot];
        if (!a || !o.hand_slots[slot] || a.cost > root.us.initial ||
            !o.is_legal_cell(slot, q[0], q[1]))
            return;
        Point p{q[0] + .5, o.own_row(q[1]) + .5};
        if (std::ranges::any_of(plans,[&](const Play& v) { return v.slot == slot && v.p.gap2(p) < 4.; }))
            return;
        plans.push_back({a, p, slot, 0., true});
    };
    if (play) {
        offer(play->slot, play->cell);
        if (plans.empty())
            return prior;
    }
    plans.push_back({});
    std::array<bool, 4> offered{};
    for (const auto& c : choices) {
        const auto* action = std::get_if<cr::Play>(&c.action);
        if (!action || offered[action->slot])
            continue;
        offered[action->slot] = true;
        offer(action->slot, action->cell);
    }
    for (int i = 0; i < 4; ++i) {
        auto a = root.us.hand[i];
        if (!a || a.spell())
            continue;
        if (a.runner()) {
            for (bool right : {false, true}) {
                Point p = planner.launch(a, true, right);
                offer(i, {int(p.x), o.own_row(int(p.y))});
            }
        } else if (a.cost <= 2. && !a.pull()) {
            offer(i, {8, o.own_row(4)});
        }
    }
    if (plans.size() < 2)
        return prior;
    double best = -1.e9;
    cr::Action chosen = prior;
    for (int i = 0; i < int(plans.size()); ++i) {
        const auto& action = plans[i];
        const double value = planner.plan(root, action);
        if (planner.expired)
            break;
        if (i == 0) {
            best = value + 300.;
            continue;
        }
        if (value > best) {
            best = value;
            chosen = action ? cr::play(action.slot, int(action.p.x), o.own_row(int(action.p.y))) : cr::wait();
        }
    }
    return chosen;
}
} // namespace strategy
