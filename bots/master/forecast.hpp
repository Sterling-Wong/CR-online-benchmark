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
    double arrival = 0.;
    double one_hit_damage = 0.;
    double crown_modifier = 1.;
    bool own = false, flying = false, hits_air = false, hits_ground = false, only_buildings = false;
    bool splash = false, building = false, tower = false, king = false;
};
using Field = std::vector<Fighter>;

inline Fighter piece(const Stats* stats, Position place, double health, double full, double value,
                     bool own, bool building, double delay) {
    Fighter result{place, health, full, 135., 1.2, 1., 0., value, delay};
    result.own = own;
    result.building = building;
    result.hits_ground = true;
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
        if (stats->unit == Wallbreakers.stats.unit || stats->unit == IceSpirits.stats.unit ||
            stats->unit == ElectroSpirit.stats.unit || stats->unit == FireSpirits.stats.unit)
            result.one_hit_damage = stats->ranked_damage.value_or(0);
        if (stats->unit == Miner.stats.unit)
            result.crown_modifier = .35;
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
        Fighter tower{position(board.obs, *t.position), health, double(t.max_hitpoints.value_or(4858)),
                      awake(t, board) ? (king ? 187. : 208.) : 0., king ? 7. : 7.5, 0., 0., 0., 0.};
        tower.own = t.owner == board.obs.owner;
        tower.hits_air = tower.hits_ground = tower.building = tower.tower = true;
        tower.king = king;
        field.push_back(tower);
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

inline bool can_hit(const Fighter& actor, const Fighter& target, double time) {
    return target.own != actor.own && target.health > 0. && target.arrival <= time &&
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

inline std::optional<double> value(Field field, const Board& board, Deadline deadline, int steps = 14) {
    constexpr double interval = .6;
    std::vector<double> damage(field.size());
    std::vector<Position> next_positions(field.size());
    double time = 0.;
    for (int step = 0; step < steps; ++step, time += interval) {
        if (Clock::now() >= deadline)
            return std::nullopt;
        std::ranges::fill(damage, 0.);
        for (std::size_t index = 0; index < field.size(); ++index) {
            auto& actor = field[index];
            next_positions[index] = actor.point;
            if (actor.health <= 0. || actor.arrival > time || actor.delay > time)
                continue;
            std::size_t best = field.size();
            double nearest = 1e5;
            const double range = actor.range + .35;
            for (std::size_t i = 0; i < field.size(); ++i) {
                const auto& target = field[i];
                if (!can_hit(actor, target, time))
                    continue;
                // Prefer troops that are already able to intercept this unit.
                const double distance = distance_squared(actor.point, target.point);
                const double reach = range + (target.building ? .95 : 0.);
                if ((actor.speed == 0. && (actor.damage <= 0. || distance > reach * reach)) ||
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
                if (actor.speed > 0.) {
                    auto moved = actor;
                    move(moved, target.point, interval);
                    next_positions[index] = moved.point;
                }
                continue;
            }
            const double dealt = actor.one_hit_damage > 0. ? actor.one_hit_damage : actor.damage * interval;
            damage[best] += target.tower ? actor.crown_modifier * dealt : dealt;
            if (actor.one_hit_damage > 0.)
                damage[index] += actor.health;
            if (actor.splash) {
                for (std::size_t i = 0; i < field.size(); ++i) {
                    if (i != best && can_hit(actor, field[i], time) &&
                        distance_squared(target.point, field[i].point) < 2.25)
                        damage[i] += dealt * .8;
                }
            }
        }
        bool tower_fell = false;
        std::array<bool, 2> wake{};
        for (std::size_t i = 0; i < field.size(); ++i) {
            auto& actor = field[i];
            actor.point = next_positions[i];
            const bool fell = actor.tower && actor.health > 0. && damage[i] >= actor.health;
            wake[actor.own] = wake[actor.own] || (fell && !actor.king);
            if (actor.king && damage[i] > 0.)
                actor.damage = 187.;
            tower_fell = tower_fell || (fell && (actor.king || board.obs.phase == "overtime"));
            actor.health -= damage[i];
        }
        if (tower_fell)
            break;
        for (auto& actor : field)
            if (actor.king && wake[actor.own])
                actor.damage = 187.;
    }
    double score = 0.;
    std::array<double, 2> minimum{1., 1.};
    for (const auto& actor : field) {
        const double health = std::max(0., actor.health);
        double worth = 0.;
        if (actor.tower) {
            const double penalty = actor.king ? 44. : (board.late ? 20. : 11.);
            worth = health / (board.late ? 155. : 205.) + (health > 0. ? penalty : 0.);
            minimum[actor.own] = std::min(minimum[actor.own], health / 4858.);
        } else if (health > 0. && actor.arrival <= time) {
            const double depth = actor.own ? actor.point.y : 32. - actor.point.y;
            worth = actor.value * std::clamp(health / std::max(1., actor.max_health), .15, 1.2) *
                    (.72 + std::clamp(depth / 31., 0., 1.));
        }
        score += actor.own ? worth : -worth;
    }
    return score + (board.late ? 4. * (minimum[1] - minimum[0]) : 0.);
}

inline void deploy(Field& field, const Stats& stats, cr::Id id, Position point, double cost,
                   bool own, bool building, double delay, double arrival = 0.) {
    const int count = std::clamp(stats.count.value_or(1), 1, 5);
    const double health = stats.ranked_hitpoints.value_or(650);
    for (int index = 0; index < count; ++index) {
        const double spread = (index - (count - 1.) / 2.) * .66;
        auto fighter = piece(&stats, {point.x + spread, point.y}, health, health, cost / count,
                             own, building, delay);
        fighter.arrival = arrival;
        if (id == ZapMachine.id)
            fighter.damage = 410.;
        if (id == InfernoTower.id || id == InfernoDragon.id)
            fighter.damage = 385.;
        field.push_back(fighter);
    }
}

inline constexpr double activation_wait = 1.35;

inline void summon(Field& field, const Stats& stats, Position point, double delay) {
    point.x = std::clamp(point.x, .5, 17.5);
    point.y = std::clamp(point.y, .5, 31.5);
    const double hp = stats.ranked_hitpoints.value_or(130);
    auto body = piece(&stats, point, hp, hp, .25, true, false, delay);
    body.arrival = delay;
    field.push_back(body);
}

inline void deploy_remote(Field& field, const Candidate& candidate) {
    const auto id = candidate.card->id;
    const auto p = candidate.point;
    if (id == Miner.id) {
        deploy(field, *candidate.stats, id, p, candidate.cost, true, false, 1.8, 1.8);
        return;
    }
    if (id == GoblinBarrel.id) {
        for (const auto offset : std::array{Position{-.9, .1}, Position{.8, .15}, Position{0., 1.}})
            summon(field, Goblins.stats, {p.x + offset.x, p.y + offset.y}, 2.0);
        return;
    }
    if (id == GoblinDrill.id) {
        for (int i = 0; i < 3; ++i)
            summon(field, Goblins.stats, {p.x + .4, p.y + .3}, 1.8 + 1.7 * i);
        return;
    }

    // A fixed sample of Graveyard spawn locations and times covers the whole area.
    // Ignore speculative late spawns outside the short horizon.
    constexpr std::array offsets{Position{1.9, .7}, Position{-.9, -1.4}, Position{.8, -1.9},
                                 Position{-1.6, 1.1}, Position{1.3, 1.6}, Position{.1, -.5},
                                 Position{-2.0, .1}, Position{.3, 1.5}};
    const double inward = lane(p) ? -1. : 1.;
    for (std::size_t i = 0; i < offsets.size(); ++i)
        summon(field, Skeletons.stats, {p.x + inward * offsets[i].x, p.y + offsets[i].y}, 2.0 + .74 * i);
}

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
            if (target.king && damage > 0.)
                target.damage = 187.;
        }
        return true;
    }
    if (remote(card.id)) {
        deploy_remote(field, candidate);
        return true;
    }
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

inline bool staging_tank(const Candidate& candidate) {
    return candidate.card && candidate.card->kind == Kind::troop && candidate.cost >= 5. &&
           candidate.stats->buildings_only.value_or(false) && candidate.stats->move_speed.value_or(60) <= 75 &&
           candidate.point.y < 9.;
}

struct FollowUp {
    const Card* card = nullptr;
    double cost = 0., elapsed = 0.;
};

inline FollowUp support_for(const Board& board, const Candidate& candidate) {
    const auto& obs = board.obs;
    const double elixir = obs.effective_elixir.value_or(0.);
    if (!staging_tank(candidate) || board.late || elixir < 9.2 ||
        std::ranges::any_of(board.lanes, [](const Lane& lane) { return Board::residual(lane) > 2.0; }))
        return {};
    const double rate = obs.elixir_multiplier.value_or(1.) / 2.8;
    const auto slot = std::get<cr::Play>(candidate.action).slot;
    FollowUp best;
    double quality = 0.;
    auto consider = [&](cr::Id id, std::optional<double> effective_cost) {
        const auto* card = find(id);
        if (!card || card->kind != Kind::troop || card->stats.buildings_only.value_or(false) ||
            card->stats.ranked_hitpoints.value_or(0) < 300 || remote(id))
            return;
        const double cost = effective_cost.value_or(card->base_cost);
        const double elapsed = std::max(3.3, (candidate.cost + cost + .5 - elixir) / rate);
        if (elapsed > 6.)
            return;
        const double grade = .002 * hit_rate(card->stats) + .75 * card->stats.splash.value_or(false) +
                             .60 * card->stats.targets_air.value_or(false) - .13 * cost - .09 * elapsed;
        if (grade > quality) {
            quality = grade;
            best = {card, cost, elapsed};
        }
    };
    for (int index = 0; index < cr::hand_size; ++index) {
        if (index == slot || !obs.placements[index] || !obs.hand_slots[index])
            continue;
        const auto& current = *obs.placements[index];
        consider(current.effective_card_id.value_or(current.visible_card_id.value_or(0)), current.effective_cost);
    }
    consider(obs.own_player().next_card.value_or(0), std::nullopt);
    return best;
}

inline std::optional<double> supported_advance(const Field& initial, const Field& with_play, const Board& board,
                                               const Candidate& candidate, const FollowUp& follow_up, Deadline deadline) {
    constexpr int steps = 27;
    auto combined = with_play;
    auto supported = initial;
    const auto& card = *follow_up.card;
    const double rounded_elapsed = std::max(0., follow_up.elapsed - activation_wait);
    const double front = candidate.point.y + rounded_elapsed * candidate.stats->move_speed.value_or(60) / 60.;
    const Position point{candidate.point.x, std::clamp(front - 1.6, 2., 13.5)};
    const double delay = follow_up.elapsed + activation_wait;
    for (auto* field : {&combined, &supported})
        deploy(*field, card.stats, card.id, point, follow_up.cost, true, false, delay, delay);
    const auto joint = value(combined, board, deadline, steps);
    const auto support_only = value(supported, board, deadline, steps);
    if (!joint || !support_only)
        return std::nullopt;
    return *joint - *support_only;
}

inline double future_cost(const Board& board, const Candidate& candidate) {
    const double current = board.obs.effective_elixir.value_or(0.);
    const double income = 1.6 * board.obs.elixir_multiplier.value_or(1.);
    const double future = std::min(10., current - candidate.cost + income);
    const int attacked = lane(candidate.point);
    const double other_danger = Board::residual(board.lanes[1 - attacked]);
    const double saved = std::min(10., current + income);
    return .60 * (saved - future) + std::max(0., 3.4 - future) * (.52 + .28 * other_danger);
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
    const auto deadline = Clock::now() + std::chrono::milliseconds(5);
    const auto initial = observe(board);
    const auto idle = value(initial, board, deadline);
    if (!idle)
        return fallback;

    // Retain a second placement for each card and a dedicated rear tank line.
    std::array<int, cr::hand_size> placements{};
    bool planned_tank = false;
    bool evaluated = false;
    double best = 0.;
    cr::Action decision = cr::wait();
    for (const auto& candidate : actions) {
        if (candidate.score < -2.5 && !staging_tank(candidate))
            continue;
        if (!eligible(candidate))
            continue;
        double estimate = candidate.score;
        if (candidate.card) {
            const int slot = std::get<cr::Play>(candidate.action).slot;
            const bool tank = staging_tank(candidate);
            const auto follow_up = tank && !planned_tank ? support_for(board, candidate) : FollowUp{};
            if (placements[slot] >= 2 && !follow_up.card)
                continue;
            ++placements[slot];
            auto with_play = initial;
            if (apply(with_play, candidate)) {
                const auto board_value = value(with_play, board, deadline);
                if (!board_value)
                    return evaluated ? decision : fallback;
                double gain = *board_value - *idle;
                if (follow_up.card) {
                    planned_tank = true;
                    if (const auto planned = supported_advance(initial, with_play, board, candidate, follow_up, deadline))
                        gain += .40 * std::max(0., *planned - gain);
                }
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
                    const auto defended = value(play_reply, board, deadline);
                    const auto idle_defended = value(idle_reply, board, deadline);
                    if (!defended || !idle_defended)
                        return evaluated ? decision : fallback;
                    const double countered = *defended - *idle_defended;
                    gain -= .33 * std::max(0., gain - countered);
                }
                if (remote(candidate.card->id))
                    gain *= .74;  // Sampled spawns cannot model an unrevealed counter.
                estimate += .82 * std::clamp(gain, -10., 10.) - future_cost(board, candidate);
            }
        }
        evaluated = true;
        if (estimate > best) {
            best = estimate;
            decision = candidate.action;
        }
    }
    return decision;
}
}  // namespace s1::forecast
