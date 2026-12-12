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
    double attack_interval = 1.25;
    double attack_at = 0.;
    int target = -1;
    bool engaged = false;
    double dash_range = 0., landing = -1.;
    double run = 0., charge_distance = 0.;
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
        // Speed 60 covers 1200 arena units per second (20 native ticks).
        result.speed = std::clamp(stats->move_speed.value_or(60) / 50., .5, 3.);
        result.attack_interval = std::max(.25, stats->hit_speed_ms.value_or(1250) / 1000.);
        result.flying = stats->flying.value_or(false);
        result.hits_air = stats->targets_air.value_or(false);
        result.hits_ground = stats->targets_ground.value_or(true);
        result.only_buildings = stats->buildings_only.value_or(false);
        result.splash = stats->splash.value_or(false);
        if (stats->unit == Assassin.stats.unit)
            result.dash_range = 6.;
        if (stats->unit == MegaKnight.stats.unit)
            result.dash_range = 5.;
        if (stats->unit == Prince.stats.unit || stats->unit == RamRider.stats.unit)
            result.charge_distance = 2.5;
        if (stats->unit == DarkPrince.stats.unit || stats->unit == "DarkPrinceHero")
            result.charge_distance = 3.;
        if (stats->unit == Wallbreakers.stats.unit || stats->unit == IceSpirits.stats.unit ||
            stats->unit == ElectroSpirit.stats.unit || stats->unit == FireSpirits.stats.unit)
            result.one_hit_damage = stats->ranked_damage.value_or(0);
        if (stats->unit == Miner.stats.unit)
            result.crown_modifier = .2;  // S1 Miner deals 62 of 310 damage to a crown tower.
    }
    if (building)
        result.speed = 0.;
    return result;
}

inline bool awake(const cr::Tower& tower, const Board& board) {
    if (tower.tower_kind != "king" || tower.hitpoints != tower.max_hitpoints)
        return true;
    // Destroyed towers may be omitted from the live public view.
    for (const auto& player : board.obs.players)
        if (player.owner != tower.owner && player.crowns > 0)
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
        constexpr double princess_hit = 173.;
        constexpr double princess_interval = .8;
        Fighter tower{position(board.obs, *t.position), health, double(t.max_hitpoints.value_or(4858)),
                      awake(t, board) ? (king ? 187. : princess_hit / princess_interval) : 0.,
                      king ? 7. : 7.5, 0., 0., 0., 0.};
        tower.attack_interval = king ? 1. : princess_interval;
        tower.own = t.owner == board.obs.owner;
        tower.hits_air = tower.hits_ground = tower.building = tower.tower = true;
        tower.king = king;
        field.push_back(tower);
    }
    for (const auto& unit : board.units) {
        const auto& e = *unit.entity;
        const auto remaining = e.deployment_runtime ? e.deployment_runtime->remaining_native_ms.value_or(0) : 0;
        auto fighter = piece(unit.stats, unit.point, unit.health, e.max_hitpoints.value_or(static_cast<int>(unit.health)),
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

inline constexpr double simulation_step = .4;
inline constexpr int local_steps = 20;
inline constexpr double queue_seconds = 1.; // 20 ticks before the native play is executed.
inline constexpr double activation_wait = queue_seconds + 1.;

inline double spell_delay(const Card& card) {
    if (card.id == Rocket.id)
        return queue_seconds + 1.55;
    if (card.id == Fireball.id || card.id == Arrows.id)
        return queue_seconds + .6;
    return queue_seconds + .25;
}

inline void apply_spell_damage(const Candidate& cast, const Field& field, std::vector<double>& damage,
                               std::vector<bool>& struck, double time) {
    const auto& card = *cast.card;
    const auto& stats = *cast.stats;
    const double radius = stats.spell_radius.value_or(2000) / 1000.;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const auto& target = field[i];
        if (target.own || target.health <= 0. || target.arrival > time || struck[i] ||
            (target.flying && !stats.targets_air.value_or(false)) ||
            !spell_hits(card, cast.point, target.point, radius, target.tower ? .55 : 0.))
            continue;
        double starts = spell_delay(card);
        if (card.id == Log.id || card.id == BarbLog.id) {
            const double edge = target.tower ? 1.5 : .35;
            starts += std::max(0., target.point.y - cast.point.y - .6 - edge) / 4.;
        }
        const double dealt = target.tower ? card.ranked_crown_damage
                                          : unit_damage(card, cast.spell_damage, target.building);
        if (card.id == Earthquake.id) {
            // The three one-second pulses can catch different targets.
            // Use half-open intervals to count a boundary hit exactly once.
            for (int pulse = 1; pulse <= 3; ++pulse) {
                const double at = queue_seconds + pulse;
                if (time + 1e-6 < at && time + simulation_step + 1e-6 >= at)
                    damage[i] += dealt / 3.;
            }
        } else if (card.id == Poison.id) {
            const double before = std::clamp(time - starts, 0., 8.);
            const double after = std::clamp(time + simulation_step - starts, 0., 8.);
            damage[i] += dealt * ((after - before) / 8.);
        } else if (time <= starts && time + simulation_step >= starts) {
            damage[i] += dealt;
            struck[i] = true;
        }
    }
}

inline double reach(const Fighter& actor, const Fighter& target) {
    if (actor.tower)
        return actor.range + (target.building ? .65 : .35);
    // Troop range ends at the tower edge. In stationary contacts a
    // six-tile shooter stops about 7.5 tiles from the tower centre.
    return actor.range + (target.tower ? 1.5 : (target.building ? .78 : .35));
}

// A dash commits to the selected target until contact or its death.
// Approximate the wind-up and travel on the same clock as normal hits.
inline bool begin_dash(Fighter& actor, const Fighter& target, double time) {
    const double edge = target.tower ? 1.5 : target.building ? .78 : .35;
    const double gap = std::sqrt(distance_squared(actor.point, target.point)) - edge;
    if (gap < 3.5 || gap > actor.dash_range || time < actor.attack_at)
        return false;
    actor.landing = time + (actor.dash_range == 6. ? .8 + gap / 10. : 1.6);
    return true;
}

inline int choose_target(Fighter& actor, const Field& field, double now) {
    if (actor.target >= 0) {
        const auto& prior = field[static_cast<std::size_t>(actor.target)];
        const double range = reach(actor, prior) + (actor.speed > 0. ? 1.1 : 0.);
        const double gap = distance_squared(actor.point, prior.point);
        if (actor.landing >= 0.) {
            if (can_hit(actor, prior, now))
                return actor.target;
            actor.landing = -1.;
        }
        if (can_hit(actor, prior, now) && gap <= range * range && gap >= actor.min_range * actor.min_range)
            return actor.target;
    }
    int selected = -1;
    double best = 1e5;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const auto& target = field[i];
        if (!can_hit(actor, target, now))
            continue;
        const double distance = distance_squared(actor.point, target.point);
        const double range = reach(actor, target);
        const double vision = std::max(5.5, range);
        if ((actor.speed == 0. && (actor.damage <= 0. || distance > range * range)) ||
            (!target.building && distance > vision * vision) || distance < actor.min_range * actor.min_range)
            continue;
        const bool cross_lane = !actor.flying && actor.speed > 0. && lane(actor.point) != lane(target.point) &&
                                (actor.point.y - 16.) * (target.point.y - 16.) < 0.;
        const double route_penalty = cross_lane ? 18. : 0.;
        if (distance + route_penalty < best) {
            selected = static_cast<int>(i);
            best = distance + route_penalty;
        }
    }
    return selected;
}

inline double next_swing(double due, double now, double period) {
    return std::max(now - simulation_step, due) + period;
}

// Keep an actual finish distinct from a material advantage. Equal trades
// within one coarse interval have unknown ordering, so value them neutrally.
inline constexpr double finish_value = 1000.;

inline std::optional<double> value(Field field, const Board& board, Deadline deadline,
                                   int steps = local_steps, const Candidate* cast = nullptr) {
    constexpr double interval = simulation_step;
    std::vector<double> damage(field.size());
    std::vector<bool> struck(cast ? field.size() : 0);
    std::vector<Position> next_positions(field.size());
    const auto& obs = board.obs;
    const auto enemy = std::ranges::find(obs.players, 1 - obs.owner, &cr::Player::owner);
    const int margin = enemy == obs.players.end() ? 0 : obs.own_player().crowns - enemy->crowns;
    int lead = margin;
    bool sudden = obs.phase == "overtime";
    const int remaining_ms = obs.remaining_ms.value_or(180000);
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
            const int best = choose_target(actor, field, time);
            if (best < 0) {
                actor.target = -1;
                actor.engaged = false;
                continue;
            }
            const auto& target = field[static_cast<std::size_t>(best)];
            const double nearest = distance_squared(actor.point, target.point);
            const double range = reach(actor, target);
            const bool changed_target = best != actor.target;
            actor.target = best;
            if (actor.dash_range > 0. && actor.landing < 0. && nearest > range * range)
                begin_dash(actor, target, time);
            const bool dash = actor.landing >= 0.;
            if (dash) {
                if (time + .5 * interval < actor.landing)
                    continue;
                const double gap = std::max(.01, std::sqrt(nearest));
                const double fraction = std::max(0., 1. - range / gap);
                next_positions[index] = {actor.point.x + fraction * (target.point.x - actor.point.x),
                                         actor.point.y + fraction * (target.point.y - actor.point.y)};
                actor.landing = -1.;
                actor.attack_at = time;
            }
            const bool charging = actor.charge_distance > 0. && actor.run >= actor.charge_distance;
            if (!dash && nearest > range * range) {
                actor.engaged = false;
                if (actor.speed > 0.) {
                    auto moved = actor;
                    if (charging)
                        moved.speed *= 2.;
                    move(moved, target.point, interval);
                    if (actor.charge_distance > 0.)
                        actor.run += std::sqrt(distance_squared(actor.point, moved.point));
                    next_positions[index] = moved.point;
                }
                continue;
            }
            if (!dash && !charging && (changed_target || !actor.engaged))
                actor.attack_at = std::max(actor.attack_at, time + std::min(.55, .42 * actor.attack_interval));
            actor.engaged = true;
            // Round the swing to the nearest simulated instant. Always rounding
            // up adds as much as a full interval to the first attack.
            if (actor.attack_at > time + .5 * interval + .001)
                continue;
            actor.attack_at = next_swing(actor.attack_at, time, actor.attack_interval);
            const double dealt = actor.one_hit_damage > 0. ? actor.one_hit_damage :
                                 actor.damage * actor.attack_interval * (dash || charging ? 2. : 1.);
            actor.run = 0.;
            damage[static_cast<std::size_t>(best)] += target.tower ? actor.crown_modifier * dealt : dealt;
            if (actor.one_hit_damage > 0.)
                damage[index] += actor.health;
            if (actor.splash) {
                for (std::size_t i = 0; i < field.size(); ++i) {
                    if (i != static_cast<std::size_t>(best) && can_hit(actor, field[i], time) &&
                        distance_squared(target.point, field[i].point) < 2.25)
                        damage[i] += dealt * .8;
                }
            }
        }
        if (cast)
            apply_spell_damage(*cast, field, damage, struck, time);
        std::array<int, 2> crowns_lost{};
        std::array<bool, 2> wake{};
        for (std::size_t i = 0; i < field.size(); ++i) {
            auto& actor = field[i];
            actor.point = next_positions[i];
            const bool fell = actor.tower && actor.health > 0. && damage[i] >= actor.health;
            wake[actor.own] = wake[actor.own] || (fell && !actor.king);
            if (actor.king && damage[i] > 0.)
                actor.damage = 187.;
            if (fell && actor.king)
                crowns_lost[actor.own] = 3;
            else if (fell && !sudden)
                lead += actor.own ? -1 : 1;
            else if (fell)
                crowns_lost[actor.own] = std::min(3, crowns_lost[actor.own] + 1);
            actor.health -= damage[i];
        }
        if (crowns_lost[0] || crowns_lost[1]) {
            if (crowns_lost[0] == crowns_lost[1])
                return 0.;
            return crowns_lost[0] > crowns_lost[1] ? finish_value : -finish_value;
        }
        // Resolve the last interval of regulation before considering a
        // later attack. A tied exchange moves the forecast into sudden death.
        if ((step + 1) * int(interval * 1000.) >= remaining_ms) {
            if (!sudden) {
                if (lead)
                    return lead > 0 ? finish_value : -finish_value;
                sudden = true;
            } else if (obs.phase == "overtime") {
                std::array<double, 2> lowest{1e9, 1e9};
                for (const auto& unit : field)
                    if (unit.tower && unit.health > 0.)
                        lowest[unit.own] = std::min(lowest[unit.own], unit.health);
                if (lowest[0] == lowest[1])
                    return 0.;
                return lowest[1] > lowest[0] ? finish_value : -finish_value;
            }
        }
        for (auto& actor : field)
            if (actor.king && wake[actor.own])
                actor.damage = 187.;
    }
    double score = 0.;
    const bool ahead = margin > 0;
    const bool king_under_pressure = std::ranges::any_of(obs.towers, [&](const cr::Tower& tower) {
        return tower.owner == obs.owner && tower.tower_kind == "king" && tower.hitpoints.value_or(7728) < 1500;
    });
    std::array<double, 2> minimum{1., 1.};
    for (const auto& actor : field) {
        const double health = std::max(0., actor.health);
        double worth = 0.;
        if (actor.tower) {
            const double penalty = actor.king ? 44. : (board.late ? 20. : 11.);
            const bool own_crown_at_risk = actor.own && (ahead || (actor.king && king_under_pressure));
            const double durability = own_crown_at_risk ? .78 : 1.;
            worth = health / ((board.late ? 155. : 205.) * durability) + (health > 0. ? penalty : 0.);
            minimum[actor.own] = std::min(minimum[actor.own], health / 4858.);
        } else if (health > 0. && actor.arrival <= time) {
            const double depth = actor.own ? actor.point.y : 32. - actor.point.y;
            worth = actor.value * std::clamp(health / std::max(1., actor.max_health), .15, 1.2) *
                    (.72 + std::clamp(depth / 31., 0., 1.));
        }
        score += actor.own ? worth : -worth;
    }
    return std::clamp(score + (board.late ? 4. * (minimum[1] - minimum[0]) : 0.),
                      -finish_value / 2., finish_value / 2.);
}

inline void deploy(Field& field, const Stats& stats, cr::Id id, Position point, double cost,
                   bool own, bool building, double delay, double arrival = 0.) {
    const int count = std::clamp(stats.count.value_or(1), 1, 6);
    const double health = stats.ranked_hitpoints.value_or(650);
    const bool recruits = id == RoyalRecruits.id;
    const double width = recruits ? 14. : (id == RoyalHogs.id ? 3.5 : .66 * (count - 1));
    for (int index = 0; index < count; ++index) {
        const double offset = count == 1 ? 0. : width * (index / double(count - 1) - .5);
        const Position start{std::clamp((recruits ? 9. : point.x) + offset, .5, 17.5), point.y};
        auto fighter = piece(&stats, start, health, health, cost / count, own, building,
                             delay + .1 * index);
        fighter.arrival = arrival + .1 * index;
        if (id == ZapMachine.id)
            fighter.damage = 410.;
        if (id == InfernoTower.id || id == InfernoDragon.id)
            fighter.damage = 385.;
        field.push_back(fighter);
    }
}

inline double deployment_time(cr::Id id) {
    if (id == Golem.id)
        return queue_seconds + 3.;
    if (id == RoyalRecruits.id || id == RoyalHogs.id || id == Wallbreakers.id)
        return activation_wait + .4;
    return activation_wait;
}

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
        if (card.id == BarbLog.id) {
            // A single barbarian can draw attacks before it starts moving.
            constexpr double arrival = queue_seconds + 1.5;
            const Position end{candidate.point.x, candidate.point.y + 4.5};
            const double hp = Barbarians.stats.ranked_hitpoints.value();
            auto barbarian = piece(&Barbarians.stats, end, hp, hp, 1., true, false, arrival + 1.);
            barbarian.arrival = arrival;
            field.push_back(barbarian);
        }
        return true; // The spell lands on the projected field at its release time.
    }
    if (remote(card.id)) {
        deploy_remote(field, candidate);
        return true;
    }
    deploy(field, stats, card.id, candidate.point, candidate.cost, true, card.kind == Kind::building,
           deployment_time(card.id), queue_seconds);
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

// During the first cycle, score a plausible affordable defense alongside
// the unopposed line. A hypothetical reply never enters the public ledger.
inline const Card* unseen_reply(const Ledger& ledger, const Candidate& attack) {
    if (ledger.seen.size() >= 8 || ledger.upper < 3. || attack.point.y < 12. ||
        attack.card->kind != Kind::troop || remote(attack.card->id))
        return nullptr;
    const auto available = [&](const Card& c) {
        return !ledger.seen.contains(c.id) && c.base_cost <= ledger.upper;
    };
    if (attack.stats->flying.value_or(false))
        return available(Musketeer) ? &Musketeer : nullptr;
    if (attack.stats->buildings_only.value_or(false))
        return available(Cannon) ? &Cannon : nullptr;
    if (attack.stats->count.value_or(1) >= 3 && available(Valkyrie))
        return &Valkyrie;
    return available(Knight) ? &Knight : nullptr;
}

inline Position intercept_point(const Card& reply, Position attack) {
    if (reply.kind == Kind::building)
        return {attack.x < 9. ? 8.5 : 9.5, 22.5};
    if (reply.stats.range.value_or(0) >= 3500)
        return {attack.x < 9. ? 5.5 : 12.5, 24.5};
    return {lane_x(lane(attack)), 20.5};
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
    constexpr int steps = 38;
    auto combined = with_play;
    auto supported = initial;
    const auto& card = *follow_up.card;
    const double rounded_elapsed = std::max(0., follow_up.elapsed - activation_wait);
    const double front = candidate.point.y + rounded_elapsed * candidate.stats->move_speed.value_or(60) / 50.;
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
    const auto& other = board.lanes[1 - attacked];
    const double other_danger = Board::residual(other);
    const auto hp = other.own ? other.own->hitpoints.value_or(4858) : 4858;
    const double saved = std::min(10., current + income);
    const double immediate = current - candidate.cost + .35 * board.obs.elixir_multiplier.value_or(1.);
    const double exposure = std::max(0., 3.5 - immediate) *
                            std::min(2.1, .24 * other_danger + (hp < 1300 ? .6 : 0.));
    return .60 * (saved - future) + exposure + std::max(0., 3.4 - future) * (.52 + .28 * other_danger);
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

// A one-card forecast can mark every line as a loss even if successive
// hits would tie the game. Keep pressure on the same low tower until a
// hit is visible, recomputing from currently affordable orders each time.
inline cr::Action last_chance(const Board& board, const std::vector<Candidate>& actions) {
    const auto& obs = board.obs;
    const double seconds = obs.remaining_ms.value_or(180000) / 1000.;
    if (obs.phase != "normal" || seconds > local_steps * simulation_step)
        return cr::wait();
    const auto enemy = std::ranges::find(obs.players, 1 - obs.owner, &cr::Player::owner);
    if (enemy == obs.players.end() || enemy->crowns <= obs.own_player().crowns)
        return cr::wait();
    const cr::Tower* tower = nullptr;
    for (const auto& t : obs.towers)
        if (t.owner != obs.owner && t.position && t.active.value_or(false) && t.hitpoints.value_or(0) > 0 &&
            (!tower || t.hitpoints < tower->hitpoints))
            tower = &t;
    if (!tower)
        return cr::wait();
    const auto goal = position(obs, *tower->position);
    double best = 0.;
    cr::Action play = cr::wait();
    for (const auto& c : actions) {
        if (!c.card || !c.stats)
            continue;
        const auto id = c.card->id;
        double damage = 0.;
        if (c.spell_damage > 0.) {
            const double radius = c.stats->spell_radius.value_or(2000) / 1000.;
            if (!spell_hits(*c.card, c.point, goal, radius, .9))
                continue;
            double delay = spell_delay(*c.card);
            if (id == Lightning.id) {
                const auto hits = lightning_targets(board, c.point, radius);
                const auto hit = std::ranges::find(hits, tower, &LightningTarget::tower);
                if (hit == hits.end())
                    continue;
                delay = queue_seconds + .5 * (1 + (hit - hits.begin()));
            }
            if (id == Log.id)
                delay += std::max(0., goal.y - c.point.y - 1.) / 4.;
            if (seconds < delay)
                continue;
            damage = c.card->ranked_crown_damage;
            if (id == Poison.id || id == Earthquake.id) {
                const int waves = id == Poison.id ? 8 : 3;
                damage *= std::min(1., (1. + std::floor(seconds - delay)) / waves);
            }
        } else if (remote(id)) {
            if (seconds >= 3. && distance_squared(c.point, goal) <= 12.25)
                damage = id == Miner.id ? 62. : 200.;
        } else if (c.card->kind == Kind::troop && c.point.y >= 12.) {
            const double walk = std::sqrt(distance_squared(c.point, goal)) - 1.5 -
                                c.stats->range.value_or(1200) / 1000.;
            const double reach_time = deployment_time(id) + .4 +
                std::max(0., walk) * 50. / std::max(1, c.stats->move_speed.value_or(60));
            if (reach_time < seconds)
                damage = c.stats->ranked_damage.value_or(0) *
                         (c.stats->buildings_only.value_or(false) ? .7 : .25);
        }
        if (damage > best) {
            best = damage;
            play = c.action;
        }
    }
    return play;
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
    const auto deadline = Clock::now() + std::chrono::milliseconds(6);
    const auto initial = observe(board);
    const auto idle = value(initial, board, deadline);
    if (!idle)
        return fallback;
    if (*idle == finish_value)
        return cr::wait();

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
                const auto* cast = candidate.spell_damage > 0. ? &candidate : nullptr;
                const auto board_value = value(with_play, board, deadline, local_steps, cast);
                if (!board_value)
                    return evaluated ? decision : fallback;
                // Do not let the ordinary +/-10 material clamp erase a forced
                // loss or a rescue. Waiting has score zero in this comparison.
                if (*board_value == -finish_value)
                    continue;
                if (*board_value == finish_value)
                    return candidate.action;
                const bool rescue = *idle == -finish_value;
                double gain = rescue ? 0. : *board_value - *idle;
                if (follow_up.card) {
                    planned_tank = true;
                    if (const auto planned = supported_advance(initial, with_play, board, candidate, follow_up, deadline))
                        gain += .40 * std::max(0., *planned - gain);
                }
                const auto* reply = candidate.spell_damage <= 0. ? observed_reply(ledger, candidate) : nullptr;
                const bool hypothetical = !reply && !cast && !board.late &&
                    !board.lanes[0].threat && !board.lanes[1].threat;
                if (hypothetical)
                    reply = unseen_reply(ledger, candidate);
                if (reply && gain > 0.) {
                    const double y = std::clamp(candidate.point.y + 4.8, 18.5, 24.);
                    const Position p = hypothetical ? intercept_point(*reply, candidate.point) : Position{candidate.point.x, y};
                    // Subtract the reply's value in the waiting line as well.
                    auto idle_reply = initial;
                    auto play_reply = with_play;
                    for (auto* field : {&idle_reply, &play_reply})
                        deploy(*field, reply->stats, reply->id, p, reply->base_cost, false,
                               reply->kind == Kind::building, .7 + deployment_time(reply->id),
                               .7 + queue_seconds);
                    const auto defended = value(play_reply, board, deadline);
                    const auto idle_defended = value(idle_reply, board, deadline);
                    if (!defended || !idle_defended)
                        return evaluated ? decision : fallback;
                    const double countered = *defended - *idle_defended;
                    gain -= (hypothetical ? .55 : .33) * std::max(0., gain - countered);
                }
                if (remote(candidate.card->id))
                    gain *= .74;  // Sampled spawns cannot model an unrevealed counter.
                const double plan_score = cast ? .68 * estimate : estimate;
                estimate = plan_score + .82 * std::clamp(gain, -10., 10.) - future_cost(board, candidate);
                if (rescue)
                    estimate += 100.;
            }
        }
        evaluated = true;
        if (estimate > best) {
            best = estimate;
            decision = candidate.action;
        }
    }
    if (*idle == -finish_value && std::holds_alternative<cr::Wait>(decision))
        return last_chance(board, actions);
    return decision;
}
}  // namespace s1::forecast
