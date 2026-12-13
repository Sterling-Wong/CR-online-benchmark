#pragma once

#include "tactics.hpp"
#include "exchange.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

namespace plans {

enum class Intent { wait, ability, guard, spell, cycle, support, rush, remote, siege, pocket };

struct Option {
    cr::Action action;
    const cr::cards::Card* card;
    const cr::cards::Stats* stats;
    contact::Point p;
    double cost;
    Intent intent;
    double priority;
};

namespace detail {

constexpr double unavailable = -std::numeric_limits<double>::infinity();
constexpr std::size_t limit = 24;

struct Entry {
    Option option;
    std::array<double, 2> guard;
    bool selected = false;
};

inline int slot_of(const Option& option) {
    if (const auto* play = std::get_if<cr::Play>(&option.action))
        return play->slot;
    return -1;
}

inline int lane(contact::Point point) { return point.x >= 9.; }

inline bool opens(const s1::Board& board, int side) {
    const auto* tower = board.lanes[side].enemy;
    return board.obs.own_player().crowns > 0 && tower && tower->tower_kind == "king";
}

inline bool runner(const cr::cards::Card& card, const cr::cards::Stats& stats) {
    return (stats.buildings_only.value_or(false) && card.id != cr::cards::IceGolemite.id) ||
           card.id == cr::cards::RamRider.id ||
           (stats.move_speed.value_or(0) >= 80 && stats.ranked_damage.value_or(0) >= 500 &&
            stats.ranked_hitpoints.value_or(0) >= 900);
}

inline double guard_quality(const s1::Board& board, const Option& option, int side) {
    using namespace cr::cards;
    const auto* threat = board.lanes[side].threat;
    if (!threat || !option.card || !option.stats || s1::remote(option.card->id))
        return unavailable;
    const auto& card = *option.card;
    const auto& stats = *option.stats;
    const s1::Position p{option.p.x, option.p.y};
    const double distance = std::sqrt(s1::distance_squared(p, threat->point));
    if (card.kind == Kind::spell) {
        if (threat->flying && !stats.targets_air.value_or(card.id == Tornado.id))
            return unavailable;
        if (!s1::spell_hits(card, p, threat->point, stats.spell_radius.value_or(1800) / 1000., .75))
            return unavailable;
        if (threat->entity->entity_kind == "building" && card.id == Tornado.id)
            return unavailable;
        if (card.id != Tornado.id && s1::spell_damage(card, stats) <= 0.)
            return unavailable;
        const double impact = s1::unit_damage(card, s1::spell_damage(card, stats),
                                               threat->entity->entity_kind == "building");
        return 1. + 3. * std::min(1., impact / std::max(200., threat->health)) - .35 * option.cost;
    }
    const bool building = card.kind == Kind::building;
    const bool pull = building && threat->stats && threat->stats->buildings_only.value_or(false);
    const bool distract = !building && (!threat->stats || (!threat->stats->buildings_only.value_or(false) &&
                            (stats.flying.value_or(false) ? threat->stats->targets_air.value_or(false)
                                                          : threat->stats->targets_ground.value_or(true))));
    const auto attack = stats.ranked_damage.value_or(0);
    const bool can_hit = attack > 0 && !stats.buildings_only.value_or(false) &&
                         (threat->flying ? stats.targets_air.value_or(false)
                                         : stats.targets_ground.value_or(true));
    if (!(pull || distract || can_hit) || card.id == ElixirCollector.id || option.p.y >= 16. ||
        distance > 8.5 || (building && !pull && s1::deploy_distance(*threat, p, stats) > 3.))
        return unavailable;
    // A low-cost distraction still has a defensive role even without DPS.
    const double fight = s1::defense_value(board, card, stats, p, side, option.cost);
    const double cover = can_hit ? 1.35 + std::min(2., s1::hit_rate(stats) * .004) : 0.;
    const double engage = s1::deploy_distance(*threat, p, stats);
    return std::max(fight, .5 + cover + (pull ? 2. : 0.) - .42 * engage - .35 * option.cost);
}

inline double stopping_power(const Option& option, const s1::Unit& target) {
    using namespace cr::cards;
    const auto& card = *option.card;
    const auto& stats = *option.stats;
    if (card.kind == Kind::spell)
        return std::min(4., s1::spell_damage(card, stats) / 200.);
    if (stats.buildings_only.value_or(false) ||
        !(target.flying ? stats.targets_air.value_or(false) : stats.targets_ground.value_or(true)))
        return 0.;
    const double volume = std::min(4, stats.count.value_or(1)) * s1::hit_rate(stats);
    const double effective = volume / (target.stats && target.stats->splash.value_or(false) &&
                                       stats.count.value_or(1) > 1 ? 2. : 1.);
    return std::min(5., effective / 120.);
}

inline Intent role(const s1::Board& board, const Option& option, double guard) {
    using namespace cr::cards;
    const auto& card = *option.card;
    const int side = lane(option.p);
    if (s1::remote(card.id))
        return Intent::remote;
    if (s1::siege(card.id))
        return Intent::siege;
    if (card.kind == Kind::spell)
        return Intent::spell;
    if (option.p.y >= 16.5 && opens(board, side))
        return Intent::pocket;
    if (option.p.y >= 12.5 && runner(card, *option.stats))
        return Intent::rush;
    if (guard > 0. || (guard != unavailable && option.p.y < 12.5))
        return Intent::guard;
    if (option.cost <= 3. && option.p.y < 12.)
        return Intent::cycle;
    return Intent::support;
}

class Pool {
public:
    const s1::Board& board;
    const cr::Observation& o;
    const double elixir;
    std::vector<Entry> entries;
    std::array<std::vector<cr::Cell>, cr::hand_size> legal;

    explicit Pool(const s1::Board& view)
        : board(view), o(board.obs), elixir(o.effective_elixir.value_or(0.)) {
        by_cell.fill(-1);
        entries.reserve(96);
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto& mask = o.placements[slot];
            if (!mask || !o.hand_slots[slot])
                continue;
            const auto* card = cr::cards::find(mask->effective_card_id.value_or(mask->visible_card_id.value_or(0)));
            if (!card)
                continue;
            const auto* stats = cr::cards::find_stats(card->id, mask->form_code.value_or(0));
            cards[slot] = card;
            variants[slot] = stats ? stats : &card->stats;
            costs[slot] = mask->effective_cost.value_or(card->base_cost);
            if (costs[slot] <= elixir)
                legal[slot] = o.legal_cells(slot);
        }
    }

    int add_play(int slot, cr::Cell cell, double priority) {
        if (slot < 0 || slot >= cr::hand_size || !cards[slot] || costs[slot] > elixir ||
            !o.is_legal_cell(slot, cell[0], cell[1]))
            return -1;
        const auto key = slot * cr::rows * cr::columns + cell[1] * cr::columns + cell[0];
        auto& index = by_cell[key];
        if (index >= 0) {
            entries[index].option.priority = std::max(entries[index].option.priority, priority);
            return index;
        }
        Option option{cr::play(slot, cell[0], cell[1]), cards[slot], variants[slot],
                      {cell[0] + .5, o.own_row(cell[1]) + .5}, costs[slot], Intent::cycle, priority};
        const std::array scores{guard_quality(board, option, 0), guard_quality(board, option, 1)};
        option.intent = role(board, option, std::max(scores[0], scores[1]));
        index = static_cast<int>(entries.size());
        entries.push_back({option, scores});
        return index;
    }

    int add_ability(const cr::ActivateAbility& action, double priority) {
        const auto& abilities = o.own_player().abilities;
        const auto ability = std::ranges::find_if(abilities, [&](const auto& a) {
            return a.source_entity == action.source_entity && a.ability_id == action.ability_id &&
                   contact::available(o, a);
        });
        if (ability == abilities.end())
            return -1;
        for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
            const auto* prior = std::get_if<cr::ActivateAbility>(&entries[i].option.action);
            if (prior && prior->source_entity == action.source_entity && prior->ability_id == action.ability_id) {
                entries[i].option.priority = std::max(entries[i].option.priority, priority);
                return i;
            }
        }
        const auto source = std::ranges::find_if(o.entities, [&](const auto& e) {
            return e.owner == o.owner && e.entity_id == ability->source_entity && e.position.has_value();
        });
        contact::Point p{};
        if (source != o.entities.end()) {
            const auto unit = s1::position(o, *source->position);
            p = {unit.x, unit.y};
        }
        const int index = static_cast<int>(entries.size());
        entries.push_back({{action, nullptr, nullptr, p, ability->elixir_cost.value_or(0.),
                            Intent::ability, priority}, {unavailable, unavailable}});
        return index;
    }

    // Compare the first three pulses on the projected path. A defender
    // leaving the radius does not take all the damage. The main search
    // simulates the full cast, including later Poison pulses.
    static double area_score(const cr::cards::Card& card, const contact::Trajectory& trace,
                             contact::Point p, double radius) {
        const bool quake = card.id == cr::cards::Earthquake.id;
        double score = 0.;
        bool body = false, tower = false, covers = false;
        for (int i = 0; i < 3; ++i) {
            const double at = (quake ? 2. : 2.5) + i;
            for (const auto& a : trace.at(at)) {
                if (quake && a.air) continue;
                const double reach = radius + (a.tower ? .65 : 0.);
                if (p.gap2(a.p) > reach*reach) continue;
                if (a.king) return 0.;
                if (a.tower) {
                    tower = true;
                    score += card.ranked_crown_damage / (quake ? 3. : 8.);
                } else {
                    body = true;
                    covers |= trace.blocking(a.p,at);
                    const double hit = quake ? (a.building ? 455. : 130.) : 147.;
                    score += std::min(a.hp,hit);
                }
            }
        }
        return body && (tower || covers) ? score : 0.;
    }

    // Find a legal burst that catches moving defenders and a tower
    // together. This only proposes a cell. The full exchange forecast
    // still prices the elixir, travel, shield breaks and counterplay.
    int aim(int slot, const contact::Field& field, std::optional<contact::Trajectory>& trace) {
        using namespace cr::cards;
        if (legal[slot].empty()) return -1;
        const auto& card = *cards[slot];
        const auto id = card.id;
        const bool area = id == Poison.id || id == Earthquake.id;
        if (!area && id != Fireball.id && id != Rocket.id && id != Snowball.id && id != Zap.id &&
            id != Arrows.id && id != Lightning.id && id != Freeze.id) return -1;
        if (!trace) contact::project(field,o,26,{},&trace.emplace());
        const auto& stats = *variants[slot];
        const auto radius = .001 * stats.spell_radius.value_or(2000);
        const double damage = expert::damage(id,stats);
        double best = 0.;
        cr::Cell target{};
        for (auto cell : legal[slot]) {
            const contact::Point p{cell[0]+.5, o.own_row(cell[1])+.5};
            if (area) {
                const double score = area_score(card,*trace,p,radius);
                if (score > best) {
                    best = score;
                    target = cell;
                }
                continue;
            }
            const double distance = std::sqrt(p.gap2({9.,3.}));
            const double impact = id == Zap.id || id == Freeze.id ? 1.25 : id == Lightning.id ? 2.1 :
                id == Arrows.id ? 1.25 + distance/22. :
                1. + distance/(id == Fireball.id ? 12. : id == Rocket.id ? 7. : 16.);
            double score = 0.;
            int bodies = 0, hits = 0;
            bool clears = false;
            for (const auto& a : trace->at(impact)) {
                if (a.air && !stats.targets_air.value_or(false)) continue;
                const double reach = radius + (a.tower ? .65 : 0.);
                const double d = p.gap2(a.p);
                if (d > reach*reach) continue;
                if (a.king) { score = -1.; break; }
                ++hits;
                const double margin = 1. - .18 * d / (reach*reach);
                if (a.tower) {
                    score += margin * card.ranked_crown_damage;
                } else {
                    ++bodies;
                    // A single defender can hold the entire lane. Offer a
                    // lethal cast if our front will still be there on impact.
                    clears |= damage >= a.hp && trace->blocking(a.p,impact);
                    score += margin * (std::min(a.hp,damage) + 120.*a.worth *
                        std::min(1.,damage/a.hp));
                }
            }
            if (bodies && (hits >= 2 || clears) && score > best) {
                best = score;
                target = cell;
            }
        }
        return best > 0. ? add_play(slot,target,0.) : -1;
    }

    // Put both sides of a pull into the root search. Refining the
    // selected card later cannot rescue a runner rejected in the centre.
    int flank(int slot, int side, bool outside) {
        if (legal[slot].empty()) return -1;
        const auto& card = *cards[slot];
        const auto* tower = board.lanes[side].enemy;
        if (!tower || !tower->position || tower->tower_kind == "king") return -1;
        const int sign = (side ? 1 : -1) * (outside ? 1 : -1);
        if (s1::remote(card.id)) {
            const auto center = s1::position(o,*tower->position);
            const int x = int(center.x) + 2*sign;
            const int y = int(center.y) + (outside ? 1 : -1);
            return add_play(slot,{x,o.own_row(y)},0.);
        }
        if (card.kind != cr::cards::Kind::troop || !runner(card,*variants[slot])) return -1;
        const int x = int(s1::lane_x(side)) + sign*(outside ? 2 : 1);
        return add_play(slot,{x,o.own_row(14)},0.);
    }

    void complete(int slot) {
        using namespace cr::cards;
        const auto* card = cards[slot];
        if (legal[slot].empty())
            return;
        for (int side = 0; side < 2; ++side) {
            const auto& flank = board.lanes[side];
            const double x = s1::lane_x(side), inner = side ? 9.5 : 8.5;
            if (s1::remote(card->id)) {
                if (const auto* t = flank.enemy; t && t->position) {
                    const auto p = s1::position(o, *t->position);
                    const double offset = side ? 1. : -1.;
                    near(slot, {p.x + offset, p.y}, 2.6, 1.);
                }
                continue;
            }
            if (const auto* threat = flank.threat) {
                const auto p = threat->point;
                const bool building = card->kind == Kind::building;
                const bool spell = card->kind == Kind::spell;
                const double y = std::clamp(p.y - (spell ? 0. : 1.5), 4., 14.5);
                near(slot, {building ? inner : p.x, building ? 10.5 : y}, 2.4, 0., true);
                if (!spell)
                    near(slot, {building ? inner : (p.x + x) * .5,
                                building ? 8.5 : std::max(3.5, y - 2.)}, 2.4, 0., true);
            }
            if (s1::siege(card->id)) {
                near(slot, {x, 14.5}, 1.6, .5);
                // Leave the bridge clear for a screen while keeping the
                // princess tower in range. Respect the full footprint mask.
                add_play(slot, {side ? 15 : 2, o.own_row(12)}, .6);
                continue;
            }
            if (card->kind != Kind::troop)
                continue;
            near(slot, {x, 14.5}, 1.6, .3 + .3 * flank.support);
            if (costs[slot] <= 3.)
                near(slot, {x, 5.5}, 2., .2 - .2 * costs[slot]);
            if (opens(board, side)) {
                // A dead princess tower opens this lane, but the mask
                // remains the authority on which cells actually opened.
                const double hp = flank.enemy->hitpoints.value_or(7728);
                const double force = std::min(3., s1::hit_rate(*variants[slot]) / 180.);
                const double priority = .5 + .3 * flank.support + force + (hp <= 1300 ? 3. : 0.);
                const auto in_open_lane = [side](s1::Position p) {
                    return p.y >= 16.5 && s1::lane(p) == side;
                };
                near(slot, {x, 20.5}, 3., priority, false, in_open_lane);
                near(slot, {inner, 20.5}, 2.4, priority, false, in_open_lane);
            }
        }
    }

private:
    std::array<int, cr::hand_size * cr::rows * cr::columns> by_cell;
    std::array<const cr::cards::Card*, cr::hand_size> cards{};
    std::array<const cr::cards::Stats*, cr::hand_size> variants{};
    std::array<double, cr::hand_size> costs{};

    template <class Permit>
    void near(int slot, s1::Position aim, double radius, double priority, bool defensive, Permit permit) {
        double distance = radius * radius;
        std::optional<cr::Cell> best;
        for (auto cell : legal[slot]) {
            const auto p = s1::cell_position(o, cell);
            if (!permit(p))
                continue;
            const auto d = s1::distance_squared(p, aim);
            if (d <= distance && (!best || d < distance ||
                   std::pair{p.y, p.x} < std::pair{o.own_row((*best)[1]) + .5, (*best)[0] + .5})) {
                distance = d;
                best = cell;
            }
        }
        if (!best)
            return;
        const int index = add_play(slot, *best, priority - .12 * distance);
        if (defensive && index >= 0) {
            auto& e = entries[index];
            const double guard_score = std::max(e.guard[0], e.guard[1]);
            if (guard_score != unavailable)
                e.option.priority = std::max(e.option.priority, guard_score);
        }
    }

    void near(int slot, s1::Position aim, double radius, double priority, bool defensive = false) {
        near(slot, aim, radius, priority, defensive, [](s1::Position) { return true; });
    }
};

}  // namespace detail

inline std::vector<Option> propose(const s1::Board& board, const std::vector<s1::Candidate>& tactical,
                                   const contact::Field& field,
                                   const std::optional<cr::Action>& block = {},
                                   const std::optional<cr::Action>& finish = {}) {
    using namespace detail;
    Pool pool(board);
    int baseline = -1;
    for (const auto& candidate : tactical) {
        int index = -1;
        if (const auto* play = std::get_if<cr::Play>(&candidate.action))
            index = pool.add_play(play->slot, play->cell, candidate.score);
        else if (const auto* ability = std::get_if<cr::ActivateAbility>(&candidate.action))
            index = pool.add_ability(*ability, candidate.score);
        if (baseline < 0)
            baseline = index;
    }
    for (const auto& ability : board.obs.own_player().abilities)
        if (contact::available(board.obs, ability))
            pool.add_ability({ability.source_entity, ability.ability_id}, 0.);
    for (const auto& order : contact::orders(board.obs, field))
        pool.add_play(order.slot, order.cell, 0.);
    if (std::ranges::any_of(field, [](const auto& a) { return a.own && !a.building && a.p.y >= 15.; }))
        for (const auto& order : contact::orders(board.obs, field, true))
            pool.add_play(order.slot, order.cell, 0.);
    for (int slot = 0; slot < cr::hand_size; ++slot)
        pool.complete(slot);

    std::vector<Option> result{{cr::wait(), nullptr, nullptr, {}, 0., Intent::wait, 0.}};
    result.reserve(limit);
    std::array<int, cr::hand_size> slot_count{};
    auto append = [&](int index, bool defense = false) {
        if (index < 0 || result.size() >= limit || pool.entries[index].selected)
            return;
        auto& entry = pool.entries[index];
        entry.selected = true;
        if (int slot = slot_of(entry.option); slot >= 0)
            ++slot_count[slot];
        result.push_back(entry.option);
        if (defense && result.back().intent != Intent::spell)
            result.back().intent = Intent::guard;
    };
    auto best = [&](auto score, bool use_selected = false) {
        int index = -1;
        double value = unavailable;
        for (int i = 0; i < static_cast<int>(pool.entries.size()); ++i) {
            const auto& e = pool.entries[i];
            if (!use_selected && e.selected)
                continue;
            const double q = score(e);
            if (q > value) {
                value = q;
                index = i;
            }
        }
        return index;
    };
    for (const auto& order : {block,finish})
        if (order)
            if (const auto* play = std::get_if<cr::Play>(&*order))
                append(pool.add_play(play->slot,play->cell,0.));
    append(baseline);
    if (field.size() <= 30 && std::ranges::any_of(field, [](const auto& a) {
            return !a.own && !a.tower && a.hp > 0.;
        })) {
        std::optional<contact::Trajectory> trace;
        for (int slot = 0; slot < cr::hand_size; ++slot)
            append(pool.aim(slot,field,trace));
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto& mask = board.obs.placements[slot];
            if (!mask || mask->effective_card_id.value_or(mask->visible_card_id.value_or(0)) != cr::cards::Tornado.id ||
                pool.legal[slot].empty()) continue;
            const bool asleep = std::ranges::any_of(field,[](const auto& u) {
                return u.own && u.king && !u.damage;
            });
            if (!asleep) continue;
            for (int side : {0,1}) {
                if (!std::ranges::any_of(field,[&](const auto& u) {
                    return !u.own && !u.building && u.damage && u.p.y <= 13. && lane(u.p) == side;
                })) continue;
                for (int y : {4,5,6})
                    append(pool.add_play(slot,{side ? 10 : 7,board.obs.own_row(y)},0.));
            }
        }
    }
    for (int side : {board.focus, 1 - board.focus}) {
        // Choose a strong and a cheap answer before filling from general
        // priority. Prefer two distinct cards when both can help this lane.
        const auto* threat = board.lanes[side].threat;
        if (!threat)
            continue;
        const auto strong = best([&](const Entry& e) {
            return e.guard[side] == unavailable ? unavailable :
                   e.guard[side] + stopping_power(e.option, *threat) + .12 * e.option.priority;
        }, true);
        if (strong < 0)
            continue;
        append(strong, true);
        const int strong_slot = slot_of(pool.entries[strong].option);
        const auto cheap = best([&](const Entry& e) {
            if (e.guard[side] == unavailable || slot_of(e.option) == strong_slot)
                return unavailable;
            return -2.5 * e.option.cost + .4 * e.guard[side];
        }, true);
        append(cheap, true);
        if (threat->stats && threat->stats->buildings_only.value_or(false))
            append(best([&](const Entry& e) {
                if (e.guard[side] == unavailable || e.option.card->kind != cr::cards::Kind::building)
                    return unavailable;
                return e.guard[side] - .25 * e.option.cost;
            }, true), true);
    }
    auto one = [&](Intent intent, int side = -1) {
        append(best([&](const Entry& e) {
            return e.option.intent == intent && (side < 0 || lane(e.option.p) == side) ?
                   e.option.priority - .4 * e.option.cost : unavailable;
        }));
    };
    for (int i = 0; i < static_cast<int>(pool.entries.size()); ++i)
        if (pool.entries[i].option.intent == Intent::ability)
            append(i);
    for (int side : {board.focus, 1 - board.focus}) {
        one(Intent::rush, side);
        one(Intent::remote, side);
        one(Intent::support, side);
        one(Intent::pocket, side);
    }
    one(Intent::spell);
    one(Intent::siege);
    one(Intent::cycle);
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (slot_count[slot])
            continue;
        append(best([&](const Entry& e) {
            return slot_of(e.option) == slot ? e.option.priority : unavailable;
        }));
    }
    if (!block && !finish && pool.elixir >= 5. &&
        std::ranges::none_of(board.lanes, [](const auto& lane) { return lane.threat; })) {
        for (int side : {board.focus,1-board.focus})
            for (bool outer : {true,false})
                for (int slot = 0; slot < cr::hand_size && result.size() < limit; ++slot)
                    append(pool.flank(slot,side,outer));
    }
    while (result.size() < limit) {
        const int index = best([&](const Entry& e) {
            const int slot = slot_of(e.option);
            return e.option.priority - (slot < 0 ? 0. : .65 * slot_count[slot]);
        });
        if (index < 0)
            break;
        append(index);
    }
    return result;
}

}  // namespace plans
