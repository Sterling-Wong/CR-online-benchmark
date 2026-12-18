#pragma once

#include "units.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <vector>

namespace arena {

struct Body {
    Profile p;
    Vec at;
    Vec velocity;
    double hp = 0;
    double max_hp = 0;
    double ready = 0;
    double lock_time = 0;
    double walking = 0;
    double disabled = 0;
    double boosted = 0;
    cr::Id entity_id = -1;
    int team = 0;
    int tower = -1;  // Left, right, king.
    int target = -1;
    bool awake = true;
    bool arrived = true;
    bool handled_death = false;
};

using Board = std::vector<Body>;

inline Body make_body(Profile p, Vec at, int team, double delay) {
    Body b;
    b.p = p;
    b.at = native_position(at);
    b.hp = b.max_hp = p.hp + p.shield;
    b.ready = delay;
    b.team = team;
    b.arrived = delay <= 0;
    return b;
}

inline Body make_tower(const cr::Observation& obs, const cr::Tower& tower, bool awake) {
    const bool king = tower.tower_kind == "king";
    Profile p;
    p.building = true;
    p.speed = 0;
    p.range = king ? 7.0 : 7.5;
    p.radius = king ? 1.45 : 1.05;
    p.period = king ? 1.0 : 0.8;
    p.damage = 172;
    p.hits_air = true;
    p.hp = tower.max_hitpoints.value_or(king ? 7728 : 4858);
    Body b = make_body(p, position(obs, *tower.position), tower.owner != obs.owner, 0);
    b.hp = tower.hitpoints.value_or(static_cast<int>(p.hp));
    b.entity_id = tower.entity_id;
    b.tower = king ? 2 : lane(b.at);
    b.awake = !king || awake || b.hp < b.max_hp;
    return b;
}

inline Body make_entity(const cr::Observation& obs, const cr::Entity& entity) {
    Profile p = entity_profile(entity);
    p.building = entity.entity_kind == "building";
    if (p.building) p.speed = 0;
    const int hp = entity.hitpoints.value_or(static_cast<int>(p.hp));
    const int shield = entity.shield.value_or(0);
    const int max_hp = entity.max_hitpoints.value_or(static_cast<int>(p.hp));
    Body b = make_body(p, position(obs, *entity.position), entity.owner != obs.owner, 0);
    b.hp = hp + shield;
    b.max_hp = max_hp + std::max<double>(shield, p.shield);
    b.entity_id = entity.entity_id;
    if (entity.deployment_runtime && !entity.deployment_runtime->complete.value_or(false))
        b.ready = entity.deployment_runtime->remaining_native_ms.value_or(0) * 0.001;
    return b;
}

inline Vec placement_position(const cr::Observation& obs, int slot, cr::Cell cell) {
    Vec where = cell_position(cell);
    const auto& offset = obs.raw.get("action_mask").get("placement_masks")
        .get(std::to_string(slot)).get("model_subcell_offset");
    if (!offset.is_null()) {
        const auto& xy = offset.as<cr::Json::Array>();
        if (xy.size() == 2) {
            where.x += xy[0].number();
            where.y += xy[1].number() * direction(obs.owner);
        }
    }
    return where;
}

inline Vec walking_destination(Vec at, Vec target, bool flying) {
    if (flying || (at.y < 16) == (target.y < 16)) return target;
    const double left_length = dist2(at, {3.5, 16}) + 0.55 * dist2(target, {3.5, 16});
    const double right_length = dist2(at, {14.5, 16}) + 0.55 * dist2(target, {14.5, 16});
    const double x = left_length <= right_length ? 3.5 : 14.5;
    const double y = at.y < 16 ? 16.65 : 15.35;
    return {x, y};
}

inline bool can_hit(const Profile& p, const Body& target) {
    if (target.p.building) return p.hits_ground || p.building_only;
    if (p.building_only) return false;
    return target.p.air ? p.hits_air : p.hits_ground;
}

inline bool hittable(const Body& b, int team) {
    return b.team != team && b.hp > 0 && b.arrived;
}

struct Spell {
    cr::Id id = 0;
    Vec at;
    double delay = 0.55;
    double duration = 0;
    double damage = 0;
    double crown = 0;
    double radius = 0;
    double length = 0;
    double disable = 0;
    double push = 0;
    double pull = 0;
    double building_scale = 1;
    bool hits_air = true;
    bool hits_buildings = true;
    bool buff = false;
    int limit = 0;
};

inline Spell spell_for(const Profile& p, Vec at) {
    Spell s;
    s.id = p.id;
    s.at = at;
    const auto* card = cr::cards::find(p.id);
    const auto* stats = cr::cards::find_stats(p.id, p.form);
    if (!stats && card) stats = &card->stats;
    if (stats) {
        s.damage = stats->ranked_damage.value_or(0) * std::max(1, stats->damage_waves.value_or(1));
        s.radius = stats->spell_radius.value_or(2500) * 0.001;
        s.hits_air = stats->targets_air.value_or(true);
    }
    if (card) s.crown = card->ranked_crown_damage;
    switch (p.id) {
        case Fireball: s.delay = 0.55 + at.y * 0.024; s.push = 0.85; break;
        case Arrows: s.delay = 0.65; s.duration = 0.38; s.damage = 588; break;
        case Rocket: s.delay = 0.65 + at.y * 0.037; break;
        case Rage: s.delay = 0.35; s.damage = 311; s.crown = 62; s.radius = 3;
            s.buff = true; break;
        case Lightning: s.delay = 0.5; s.limit = 3; break;
        case Zap: s.delay = 0.25; s.disable = 0.42; s.damage *= p.form == 1 ? 2.3 : 1;
            s.crown *= p.form == 1 ? 2.5 : 1; break;
        case Snowball: s.delay = 0.52 + at.y * 0.013; s.push = 1.4;
            s.disable = p.form == 1 ? 1.15 : 0.52; break;
        case Freeze: s.delay = 0.35; s.disable = 3.7; break;
        case Poison: s.delay = 0.4; s.duration = 8; s.damage = 1176; break;
        case Log: s.delay = 0.30; s.length = 10.0; s.radius = 1.95;
            s.push = 0.9; s.hits_air = false; break;
        case BarbBarrel: s.delay = 0.35; s.length = 4.9; s.radius = 1.3;
            s.hits_air = false; s.crown = 0; break;
        case Tornado: s.delay = 0.35; s.damage = 134; s.duration = 1.0;
            s.pull = 2.5; break;
        case Earthquake: s.delay = 0.40; s.damage = 394; s.duration = 3.0;
            s.hits_air = false; s.building_scale = 3.0; break;
        case Delivery: s.delay = 2.6; s.hits_buildings = false; s.crown = 0; break;
        default: break;
    }
    return s;
}

inline bool spell_covers(const Spell& s, Vec point, double radius = 0) {
    if (s.length > 0) {
        return std::abs(point.x - s.at.x) <= s.radius + radius &&
               point.y >= s.at.y - 0.35 - radius &&
               point.y <= s.at.y + s.length + radius;
    }
    return dist2(s.at, point) <= (s.radius + radius) * (s.radius + radius);
}

inline double spell_damage(const Spell& s, const Body& b) {
    if (b.tower >= 0) return s.crown;
    return s.damage * (b.p.building ? s.building_scale : 1);
}

inline bool spell_target(const Spell& s, const Body& b) {
    return b.team == 1 && b.hp > 0 && (!b.p.air || s.hits_air) &&
           (!b.p.building || s.hits_buildings) && (b.tower < 0 || s.crown > 0);
}

inline void displace(Body& b, Vec toward, double distance) {
    const Vec d = toward - b.at;
    const double len = std::sqrt(norm2(d));
    if (len > 0.01) b.at = native_position(b.at + d * (std::min(distance, len) / len));
}

inline void apply_spell(Board& board, const Spell& s, double time, double step,
                        std::vector<unsigned char>& hit) {
    if (s.id == 0 || time < s.delay) return;
    const bool continuous = s.duration > 0;
    if (continuous && time >= s.delay + s.duration) return;
    if (!continuous && s.length == 0 && time >= s.delay + step) return;
    std::array<int, 3> lightning{-1, -1, -1};
    if (s.limit) {
        for (int i = 0; i < static_cast<int>(board.size()); ++i) {
            const auto& b = board[i];
            if (!b.arrived || !spell_target(s, b) || !spell_covers(s, b.at, b.p.radius * 0.3)) continue;
            int next = i;
            for (int& index : lightning) {
                if (index < 0 || board[next].hp > board[index].hp) std::swap(next, index);
                if (next < 0) break;
            }
        }
    }
    for (int i = 0; i < static_cast<int>(board.size()); ++i) {
        auto& b = board[i];
        if (!b.arrived || b.hp <= 0) continue;
        if (s.buff && b.team == 0 && !b.p.building && spell_covers(s, b.at)) b.boosted = 4.5;
        if (!spell_target(s, b) || !spell_covers(s, b.at, b.p.radius * 0.28)) continue;
        if (s.limit && std::find(lightning.begin(), lightning.end(), i) == lightning.end()) continue;
        if (!continuous && hit[i]) continue;
        if (s.length > 0 && b.at.y > s.at.y + 1.2 + (time - s.delay) * 7.5) continue;
        const double share = continuous ? std::min(1.0, step / s.duration) : 1.0;
        b.hp -= spell_damage(s, b) * share;
        b.disabled = std::max(b.disabled, s.disable);
        if (!b.p.building && s.pull > 0) displace(b, s.at, s.pull * share);
        if (!b.p.building && s.push > 0) {
            const Vec away = s.length > 0 ? Vec{b.at.x, b.at.y + 3} : b.at * 2.0 - s.at;
            displace(b, away, s.push);
        }
        hit[i] = 1;
    }
}

inline void spawn_group(Board& board, Profile p, Vec at, double delay) {
    constexpr std::array<Vec, 8> formation{{
        {-0.54, -0.24}, {0.54, -0.24}, {0, 0.54}, {-0.98, 0.60},
        {0.98, 0.60}, {0, -0.98}, {-1.35, -0.38}, {1.35, -0.38}
    }};
    const int count = std::clamp(p.count, 1, 16);
    for (int i = 0; i < count; ++i) {
        Vec offset = count == 1 ? Vec{} : formation[i % formation.size()] * (i >= 8 ? 1.45 : 1.0);
        if (p.id == Recruits) offset = {(i - (count - 1) * 0.5) * 2.1, 0};
        if (p.id == Rascals && i > 0) offset = {0.6 * (i == 1 ? -1 : 1), -0.9};
        Body member = make_body(p, at + offset, 0, delay);
        if (p.id == Rascals && i > 0) {
            member.p = profile(Archers);
            member.p.count = count;
            member.p.cost = p.cost;
            member.hp = member.max_hp = 452;
        } else if (p.id == Gang && i >= 3) {
            member.p = profile(SpearGoblins);
            member.p.count = count;
            member.p.cost = p.cost;
            member.hp = member.max_hp = member.p.hp;
        }
        board.push_back(member);
    }
}

inline double barrel_flight(Vec at, int team) {
    const Vec origin = team == 0 ? Vec{9, 2.1} : Vec{9, 29.9};
    return 0.20 + dist(at, origin) / 8.45;
}

inline void add_barrel(Board& board, Vec at, int team, double flight) {
    constexpr std::array<Vec, 3> positions{{{0.65, 1.20}, {-1.30, 0.35}, {-0.35, -1.30}}};
    Profile goblin = profile(Goblins);
    goblin.count = 3;
    goblin.cost = 3;
    for (const auto offset : positions)
        board.push_back(make_body(goblin, at + Vec{offset.x, offset.y * direction(team)}, team, flight));
}

inline Spell add_play(Board& board, const Profile& p, Vec at) {
    if (p.id == Barrel) {
        add_barrel(board, at, 0, barrel_flight(at, 0));
    } else if (p.id == Graveyard) {
        constexpr std::array<Vec, 9> spots{{
            {0.8, -1.3}, {-1.5, 0.7}, {2.1, 0.0}, {-1.1, -2.3}, {-0.4, 1.7},
            {2.6, -1.2}, {-2.0, 1.9}, {0.4, 0.2}, {1.2, 2.4}
        }};
        Profile skeleton = profile(Skeletons);
        skeleton.count = 13;
        skeleton.cost = p.cost;
        for (std::size_t i = 0; i < spots.size(); ++i)
            board.push_back(make_body(skeleton, at + spots[i], 0, 1.3 + i * 0.54));
    } else if (p.id == Drill) {
        spawn_group(board, p, at, p.deploy);
        Profile goblin = profile(Goblins);
        goblin.count = 7;
        for (int i = 0; i < 3; ++i)
            board.push_back(make_body(goblin, at + Vec{0, 0.75}, 0, p.deploy + i * 1.55));
    } else if (!p.spell) {
        spawn_group(board, p, at, p.deploy);
    } else {
        const Spell spell = spell_for(p, at);
        if (p.id == Delivery) {
            Profile recruit = profile(Recruits);
            recruit.count = 1;
            recruit.cost = 1.65;
            spawn_group(board, recruit, at, spell.delay);
        } else if (p.id == BarbBarrel) {
            Profile barb = profile(Barbarians);
            barb.count = 1;
            barb.cost = 1.05;
            spawn_group(board, barb, at + Vec{0, 4.7}, 1.15);
        }
        return spell;
    }
    return {};
}

struct Outcome {
    std::array<double, 2> material{};
    std::array<double, 2> towers{};
    std::array<std::array<double, 3>, 2> tower_hp{};
};

inline double body_value(const Body& b) {
    if (b.hp <= 0 || !b.arrived) return 0;
    const double hp_fraction = std::clamp(b.hp / std::max(1.0, b.max_hp), 0.0, 1.0);
    const double factor = b.p.building ? 0.78 : 1;
    return b.p.cost / b.p.count * factor * (0.52 * hp_fraction + 0.48 * std::sqrt(hp_fraction));
}

inline Outcome evaluate(const Board& board, bool overtime) {
    Outcome value;
    for (const auto& b : board) {
        if (b.tower < 0) {
            value.material[b.team] += body_value(b);
            continue;
        }
        const double hp = std::max(0.0, b.hp);
        value.tower_hp[b.team][b.tower] = hp;
        if (hp > 0) {
            const double weight = b.tower == 2 ? 0.00125 : 0.00245;
            const double survival = b.tower == 2 ? 17 : (overtime ? 11 : 4.5);
            const double activation = b.tower == 2 && b.awake ? 1.2 * hp / b.max_hp : 0;
            value.towers[b.team] += weight * hp + survival + activation;
        }
    }
    return value;
}

inline int choose_target(const Board& board, const Body& b) {
    if (b.p.damage <= 0 || (b.tower == 2 && !b.awake) || b.ready > 0) return -1;
    const double base = b.p.range + b.p.radius;
    const double sight = b.p.building ? base + 0.04 : std::max(5.6, base + 0.85);
    int target = -1;
    double best = std::numeric_limits<double>::infinity();
    for (int j = 0; j < static_cast<int>(board.size()); ++j) {
        const auto& other = board[j];
        if (!hittable(other, b.team) || !can_hit(b.p, other)) continue;
        const Vec delta = other.at - b.at;
        const double d2 = norm2(delta);
        const double reach = sight + other.p.radius;
        if (d2 > reach * reach || d2 < b.p.min_range * b.p.min_range) continue;
        const double range = base + other.p.radius;
        double score = d2;
        if (!b.p.air && !b.p.building && d2 > range * range &&
            (b.at.y < 16) != (other.at.y < 16)) {
            const Vec turn = walking_destination(b.at, other.at, false);
            if (std::abs(turn.x - b.at.x) > 2.25) score += 15;
        }
        if (j == b.target) score -= d2 <= range * range ? 15.0 : 3.8;
        if (score < best) {
            best = score;
            target = j;
        }
    }
    return target;
}

inline int march_target(const Board& board, const Body& b) {
    int target = -1;
    double best = std::numeric_limits<double>::infinity();
    for (int j = 0; j < static_cast<int>(board.size()); ++j) {
        const auto& other = board[j];
        if (!hittable(other, b.team) || !other.p.building) continue;
        double distance = dist(b.at, other.at);
        if (other.tower < 0) distance += 1.4;
        if (!b.p.air && (b.at.y < 16) != (other.at.y < 16)) {
            const auto turn = walking_destination(b.at, other.at, false);
            distance = dist(b.at, turn) + dist(turn, other.at);
        }
        if (distance < best) {
            best = distance;
            target = j;
        }
    }
    return target;
}

inline bool in_attack_range(const Body& b, const Body& target) {
    const double range = b.p.range + b.p.radius + target.p.radius;
    return dist2(b.at, target.at) <= range * range;
}

inline void record_damage(const Board& board, std::vector<double>& damage, int i, int target,
                          double step) {
    const auto& b = board[i];
    const auto& other = board[target];
    double amount = b.p.one_shot ? b.p.damage : b.p.damage * step / b.p.period;
    if (b.p.charge && b.walking > 1.85) {
        amount += b.p.damage * (b.p.one_shot ? 1.0 : 0.72);
    }
    if (b.p.ramp) {
        const double ramp = std::clamp((b.lock_time - 0.3) / 2.9, 0.0, 1.0);
        amount *= 1 + ramp * ramp * (b.p.id == MightyMiner ? 11.5 : 13.5);
    }
    if (b.p.id == Hunter && dist2(b.at, other.at) < 4.5) amount *= 1.8;
    if (b.boosted > 0) amount *= 1.35;
    damage[target] += amount * (other.tower >= 0 ? b.p.tower_scale : 1);
    if (b.p.one_shot) damage[i] += b.hp;
    if (b.p.splash <= 0) return;
    for (int j = 0; j < static_cast<int>(board.size()); ++j) {
        if (j == target) continue;
        const auto& victim = board[j];
        if (!hittable(victim, b.team) || !can_hit(b.p, victim)) continue;
        const double reach = b.p.splash + victim.p.radius * 0.55;
        if (dist2(other.at, victim.at) < reach * reach)
            damage[j] += amount * 0.83 * (victim.tower >= 0 ? b.p.tower_scale : 1);
    }
}

struct Blast {
    Vec at;
    int team;
    double when;
    double radius;
    double damage;
    double crown;
    bool drop_only;
};

inline void death_summons(const Body& b, Board& summons, std::vector<Blast>& blasts, double time) {
    Profile child;
    int count = 0;
    double delay = 0.18;
    switch (b.p.id) {
        case BattleRam:
            child = profile(Barbarians, b.p.form);
            child.cost = 2.35;
            count = 2;
            break;
        case SkeletonBarrel:
            child = profile(Skeletons);
            child.cost = 1.55;
            count = 7;
            blasts.push_back({b.at, b.team, time + 0.22, 1.8, 326, 326, false});
            break;
        case Lava:
            child = profile(Minions);
            child.cost = 3.45;
            child.hp = 321;
            child.damage = 165;
            count = 6;
            break;
        case Golem:
            child = profile(IceGolem);
            child.cost = 2.75;
            child.hp = 1575;
            child.damage = 145;
            count = 2;
            blasts.push_back({b.at, b.team, time + 0.10, 2.0, 390, 390, false});
            break;
        case GoblinGiant:
            child = profile(SpearGoblins);
            child.cost = 1.25;
            count = 2;
            break;
        case Cage:
            child = profile(Knight);
            child.cost = 2.9;
            child.hp = 2315;
            child.damage = 435;
            child.speed = 2.4;
            child.period = 1.1;
            count = 1;
            break;
        case Tombstone:
            child = profile(Skeletons);
            child.cost = 0.9;
            count = 4;
            break;
        case Balloon:
            delay = 2.55;
            blasts.push_back({b.at, b.team, time + delay, 2.85, 438, 438, false});
            break;
        case GiantSkeleton:
            blasts.push_back({b.at, b.team, time + 2.85, 2.7, 668, 1336, false});
            break;
        case BombTower:
            blasts.push_back({b.at, b.team, time + 2.05, 2.5, 570, 570, true});
            break;
        default: break;
    }
    if (count == 0) return;
    constexpr std::array<Vec, 7> ring{{
        {-0.56, 0.23}, {0.55, 0.24}, {0, 0.69}, {-0.58, -0.47},
        {0.59, -0.47}, {-0.85, 0.58}, {0.84, 0.59}
    }};
    child.count = count;
    for (int i = 0; i < count; ++i)
        summons.push_back(make_body(child, b.at + ring[i] * (count > 3 ? 1.4 : 1.0), b.team, delay));
}

inline void arrival_damage(const Body& source, Board& board) {
    const auto id = source.p.id;
    if (id != MegaKnight && id != ElectroWizard) return;
    const double radius = id == MegaKnight ? 2.45 : 2.55;
    const double damage = id == MegaKnight ? 858 : 314;
    for (auto& victim : board) {
        if (!hittable(victim, source.team) || (id == MegaKnight && victim.p.air)) continue;
        if (dist2(victim.at, source.at) < radius * radius) {
            victim.hp -= victim.tower >= 0 ? 0.28 * damage : damage;
            if (id == ElectroWizard) victim.disabled = 0.4;
        }
    }
}

inline Outcome simulate(Board board, Spell spell, bool overtime, int steps = 17) {
    constexpr double step = 0.28;
    std::vector<double> damage(board.size());
    std::vector<Vec> destinations(board.size());
    std::vector<unsigned char> hit(board.size());
    Board summons;
    std::vector<Blast> blasts;
    for (int iteration = 0; iteration < steps; ++iteration) {
        const double time = (iteration + 0.5) * step;
        std::array<bool, 2> king_awake{};
        for (const auto& b : board)
            if (b.tower >= 0 && b.hp <= 0) king_awake[b.team] = true;
        for (auto& b : board) {
            b.ready -= step;
            b.disabled -= step;
            b.boosted -= step;
            if (!b.arrived && b.ready <= 0) {
                b.arrived = true;
                arrival_damage(b, board);
            }
            if (b.tower == 2 && (king_awake[b.team] || b.hp < b.max_hp)) b.awake = true;
            if (b.arrived && b.p.life > 0 && b.hp > 0) b.hp -= b.max_hp * step / b.p.life;
        }
        for (auto& blast : blasts) {
            if (blast.when < 0 || blast.when > time) continue;
            for (auto& b : board) {
                if (hittable(b, blast.team) && (!blast.drop_only || !b.p.air) &&
                    dist2(blast.at, b.at) < blast.radius * blast.radius)
                    b.hp -= b.tower >= 0 ? blast.crown : blast.damage;
            }
            blast.when = -1;
        }
        apply_spell(board, spell, time, step, hit);
        std::fill(damage.begin(), damage.end(), 0.0);
        for (int i = 0; i < static_cast<int>(board.size()); ++i) {
            Body& b = board[i];
            destinations[i] = b.at;
            if (b.hp <= 0 || !b.arrived || b.disabled > 0) continue;
            const int target = choose_target(board, b);
            if (target != b.target) b.lock_time = 0;
            b.target = target;
            if (target >= 0 && in_attack_range(b, board[target])) {
                b.lock_time += step;
                record_damage(board, damage, i, target, step);
                b.walking = 0;
                continue;
            }
            if (b.p.speed <= 0) continue;
            const int destination = target >= 0 ? target : march_target(board, b);
            if (destination < 0) continue;
            const Vec goal = walking_destination(b.at, board[destination].at, b.p.air);
            const Vec delta = goal - b.at;
            const double distance = std::sqrt(norm2(delta));
            b.walking += step;
            const double rolling = b.p.charge && b.walking > 1.85 ? 1.88 : 1.0;
            const double speed = b.p.speed * (b.boosted > 0 ? 1.27 : 1.0) * rolling;
            if (distance > 0.01) destinations[i] = b.at + delta * (std::min(distance, speed * step) / distance);
        }
        for (int i = 0; i < static_cast<int>(board.size()); ++i) {
            board[i].hp -= damage[i];
            board[i].at = destinations[i];
            auto& b = board[i];
            if (b.hp <= 0 && b.tower < 0 && b.arrived && !b.handled_death) {
                death_summons(b, summons, blasts, time);
                b.handled_death = true;
            }
        }
        if (!summons.empty() && board.size() < 120) {
            board.insert(board.end(), summons.begin(), summons.end());
            damage.resize(board.size());
            destinations.resize(board.size());
            hit.resize(board.size());
        }
        summons.clear();
    }
    return evaluate(board, overtime);
}

} // namespace arena
