// The discrete movement and simultaneous damage model draws on
// bots/strong/forecast.hpp (CR Online Benchmark contributors, Apache-2.0).
#pragma once
#include "tactics.hpp"

#include <chrono>

namespace s1::forecast {
using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;

struct Fighter {
    Position point;
    double health, max_health, damage, range, speed, min_range, value, delay;
    bool own, flying, hits_air, hits_ground, only_buildings, splash, building, tower, king;
};
using Field = std::vector<Fighter>;

inline Fighter piece(const Stats* stats, Position place, double health, double full, double value,
                     bool own, bool building, double delay) {
    Fighter result{place, health, full, 135., 1.2, 1., 0., value, delay,
                   own, false, false, true, false, false, building, false, false};
    if (stats) {
        result.damage = hit_rate(*stats);
        result.range = stats->range.value_or(1250) / 1000.;
        result.min_range = stats->minimum_range.value_or(0) / 1000.;
        result.speed = std::clamp(stats->move_speed.value_or(60) / 60., .45, 2.4);
        result.flying = stats->flying.value_or(false);
        result.hits_air = stats->targets_air.value_or(false);
        result.hits_ground = stats->targets_ground.value_or(true);
        result.only_buildings = stats->buildings_only.value_or(false);
        result.splash = stats->splash.value_or(false);
    }
    if (building)
        result.speed = 0.;
    return result;
}

inline bool awake(const cr::Tower& tower, const Board& board) {
    if (tower.tower_kind != "king" || tower.hitpoints != tower.max_hitpoints)
        return true;
    return std::ranges::any_of(board.obs.towers, [&](const cr::Tower& side) {
        return side.owner == tower.owner && side.tower_kind != "king" && !side.active.value_or(false);
    });
}

inline Field observe(const Board& board) {
    Field field;
    field.reserve(board.units.size() + 6);
    for (const auto& t : board.obs.towers) {
        if (!t.active.value_or(false) || !t.position)
            continue;
        const bool king = t.tower_kind == "king";
        const double health = t.hitpoints.value_or(4858);
        field.push_back({position(board.obs, *t.position), health, double(t.max_hitpoints.value_or(4858)),
                         awake(t, board) ? (king ? 187. : 208.) : 0., king ? 7. : 7.5, 0., 0., 0., 0.,
                         t.owner == board.obs.owner, false, true, true, false, false, true, true, king});
    }
    for (const auto& unit : board.units) {
        const auto& e = *unit.entity;
        const auto remaining = e.deployment_runtime ? e.deployment_runtime->remaining_native_ms.value_or(0) : 0;
        auto fighter = piece(unit.stats, unit.point, unit.health, e.max_hitpoints.value_or(e.hitpoints.value()),
                             unit.material, e.owner == board.obs.owner, e.entity_kind == "building",
                             remaining / 1000.);
        fighter.flying = unit.flying;
        if (e.name == InfernoTower.stats.unit || e.name == InfernoDragon.stats.unit)
            fighter.damage = 385.;
        field.push_back(fighter);
    }
    return field;
}

inline bool can_hit(const Fighter& actor, const Fighter& target) {
    return target.own != actor.own && target.health > 0. &&
           (!actor.only_buildings || target.building) &&
           (target.flying ? actor.hits_air : actor.hits_ground);
}

inline void move(Fighter& actor, Position goal, double interval) {
    const double river = 16.;
    if (!actor.flying && (actor.point.y - river) * (goal.y - river) < 0. &&
        std::abs(actor.point.y - river) > .65) {
        const double bridge = lane_x(lane(actor.point));
        if (std::abs(actor.point.x - bridge) > 1.05)
            goal = {bridge, actor.point.y < river ? 15.3 : 16.7};
        else
            goal = {bridge, actor.point.y < river ? 16.7 : 15.3};
    }
    const double distance = std::sqrt(distance_squared(goal, actor.point));
    if (distance <= .01)
        return;
    const double fraction = std::min(1., interval * actor.speed / distance);
    actor.point.x += (goal.x - actor.point.x) * fraction;
    actor.point.y += (goal.y - actor.point.y) * fraction;
}

inline std::optional<double> value(Field field, bool late, Deadline deadline) {
    constexpr double interval = .65;
    constexpr int steps = 13;
    std::vector<double> damage(field.size());
    for (int step = 0; step < steps; ++step) {
        if (Clock::now() >= deadline)
            return std::nullopt;
        std::ranges::fill(damage, 0.);
        for (auto& actor : field) {
            if (actor.health <= 0. || actor.damage <= 0.)
                continue;
            if (actor.delay > 0.) {
                actor.delay -= interval;
                continue;
            }
            std::size_t best = field.size();
            double nearest = 1e5;
            const double range = actor.range + .35;
            for (std::size_t i = 0; i < field.size(); ++i) {
                const auto& target = field[i];
                if (!can_hit(actor, target))
                    continue;
                // Prefer troops that are already able to intercept this unit.
                const double distance = distance_squared(actor.point, target.point);
                const double reach = range + (target.building ? .95 : 0.);
                if ((actor.speed == 0. && distance > reach * reach) ||
                    (!target.building && distance > std::max(30.25, reach * reach)) ||
                    distance < actor.min_range * actor.min_range || distance >= nearest)
                    continue;
                nearest = distance;
                best = i;
            }
            if (best == field.size())
                continue;
            const auto& target = field[best];
            const double reach = range + (target.building ? .95 : 0.);
            if (nearest > reach * reach) {
                if (actor.speed > 0.)
                    move(actor, target.point, interval);
                continue;
            }
            const double dealt = actor.damage * interval;
            damage[best] += dealt;
            if (actor.splash) {
                for (std::size_t i = 0; i < field.size(); ++i) {
                    if (i != best && can_hit(actor, field[i]) &&
                        distance_squared(target.point, field[i].point) < 2.25)
                        damage[i] += dealt * .8;
                }
            }
        }
        for (std::size_t i = 0; i < field.size(); ++i)
            field[i].health -= damage[i];
    }
    double score = 0.;
    std::array<double, 2> minimum{1., 1.};
    for (const auto& actor : field) {
        const double health = std::max(0., actor.health);
        double worth = 0.;
        if (actor.tower) {
            const double penalty = actor.king ? 44. : (late ? 20. : 11.);
            worth = health / (late ? 155. : 205.) + (health > 0. ? penalty : 0.);
            minimum[actor.own] = std::min(minimum[actor.own], health / std::max(1., actor.max_health));
        } else if (health > 0.) {
            const double depth = actor.own ? actor.point.y : 32. - actor.point.y;
            worth = actor.value * std::clamp(health / std::max(1., actor.max_health), .15, 1.2) *
                    (.72 + std::clamp(depth / 31., 0., 1.));
        }
        score += actor.own ? worth : -worth;
    }
    return score + (late ? 4. * (minimum[1] - minimum[0]) : 0.);
}

inline void deploy(Field& field, const Stats& stats, cr::Id id, Position point, double cost,
                   bool own, bool building, double delay) {
    const int count = std::clamp(stats.count.value_or(1), 1, 5);
    const double health = stats.ranked_hitpoints.value_or(650);
    for (int index = 0; index < count; ++index) {
        const double spread = (index - (count - 1.) / 2.) * .66;
        auto fighter = piece(&stats, {point.x + spread, point.y}, health, health, cost / count,
                             own, building, delay);
        if (id == ZapMachine.id)
            fighter.damage = 410.;
        if (id == InfernoTower.id || id == InfernoDragon.id)
            fighter.damage = 385.;
        field.push_back(fighter);
    }
}

inline constexpr double activation_wait = 1.35;

inline bool apply(Field& field, const Candidate& candidate) {
    const auto& card = *candidate.card;
    const auto& stats = *candidate.stats;
    if (candidate.spell_damage > 0.) {
        if (card.id == Lightning.id || card.id == Freeze.id || card.id == Tornado.id ||
            card.id == Rage.id || card.id == RoyalDelivery.id)
            return false;
        const double radius = stats.spell_radius.value_or(2000) / 1000.;
        for (auto& target : field) {
            if (target.own || (target.flying && !stats.targets_air.value_or(false)) ||
                !spell_hits(card, candidate.point, target.point, radius, target.tower ? .55 : 0.))
                continue;
            const double damage = target.tower ? card.ranked_crown_damage : candidate.spell_damage;
            // Moving units can leave a persistent effect. Towers cannot.
            target.health -= damage * (card.id == Poison.id && !target.building ? .64 : .88);
        }
        return true;
    }
    if (remote(card.id))
        return false;
    deploy(field, stats, card.id, candidate.point, candidate.cost, true, card.kind == Kind::building,
           activation_wait);
    return true;
}

inline const Card* observed_reply(const Ledger& ledger, const Candidate& candidate) {
    if (!candidate.stats->buildings_only.value_or(false) && !siege(candidate.card->id) &&
        candidate.point.y < 12.)
        return nullptr;
    const bool air = candidate.stats->flying.value_or(false);
    const Card* best = nullptr;
    double quality = 0.;
    for (const auto& [id, played_at] : ledger.seen) {
        const auto* card = find(id);
        if (!card || ledger.plays - played_at < 4 || card->base_cost > ledger.upper + 1. ||
            card->kind == Kind::spell || card->stats.buildings_only.value_or(false) ||
            (air && !card->stats.targets_air.value_or(false)))
            continue;
        const double grade = hit_rate(card->stats) / (card->base_cost + .7) +
                             (card->kind == Kind::building ? 30. : 0.);
        if (grade > quality) {
            quality = grade;
            best = card;
        }
    }
    return best;
}

inline double future_cost(const Board& board, const Candidate& candidate) {
    const double current = board.obs.effective_elixir.value_or(0.);
    const double income = 1.6 * board.obs.elixir_multiplier.value_or(1.);
    const double future = std::min(10., current - candidate.cost + income);
    const int attacked = lane(candidate.point);
    const double other_danger = Board::residual(board.lanes[1 - attacked]);
    return .22 * candidate.cost + std::max(0., 3.4 - future) * (.42 + .23 * other_danger);
}

// Reserve a short response window when a revealed fast threat can end overtime.
inline const cr::Tower* vulnerable_tower(const Board& board, const Ledger& ledger) {
    if (board.obs.phase != "overtime")
        return nullptr;
    const cr::Tower* target = nullptr;
    for (const auto& side : board.lanes) {
        if (side.own && side.own->tower_kind != "king" && side.own->hitpoints.value_or(4858) <= 750 &&
            (!target || side.own->hitpoints < target->hitpoints))
            target = side.own;
    }
    if (!target || !target->position)
        return nullptr;

    const bool ready_pressure = std::ranges::any_of(ledger.seen, [&](const auto& reveal) {
        const auto* card = find(reveal.first);
        if (!card || ledger.out_of_cycle(card->id) || card->base_cost > 4 ||
            card->base_cost > ledger.upper + .75)
            return false;
        return remote(card->id) || (card->stats.buildings_only.value_or(false) &&
                                    card->stats.move_speed.value_or(0) >= 90);
    });
    return ready_pressure ? target : nullptr;
}

inline bool preserves_reserve(const Board& board, const cr::Tower* vulnerable, const Candidate& candidate) {
    if (!vulnerable || !candidate.card || candidate.cost < 5. || candidate.score >= 90. ||
        candidate.card->kind != Kind::troop || !candidate.stats->buildings_only.value_or(false) ||
        candidate.point.y >= 8. || lane(candidate.point) == lane(position(board.obs, *vulnerable->position)))
        return true;
    // A rear tank across the board cannot answer a fast attack on this tower.
    const double elixir = board.obs.effective_elixir.value_or(0.);
    const double reaction_income = .25 * board.obs.elixir_multiplier.value_or(1.);
    return elixir - candidate.cost + reaction_income >= 3.;
}

inline cr::Action choose(const Board& board, const Ledger& ledger, const std::vector<Candidate>& actions) {
    const auto* vulnerable = vulnerable_tower(board, ledger);
    const auto eligible = [&](const Candidate& candidate) {
        return preserves_reserve(board, vulnerable, candidate);
    };
    const auto first = std::ranges::find_if(actions, eligible);
    if (first == actions.end())
        return cr::wait();
    const auto& leading = *first;
    const auto fallback = leading.score > 0. ? leading.action : cr::wait();
    if (leading.score >= 90. || board.units.size() > 27)
        return fallback;
    const auto deadline = Clock::now() + std::chrono::milliseconds(4);
    const auto initial = observe(board);
    const auto idle = value(initial, board.late, deadline);
    if (!idle)
        return fallback;

    // Put at most three placements of any one card into the short horizon.
    std::array<int, cr::hand_size> placements{};
    int searched = 0;
    double best = 0.;
    cr::Action decision = cr::wait();
    for (const auto& candidate : actions) {
        if (candidate.score < -2.5 || searched >= 9)
            break;
        if (!eligible(candidate))
            continue;
        double estimate = candidate.score;
        if (candidate.card) {
            const int slot = std::get<cr::Play>(candidate.action).slot;
            if (placements[slot]++ >= 3)
                continue;
            ++searched;
            auto with_play = initial;
            if (apply(with_play, candidate)) {
                const auto board_value = value(with_play, board.late, deadline);
                if (!board_value)
                    return fallback;
                double gain = *board_value - *idle;
                const auto* reply = candidate.spell_damage <= 0. ? observed_reply(ledger, candidate) : nullptr;
                if (reply && gain > 0.) {
                    const double y = std::clamp(candidate.point.y + 4.8, 18.5, 24.);
                    const Position p{candidate.point.x, y};
                    // Subtract the reply's value in the waiting line as well.
                    auto idle_reply = initial;
                    auto play_reply = with_play;
                    for (auto* field : {&idle_reply, &play_reply})
                        deploy(*field, reply->stats, reply->id, p, reply->base_cost, false,
                               reply->kind == Kind::building, 2.7);
                    const auto defended = value(play_reply, board.late, deadline);
                    const auto idle_defended = value(idle_reply, board.late, deadline);
                    if (!defended || !idle_defended)
                        return fallback;
                    const double countered = *defended - *idle_defended;
                    gain -= .33 * std::max(0., gain - countered);
                }
                estimate += .82 * std::clamp(gain, -8., 8.) - future_cost(board, candidate);
            }
        }
        if (estimate > best) {
            best = estimate;
            decision = candidate.action;
        }
    }
    return decision;
}
}  // namespace s1::forecast
