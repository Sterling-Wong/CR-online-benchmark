#pragma once
#include "search.hpp"
#include <tuple>

namespace strategy {

enum class Task { defend, attack, cycle, counter, micro };
enum class Method { any, conserve, lure, bridge, pocket, remote, siege, support, spell };
struct Request {
    Task task;
    int lane;
    int quota;
    cr::Id card = 0;
    Method method = Method::any;
};

inline std::vector<plans::Option> generate(const s1::Board& board, const contact::Field& field,
                                          const std::vector<s1::Candidate>& tactical,
                                          const std::vector<Request>& requests,
                                          const std::optional<cr::Action>& block,
                                          const std::optional<cr::Action>& finish,
                                          cr::Id reserved, int lane) {
    using namespace cr::cards;
    using namespace plans;
    using plans::detail::Entry;
    using plans::detail::slot_of;
    using plans::detail::unavailable;
    plans::detail::Pool pool(board);
    const auto& obs = board.obs;
    auto side_of = [&](int side) { return side == 0 || side == 1 ? side : board.focus; };
    auto insert = [&](const cr::Action& action, double priority) {
        if (const auto* play = std::get_if<cr::Play>(&action))
            return pool.add_play(play->slot, play->cell, priority);
        if (const auto* ability = std::get_if<cr::ActivateAbility>(&action))
            return pool.add_ability(*ability, priority);
        return -1;
    };
    for (const auto& candidate : tactical)
        insert(candidate.action, candidate.score);
    for (const auto& ability : obs.own_player().abilities)
        pool.add_ability({ability.source_entity, ability.ability_id}, 0.);
    for (const auto& order : contact::orders(obs, field))
        pool.add_play(order.slot, order.cell, 0.);
    if (std::ranges::any_of(requests, [](Request r) { return r.task == Task::counter; }))
        for (const auto& order : contact::orders(obs, field, true))
            pool.add_play(order.slot, order.cell, 0.);

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& cells = pool.legal[slot];
        if (cells.empty())
            continue;
        const auto& mask = *obs.placements[slot];
        const auto* card = find(mask.effective_card_id.value_or(mask.visible_card_id.value_or(0)));
        const auto add = [&](s1::Position point, double tolerance) {
            const auto key = [&](cr::Cell cell) {
                const auto p = s1::cell_position(obs, cell);
                return std::tuple{s1::distance_squared(p, point), p.y, p.x};
            };
            const auto spot = *std::ranges::min_element(cells, {}, key);
            if (std::get<0>(key(spot)) <= tolerance * tolerance)
                pool.add_play(slot, spot, 0.);
        };
        pool.complete(slot);
        for (int side : {0, 1}) {
            const auto& flank = board.lanes[side];
            const double x = s1::lane_x(side), inner = side ? 9.5 : 8.5;
            const auto target = flank.enemy && flank.enemy->position ?
                s1::position(obs, *flank.enemy->position) : s1::Position{x, 25.5};
            if (s1::remote(card->id) || card->kind == Kind::spell) {
                const double start = card->id == Log.id ? 10.75 : card->id == BarbLog.id ? 4.5 : 0.;
                add({target.x, std::max(.5, target.y - start)}, 2.);
                if (flank.threat)
                    add({flank.threat->point.x, std::max(.5, flank.threat->point.y - (start > 0. ? 3. : .5))}, 2.);
            } else if (card->kind == Kind::troop) {
                add({x, 4.5}, 2.5);
                add({x, 11.5}, 2.);
                add({x, 14.5}, 2.);
                if (flank.threat)
                    add({inner, 10.5}, 1.5);
            } else if (card->kind == Kind::building && !s1::siege(card->id)) {
                add({inner, 10.5}, 2.);
                add({x, 7.5}, 2.);
            }
        }
        // Masks can expose only a small part of the arena. A legal slot
        // still has a representative when none of the usual cells is open.
        if (std::ranges::none_of(pool.entries, [&](const Entry& e) { return slot_of(e.option) == slot; }))
            add({s1::lane_x(side_of(lane)), 6.5}, 40.);
    }

    const auto evaluate = [&](const Entry& entry, Request request) {
        const auto& a = entry.option;
        const int side = side_of(request.lane);
        const auto& flank = board.lanes[side];
        const bool terrain = plans::detail::lane(a.p) == side;
        if (request.card && (!a.card || a.card->id != request.card || !terrain || a.p.y < 12.))
            return unavailable;
        // Different ways to achieve the same objective must survive
        // before fine-tuning a single card's deployment cell.
        switch (request.method) {
            case Method::lure:
                if (!a.card || a.card->kind != Kind::building) return unavailable;
                break;
            case Method::bridge:
                if (a.intent != Intent::rush) return unavailable;
                break;
            case Method::remote:
                if (a.intent != Intent::remote) return unavailable;
                break;
            case Method::pocket:
                if (a.intent != Intent::pocket) return unavailable;
                break;
            case Method::siege:
                if (a.intent != Intent::siege) return unavailable;
                break;
            case Method::support:
                if (a.intent != Intent::support) return unavailable;
                break;
            case Method::spell:
                if (a.intent != Intent::spell) return unavailable;
                break;
            default: break;
        }
        const double guard = entry.guard[side];
        const double local = std::clamp(a.priority, -8., 16.);
        if (!a.card)
            return terrain && request.task != Task::cycle && local > 0. ? local * .5 - .35 * a.cost : unavailable;

        const auto& stats = *a.stats;
        const bool remote = s1::remote(a.card->id);
        const bool troop = a.card->kind == Kind::troop && !remote;
        const bool siege = s1::siege(a.card->id);
        const bool spell = a.card->kind == Kind::spell && !remote;
        const bool armed = stats.ranked_damage.value_or(0) > 0;
        if (request.task == Task::defend || (request.task == Task::micro && guard != unavailable)) {
            if (guard == unavailable)
                return unavailable;
            if (request.method == Method::conserve)
                return .4 * guard - 2.5 * a.cost;
            return guard + (flank.threat ? plans::detail::stopping_power(a, *flank.threat) : 0.) -
                   .3 * a.cost + .12 * local;
        }
        if (!terrain)
            return unavailable;
        if (request.task == Task::cycle)
            return a.cost <= 3. && troop && a.p.y < 10. &&
                   !plans::detail::runner(*a.card, stats) ? 10. - 2.5 * a.cost - .15 * a.p.y : unavailable;
        if (request.task == Task::micro)
            return .35 * local + (a.p.y > 9. ? .4 : 0.) - .4 * a.cost;
        if (spell) {
            if (!flank.enemy || !flank.enemy->position || a.card->ranked_crown_damage <= 0 ||
                !s1::spell_hits(*a.card, {a.p.x, a.p.y}, s1::position(obs, *flank.enemy->position),
                                stats.spell_radius.value_or(1800) * .001, .9))
                return unavailable;
            return .18 * local + a.card->ranked_crown_damage * .005 - .45 * a.cost;
        }
        if (remote)
            return a.p.y >= 18. ? 2.7 + .25 * flank.support - .35 * a.cost + .12 * local : unavailable;
        if (siege)
            return a.p.y >= 12. ? 2.3 + .20 * flank.support - .30 * a.cost : unavailable;
        if (!troop || !armed)
            return unavailable;
        const bool bridge = a.p.y >= 12.;
        const bool runner = plans::detail::runner(*a.card, stats);
        const double hp = stats.ranked_hitpoints.value_or(0);
        if (request.task == Task::counter)
            return bridge ? 1. + 1.8 * runner + .28 * flank.support + .10 * local - .30 * a.cost : unavailable;
        if (bridge)
            return 1. + 1.6 * runner + .18 * flank.support + .10 * local - .35 * a.cost;
        return a.p.y < 8. && hp >= 1150. ?
            1.25 + std::min(2.5, hp / 2200.) - .35 * a.cost - .20 * flank.danger : unavailable;
    };

    std::vector<Option> result{{cr::wait(), nullptr, nullptr, {}, 0., Intent::wait, 0.}};
    result.reserve(plans::detail::limit);
    std::array<int, cr::hand_size> slots{};
    auto append = [&](int i, bool defend = false) {
        if (i < 0 || pool.entries[i].selected || result.size() >= plans::detail::limit)
            return false;
        auto& entry = pool.entries[i];
        entry.selected = true;
        if (int slot = slot_of(entry.option); slot >= 0)
            ++slots[slot];
        result.push_back(entry.option);
        if (defend && result.back().card && result.back().card->kind != Kind::spell)
            result.back().intent = Intent::guard;
        return true;
    };
    auto best = [&](auto score) {
        double merit = unavailable;
        int index = -1;
        for (int i = 0; i < static_cast<int>(pool.entries.size()); ++i) {
            const auto& e = pool.entries[i];
            if (e.selected)
                continue;
            const int slot = slot_of(e.option);
            const double value = score(e) - (slot < 0 ? 0. : .55 * slots[slot]);
            if (value > merit) {
                index = i;
                merit = value;
            }
        }
        return index;
    };

    if (finish)
        append(insert(*finish, 100.));
    if (block)
        append(insert(*block, 90.), true);
    append(best([](const Entry& e) {
        const auto& a = e.option;
        return a.card && a.card->kind == Kind::spell && a.priority >= 90. ? a.priority : unavailable;
    }));
    if (reserved)
        append(best([&](const Entry& e) {
            const auto& a = e.option;
            if (!a.card || a.card->id != reserved)
                return unavailable;
            const int side = side_of(lane);
            const double attack = evaluate(e, {Task::attack, side, 1});
            return std::clamp(attack, -2., 5.) + (plans::detail::lane(a.p) == side ? 8. : 0.);
        }));

    // Preserve one distinct move for each feasible request before using the
    // remaining quotas. A request with only a previously chosen move is covered.
    std::vector<int> served(requests.size());
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const auto r = requests[i];
        if (r.quota <= 0)
            continue;
        const auto score = [&](const Entry& e) { return evaluate(e, r); };
        if (r.method != Method::any && r.method != Method::conserve && std::ranges::any_of(pool.entries,[&](const Entry& e) {
                return e.selected && score(e) != unavailable;
            })) {
            served[i] = 1;
            continue;
        }
        served[i] = append(best(score), r.task == Task::defend) ||
                    std::ranges::any_of(pool.entries, [&](const Entry& e) {
                        return e.selected && score(e) != unavailable;
                    });
    }

    for (int slot = 0; slot < cr::hand_size; ++slot)
        if (!slots[slot])
            append(best([&](const Entry& e) {
                if (slot_of(e.option) != slot)
                    return unavailable;
                double best_request = -4.;
                for (const auto r : requests)
                    if (r.quota > 0)
                        best_request = std::max(best_request, evaluate(e, r));
                return best_request + .1 * std::clamp(e.option.priority, -8., 16.);
            }));
    for (int i = 0; i < static_cast<int>(pool.entries.size()) && result.size() < plans::detail::limit; ++i)
        if (pool.entries[i].option.intent == Intent::ability)
            append(i);
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const auto r = requests[i];
        for (; served[i] < r.quota && result.size() < plans::detail::limit; ++served[i]) {
            const auto rear = [&](const Entry& e) {
                const auto& a = e.option;
                return a.card && a.card->kind == Kind::troop && a.p.y < 8. &&
                       evaluate(e, r) != unavailable;
            };
            if (r.task == Task::attack && r.quota >= 2 && std::ranges::none_of(pool.entries,
                    [&](const Entry& e) { return e.selected && rear(e); })) {
                if (append(best([&](const Entry& e) { return rear(e) ? evaluate(e, r) : unavailable; })))
                    continue;
            }
            if (!append(best([&](const Entry& e) { return evaluate(e, r); }), r.task == Task::defend))
                break;
        }
    }
    return result;
}

}  // namespace strategy
