// A short-horizon forecast from one public view. Positions are in tiles,
// all times in seconds relative to this decision. No hidden target IDs.
#pragma once
#include "spells.hpp"
#include <array>
#include <cmath>
#include <vector>

namespace contact {
using namespace cr::cards;
struct Point {
    double x, y;
    double gap2(Point p) const {
        double dx = x - p.x, dy = y - p.y;
        return dx * dx + dy * dy;
    }
};

// Locked 16.635.8 DeathAreaEffect rows. A zero-HP marker remains
// visible during deployment. It must not attract building seekers.
inline double delayed_damage(std::string_view name) {
    if (name == "BalloonBomb" || name == "BalloonHero_Bomb") return 384.;
    if (name == "MightyMinerBomb") return 531.;
    if (name == "GiantSkeletonBomb") return 1100.;
    if (name == "BombTowerBomb") return 355.;
    return 0.;
}

struct Cast {
    const Card* card = nullptr;
    Point p{};
    double start = 0.;
    bool own = true;
    double rage_duration = 4.5;
    bool second_zap = false;
};

// Ranges describe free space between bodies. A large melee attacker
// reaches the same tower earlier than a small one with the same reach.
inline double radius(std::string_view n) {
    if (n.starts_with("Pekka") || n.starts_with("MegaKnight") || n.starts_with("RoyalGiant") ||
        n.starts_with("GoblinGiant") || n.starts_with("Bowler") || n == "Golem" || n == "Giant" ||
        n == "RascalBoy" || n == "LavaHound")
        return .75;
    if (n == "ZapMachine" || n == "ElixirCollector" || n == "Tombstone" || n.starts_with("GoblinHut") ||
        n == "GoblinCage")
        return 1.;
    if (n == "SkeletonDragon")
        return .9;
    if (n == "IceGolemite")
        return .7;
    if (n.starts_with("Wallbreaker") || n.starts_with("IceSpirits") || n == "ElectroSpirit" || n == "ElixirGolem4" ||
        n == "HealSpirit" || n == "FireSpirits")
        return .4;
    if (n.starts_with("MiniPekka") || n.starts_with("Berserker") || n == "LavaPups")
        return .45;
    if (n == "GoldenKnight" || n == "ChampionGuard")
        return .8;
    if (n == "HogRider" || n == "Ram" || n.starts_with("MegaMinion") || n == "MiniZapMachine" || n == "ElixirGolem1" ||
        n.starts_with("DarkPrince") || n == "RoyalHog" || n == "VoodooHog" || n == "Prince" ||
        n == "Assassin" || n.starts_with("Ghost") || n.starts_with("EliteArcher") ||
        n.starts_with("ElectroDragon") || n == "electro_dragon_ev1" || n.starts_with("Hunter") ||
        n.starts_with("Cannon") || n.starts_with("Furnace") || n == "BombTower" || n == "MusketeerTurret" ||
        n.starts_with("Mortar") || n == "Xbow" || n == "InfernoTower" || n == "PhoenixEgg" ||
        n.starts_with("GoblinDemolisher"))
        return .6;
    return .5;
}

inline bool king_triggered(const cr::Observation& o, const cr::Tower& t) {
    return t.hitpoints.value_or(0) < t.max_hitpoints.value_or(0) ||
           std::ranges::any_of(o.players, [&](const auto& player) {
               return player.owner != t.owner && player.crowns > 0;
           }) ||
           std::ranges::any_of(o.towers, [&](const auto& side) {
               return side.owner == t.owner && !side.active.value_or(true);
           });
}

// The locked character rows whose troops ignore movement from area impacts.
inline bool ignores_area_pushback(std::string_view name) {
    constexpr std::string_view units[] = {
        "Bowler", "BowlerHero", "DarkPrince", "DarkPrinceHero", "DarkPrinceHero_Walking", "ElectroGiant",
        "ElectroGiant_EV1", "ElixirGolem1", "Giant", "GiantBuffer", "GiantHero",
        "GiantSkeleton", "Giant_EV1", "GoblinGiant", "GoblinGiant_EV1", "GoblinMachine",
        "Golem", "LavaHound", "MegaKnight", "MegaKnight_EV1", "MightyMiner",
        "MinionGiant", "MovingCannon", "Pekka", "Pekka_EV1", "Prince",
        "RoyalGiant", "RoyalGiant_EV1", "SkeletonKing", "ZapMachine", "goblinstein",
    };
    return std::ranges::find(units,name) != std::end(units);
}

inline bool cannon_marker(std::string_view name) {
    return name.starts_with("Cannon_EV1_barrage_visualizer_");
}

struct History {
    struct Hit {
        int owner, tick;
        cr::Id attacker; // -1 for a possible tower bolt.
        Point location, from;
        cr::Id victim; // -1 for a crown tower, identified by position.
    };
    struct Health {
        int owner;
        Point p;
        int hp;
        int idle_tick;
    };
    std::vector<Health> towers;
    std::array<int, 2> king_since{-1, -1};
    std::vector<Hit> impacts;

    int tower_idle_tick(int owner, Point p, int now) const {
        if (tick + 5 == now)
            for (const auto& t : towers)
                if (t.owner == owner && t.p.gap2(p) < .01)
                    return t.idle_tick;
        return -1;
    }

    // Accept an attack clock only if a single visible body could have
    // dealt that amount from that position. Mixed hits are ambiguous.
    std::vector<Hit> recent(const cr::Observation& o) const {
        std::vector<Hit> hits;
        if (tick < 0 || tick + 5 != o.tick)
            return hits;
        for (const auto& h : impacts)
            if (o.tick - h.tick <= 40)
                hits.push_back(h);
        auto trace = [&](int owner, Point p, double extent, int loss, cr::Id victim, bool air) {
            const cr::Entity* source = nullptr;
            Point pos{};
            for (const auto& e : o.entities) {
                if (e.owner == owner || !e.position ||
                    (e.entity_kind != "character" && e.entity_kind != "building") ||
                    (e.deployment_runtime && e.deployment_runtime->remaining_native_ms.value_or(0) > 0))
                    continue;
                auto s = combat::profile(e.name).stats;
                if (!s || !s->ranked_damage || (victim >= 0 && s->buildings_only.value_or(false)) ||
                    (air ? !s->targets_air.value_or(false) : !s->targets_ground.value_or(true)))
                    continue;
                const int damage = *s->ranked_damage;
                const bool charge = e.name.starts_with("DarkPrince") || e.name == "Prince" ||
                                    e.name == "Ram" || e.name == "Assassin" ||
                                    e.name.starts_with("MegaKnight");
                if (loss != damage && !(charge && loss == 2 * damage))
                    continue;
                Point q{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
                double reach = s->range.value_or(1200) * .001 + radius(e.name) + extent;
                if (q.gap2(p) > reach * reach)
                    continue;
                if (source)
                    return;
                source = &e;
                pos = q;
            }
            if (source)
                hits.push_back({source->owner, o.tick, source->entity_id, p, pos, victim});
        };
        for (const auto& tower : o.towers) {
            if (!tower.active.value_or(false) || !tower.position || !tower.hitpoints)
                continue;
            Point p{(*tower.position)[0] * .001, o.own_y((*tower.position)[1]) * .001};
            int loss = 0;
            for (const auto& t : towers)
                if (t.owner == tower.owner && t.p.gap2(p) < .01)
                    loss = t.hp - *tower.hitpoints;
            if (loss <= 0)
                continue;
            trace(tower.owner, p, tower.tower_kind == "king" ? 1.6 : 1.2, loss, -1, false);
        }
        // A surviving combatant also reveals the damage and rough time
        // of the last hit. Ignore shield breaks (overkill is truncated)
        // and treat the tower damage signature separately.
        for (const auto& victim : o.entities) {
            if (victim.entity_kind != "character" || !victim.position || !victim.hitpoints)
                continue;
            int loss = 0;
            for (const auto& old : tracks)
                if (old.owner == victim.owner && old.id == victim.entity_id && !old.projectile &&
                    !(old.shield && !victim.shield.value_or(0)))
                    loss = old.hp + old.shield - *victim.hitpoints - victim.shield.value_or(0);
            if (loss <= 0)
                continue;
            Point p{(*victim.position)[0] * .001, o.own_y((*victim.position)[1]) * .001};
            if (loss == 173) {
                hits.push_back({1 - victim.owner, o.tick, -1, p, {}, victim.entity_id});
                continue;
            }
            trace(victim.owner, p, radius(victim.name) + .25, loss, victim.entity_id, airborne(victim.name));
        }
        return hits;
    }

    struct Roll {
        Point p;
        int owner, tick;
        const Card* card;
    };
    std::vector<Roll> rolls;
    void add_rolls(const cr::Observation& o, std::vector<Roll>& active) const {
        for (const auto& e : o.entities) {
            if (!e.position || e.entity_kind != "projectile")
                continue;
            const bool log = e.name == "LogProjectile";
            if (!log && e.name != "BarbLogProjectile")
                continue;
            Point p{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
            p.y += e.owner == o.owner ? 1.2 : -1.2;
            active.push_back({p, e.owner, o.tick, log ? &Log : &BarbLog});
        }
    }

    struct Track {
        int owner;
        cr::Id id;
        Point p;
        bool projectile = false;
        int hp = 0, shield = 0;
        double run = 0.;
        int still_since = -1;
    };
    struct Zone {
        int owner;
        cr::Id id;
        int first;
        std::optional<Point> cannon_bomb{};
    };
    std::vector<Zone> zones;
    int first_seen(const cr::Entity& e, int now) const {
        if (tick >= 0 && now > tick && now - tick <= 5)
            for (const auto& z : zones)
                if (z.id == e.entity_id && z.owner == e.owner)
                    return z.first;
        return now;
    }
    double age(const cr::Entity& e, int now) const { return (now - first_seen(e, now)) * .05; }
    int tick = -1;
    std::vector<Track> tracks;
    std::vector<cr::Id> visible_targets;
    double speed(const cr::Entity& e, Point p, int now) const {
        if (tick < 0 || now <= tick || now - tick > 20)
            return -1.;
        for (const auto& t : tracks)
            if (!t.projectile && e.owner == t.owner && e.entity_id == t.id)
                return std::sqrt(p.gap2(t.p)) * 20. / (now - tick);
        return -1.;
    }
    double run_up(const cr::Entity& e, Point p, int now) const {
        if (tick < 0 || now != tick + 5)
            return 0.;
        for (const auto& a : tracks) {
            if (a.projectile || e.owner != a.owner || e.entity_id != a.id)
                continue;
            const double step = std::sqrt(p.gap2(a.p));
            if (step >= .1 && step <= 1.)
                return std::min(3., a.run + step);
        }
        return 0.;
    }
    bool approaching(const cr::Entity& e, Point p, int now) const {
        if (e.deployment_runtime && e.deployment_runtime->remaining_native_ms.value_or(0) > 0)
            return true;
        if (tick < 0 || tick + 5 != now)
            return false;
        for (const auto& t : tracks)
            if (!t.projectile && e.owner == t.owner && e.entity_id == t.id)
                return t.p.y - p.y > .12 && p.gap2(t.p) < 1.;
        return false;
    }
    // Sparky can fire into a distraction that disappears before the
    // next observation. Keep its reload clock even after it walks on.
    struct Discharge {
        int owner;
        cr::Id id;
        int tick;
    };
    std::vector<Discharge> fired;
    int last_shot(const cr::Observation& o, const cr::Entity& e, Point p) const {
        if (tick < 0 || o.tick != tick + 5)
            return -100;
        int last = -100;
        for (const auto& shot : fired)
            if (shot.owner == e.owner && shot.id == e.entity_id)
                last = shot.tick;
        if (e.name.starts_with("Firecracker")) {
            for (const auto& shot : o.entities) {
                if (shot.owner != e.owner || shot.entity_kind != "projectile" || !shot.position ||
                    !shot.visible_aim ||
                    (shot.name != "FirecrackerProjectile" && shot.name != "FirecrackerProjectile_EV1"))
                    continue;
                if (std::ranges::any_of(tracks,[&](const auto& old) {
                    return old.projectile && old.id == shot.entity_id && old.owner == shot.owner;
                })) continue;
                const Point q{(*shot.position)[0]*.001,o.own_y((*shot.position)[1])*.001};
                const Point aim{(*shot.visible_aim)[0]*.001,o.own_y((*shot.visible_aim)[1])*.001};
                if (p.gap2(q) > 16. || p.gap2(aim) <= q.gap2(aim)) continue;
                const bool ambiguous = std::ranges::any_of(o.entities,[&](const auto& other) {
                    if (other.owner != e.owner || other.entity_id == e.entity_id || !other.position ||
                        other.entity_kind != "character" || !other.name.starts_with("Firecracker"))
                        return false;
                    const Point r{(*other.position)[0]*.001,o.own_y((*other.position)[1])*.001};
                    return r.gap2(q) <= p.gap2(q) + .1;
                });
                if (!ambiguous) return o.tick;
            }
            return last;
        }
        if (e.name.starts_with("AngryBarbarian_EV1")) {
            for (const auto& a : o.entities) {
                if (a.owner != e.owner || a.name != "AngryBarbarian_EV1_RangedProjectile" || !a.position)
                    continue;
                Point q{(*a.position)[0] * .001, o.own_y((*a.position)[1]) * .001};
                if (p.gap2(q) > 16.)
                    continue;
                // If two throwers could have released this spear, only
                // restart the cooldown of a uniquely closer shooter.
                bool closer = true;
                for (const auto& b : o.entities)
                    if (b.owner == e.owner && b.entity_id != e.entity_id && b.position &&
                        b.name.starts_with("AngryBarbarian_EV1") && b.entity_kind == "character" &&
                        q.gap2({(*b.position)[0] * .001, o.own_y((*b.position)[1]) * .001}) <= p.gap2(q) + .1)
                        closer = false;
                if (closer)
                    return o.tick;
            }
            return last;
        }
        for (const auto& a : o.entities)
            if (a.owner == e.owner && a.name == "ZapMachineProjectile" && a.position &&
                p.gap2({(*a.position)[0] * .001, o.own_y((*a.position)[1]) * .001}) < 81.)
                return o.tick;
        for (const auto& a : tracks) {
            if (a.projectile || a.owner != e.owner || a.id != e.entity_id)
                continue;
            // Recoil can straddle two samples. Do not restart the clock
            // for its second half, or mistake a normal stride for a shot.
            double back = (p.y - a.p.y) * (e.owner == o.owner ? -1. : 1.);
            if (o.tick - last > 15 && back > .24 && p.gap2(a.p) < .64)
                return o.tick;
        }
        return last;
    }
    struct TowerLock {
        cr::Id shooter;
        Point aim;
        int since;
    };
    std::vector<TowerLock> sparky_locks;

    std::vector<TowerLock> sparky_aims(const cr::Observation& o) const {
        std::vector<TowerLock> next;
        if (tick + 5 != o.tick)
            return next;
        for (const auto& unit : o.entities) {
            if (unit.name != "ZapMachine" || !unit.position || !unit.hitpoints || *unit.hitpoints <= 0 ||
                (unit.deployment_runtime && unit.deployment_runtime->remaining_native_ms.value_or(0) > 0))
                continue;
            const auto point = [&](cr::Point p) { return Point{p[0] * .001, o.own_y(p[1]) * .001}; };
            const Point p = point(*unit.position);
            const auto old = std::ranges::find_if(tracks, [&](const Track& t) {
                return !t.projectile && t.owner == unit.owner && t.id == unit.entity_id;
            });
            if (old == tracks.end() || old->p.gap2(p) > .0144)
                continue;
            const auto existing = std::ranges::find(sparky_locks, unit.entity_id, &TowerLock::shooter);
            std::optional<TowerLock> best;
            double distance = 100.;
            for (const auto& tower : o.towers) {
                if (tower.owner == unit.owner || !tower.position || !tower.active.value_or(false) ||
                    tower.hitpoints.value_or(0) <= 0)
                    continue;
                const Point aim = point(*tower.position);
                const double d2 = aim.gap2(p), reach = tower.tower_kind == "king" ? 7.4 : 7.;
                if (d2 > reach * reach)
                    continue;
                // TargetingVisit.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd
                // keeps a reference through an attack while it is still in range.
                if (existing != sparky_locks.end() && aim.gap2(existing->aim) < .01) {
                    best = *existing;
                    distance = -1.;
                    break;
                }
                if (d2 < distance) {
                    best = TowerLock{unit.entity_id, aim, o.tick};
                    distance = d2;
                }
            }
            if (!best)
                continue;
            const bool alternative = distance >= 0. && std::ranges::any_of(o.entities, [&](const auto& e) {
                return e.owner != unit.owner && e.position && e.hitpoints.value_or(e.max_hitpoints.value_or(0)) > 0 &&
                       (e.entity_kind == "character" || e.entity_kind == "building") && !airborne(e.name) &&
                       p.gap2(point(*e.position)) < distance;
            });
            if (!alternative)
                next.push_back(*best);
        }
        return next;
    }

    void update(const cr::Observation& o) {
        sparky_locks = sparky_aims(o);
        std::vector<Discharge> current_shots;
        for (const auto& e : o.entities)
            if ((e.name == "ZapMachine" || e.name.starts_with("AngryBarbarian_EV1") ||
                 e.name.starts_with("Firecracker")) && e.position &&
                e.entity_kind == "character") {
                const int when = last_shot(o, e, {(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001});
                if (when + 100 >= o.tick)
                    current_shots.push_back({e.owner, e.entity_id, when});
            }
        fired = std::move(current_shots);
        impacts = recent(o);
        std::vector<Health> current_towers;
        current_towers.reserve(o.towers.size());
        for (const auto& t : o.towers) {
            if (!t.position || !t.hitpoints)
                continue;
            const Point p{(*t.position)[0] * .001, o.own_y((*t.position)[1]) * .001};
            int idle = -1;
            if (t.active.value_or(false) && *t.hitpoints > 0 && t.tower_kind != "king") {
                idle = tower_idle_tick(t.owner, p, o.tick);
                const bool occupied = std::ranges::any_of(o.entities, [&](const auto& unit) {
                    if (unit.owner == t.owner || !unit.position ||
                        (unit.entity_kind != "character" && unit.entity_kind != "building") ||
                        unit.hitpoints.value_or(unit.max_hitpoints.value_or(0)) <= 0)
                        return false;
                    const Point q{(*unit.position)[0] * .001, o.own_y((*unit.position)[1]) * .001};
                    const double reach = 8.5 + radius(unit.name);
                    return p.gap2(q) <= reach * reach;
                });
                if (!occupied)
                    idle = o.tick;
            }
            current_towers.push_back({t.owner, p, *t.hitpoints, idle});
        }
        towers = std::move(current_towers);
        for (const auto& king : o.towers)
            if (king.tower_kind == "king" && king_since[king.owner] < 0 && king_triggered(o,king))
                king_since[king.owner] = o.tick;
        std::vector<Zone> current;
        for (const auto& e : o.entities) {
            if (e.name == "Cannon_EV1_barrage_projectile" && e.position) {
                const auto& p = *e.position;
                current.push_back({e.owner,e.entity_id,first_seen(e,o.tick),
                                   Point{p[0]*.001,o.own_y(p[1])*.001}});
            } else if (cannon_marker(e.name) || e.name == "Ghost" || e.name == "Ghost_EV1" ||
                       e.name == "Ghost_EV1_Clone" || e.name == "GoblinDrill" || e.name == "GoblinDrill_EV1" ||
                e.name == "Tombstone" || e.name == "GoblinHut_Rework" || e.name == "SpearGoblin_Dummy" ||
                e.name == "DarkPrinceHero_Mount" || e.name == "PhoenixEgg" ||
                e.name == "PhoenixNoRespawn" || delayed_damage(e.name) || e.name == "MusketeerTurret" ||
                (e.entity_kind == "area" && (e.name == "Graveyard_rework" || e.name == "Poison" ||
                                             e.name == "DummyZap_EV1_Visual" ||
                                             e.name == "Rage" || e.name.starts_with("BarbarianRage") ||
                                             e.name == "HealSpirit" ||
                                             e.name == "BattleHealerHeal" || e.name == "BattleHealerSpawnHealArea" ||
                                             e.name == "FirecrackerFireworksBig_EV1" || e.name == "FirecrackerFireworksSmall_EV1" ||
                                             e.name == "Earthquake" || e.name == "Tornado")))
                current.push_back({e.owner, e.entity_id, first_seen(e, o.tick)});
        }
        zones = std::move(current);
        std::erase_if(rolls, [&](const auto& shot) {
            return o.tick - shot.tick > (shot.card->id == Log.id ? 50 : 25);
        });
        add_rolls(o, rolls);
        std::vector<Track> next;
        visible_targets.clear();
        for (const auto& e : o.entities) {
            if (e.position && (e.entity_kind == "character" || e.entity_kind == "building"))
                visible_targets.push_back(e.entity_id);
            if (!e.position || (e.entity_kind != "character" && e.entity_kind != "projectile"))
                continue;
            Point p{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
            const bool runner = e.name.starts_with("DarkPrince") || e.name == "Prince" ||
                                e.name == "Ram" || e.name.starts_with("BattleRam");
            int still = o.tick;
            if (e.name == "Assassin" && tick + 5 == o.tick)
                for (const auto& old : tracks)
                    if (old.owner == e.owner && old.id == e.entity_id && !old.projectile &&
                        old.p.gap2(p) < .0025) {
                        still = old.still_since >= 0 ? old.still_since : tick;
                        break;
                    }
            next.push_back({e.owner, e.entity_id, p, e.entity_kind != "character", e.hitpoints.value_or(0),
                            e.shield.value_or(0), runner ? run_up(e, p, o.tick) : 0.,still});
        }
        tracks = std::move(next);
        tick = o.tick;
    }
};

// First strike is the part of the period not already loaded. For
// ranged units this is the release time, before projectile travel.
inline double first_strike(std::string_view n) {
    if (n.starts_with("Valkyrie") || n.starts_with("SkeletonBalloon") || n == "Fisherman")
        return .1;
    if (n.starts_with("Wallbreaker") || n.starts_with("Berserker") || n.starts_with("IceSpirits") ||
        n == "ElectroSpirit" || n == "FireSpirits" || n == "HealSpirit" || n.starts_with("Balloon") ||
        n == "GoldenKnight" || n == "Bomber" || n == "GoblinBrawler")
        return .2;
    if (n == "Princess" || n == "BarrelGoblin" || n.starts_with("BabyDragon") || n == "WitchMother" ||
        n == "GoblinDummy")
        return .3;
    if (n == "Barbarian" || n == "SkeletonDragon" || n.starts_with("MegaMinion") || n == "DarkPrinceHero" ||
        n == "DarkPrinceHero_Mount" || n == "LittlePrince" || n == "Assassin" || n == "RoyalHog" ||
        n.starts_with("Tesla") || n == "RascalBoy" || n == "Goblin" || n == "BarbLogBarbarianHero")
        return .4;
    if (n == "PhoenixNoRespawn")
        return .5;
    if (n.starts_with("Bat") || n == "Goblin_Stab" || n == "HogRider" || n == "ElectroWizard" ||
        n.starts_with("Ghost") || n == "Ram" || n == "Phoenix")
        return .6;
    if (n.starts_with("Musketeer") || n.starts_with("EliteArcher") || n == "Witch" || n.starts_with("Hunter"))
        return .7;
    if (n == "MiniZapMachine" || n.starts_with("GoblinGiant"))
        return .8;
    if (n.starts_with("Cannon") || n.starts_with("RoyalGiant") || n.starts_with("GoblinDrill"))
        return .9;
    if (n == "IceGolemite" || n == "Golem" || n == "Golemite" || n.starts_with("Mortar") ||
        n == "LavaHound" || n == "LavaPups")
        return 1.;
    if (n == "BlowdartGoblin")
        return .35;
    if (n.starts_with("Firecracker"))
        return .65;
    if (n == "DarkWitch")
        return .75;
    return .5;
}
enum class Spawn { none, barbarians, spears, skeletons, golemites, pups, blobs, halves, brawler, drill, tomb, hut, lumberjack, phoenix, phoenix_egg };
// Speeds in tiles per second. Restrict flight tracking to ordinary
// targeted attacks whose projectiles identify a single source type.
struct Missile {
    std::string_view unit;
    double speed;
    std::string_view shot;
    double launch_radius = 0.;
};
inline constexpr Missile missiles[] = {
    {"SpearGoblin", 10., "SpearGoblinProjectile"},
    {"ZapMachine", 28., "ZapMachineProjectile"},
    {"Archer", 12., "ArcherArrow"},
    {"Musketeer", 20., "MusketeerProjectile"},
    {"MusketeerTurret", 20., "MusketeerTurret_Projectile", 1.4},
    {"BlowdartGoblin", 16., "BlowdartGoblinProjectile"},
    {"RascalGirl", 16., "RascalGirlProjectile"},
    {"LittlePrince", 16., "LittlePrinceProjectile"},
    {"WitchMother", 12., "VoodooProjectile"},
    {"LavaHound", 8., "LavaHoundProjectile"},
    {"Xbow", 32., "xbow_projectile"},
    {"Cannon", 20., "TowerCannonball"},
    {"Princess", 12., "PrincessProjectile"},
    {"BabyDragon", 10., "BabyDragonProjectile"},
    {"SkeletonDragon", 10., "SkeletonDragonProjectile"},
    {"BombTower", 10., "BombTowerProjectile"},
    {"IceWizard", 14., "IceWizardHeroProjectile"},
};
inline const Missile* missile(std::string_view n) {
    for (const auto& profile : missiles)
        if (n == profile.unit || (n.starts_with(profile.unit) &&
            (n.substr(profile.unit.size()).starts_with("_EV") || n.substr(profile.unit.size()) == "Hero")))
            return &profile;
    return nullptr;
}

inline double sight_range(std::string_view name) {
    if (name == "HogRider" || name == "Princess" || name == "RoyalHog" || name == "VoodooHog")
        return 9.5;
    if (name.starts_with("Firecracker"))
        return 8.;
    if (name == "Balloon" || name == "SkeletonBalloon")
        return 7.7;
    if (name == "ElectroGiant" || name == "EliteArcher" || name.starts_with("ElixirGolem") ||
        name == "Fisherman" || name == "Giant" || name == "GoblinGiant" || name == "Golem" ||
        name == "Ram" || name == "RoyalGiant")
        return 7.5;
    if (name == "BlowdartGoblin" || name == "Golemite" || name == "IceGolemite" || name.starts_with("Wallbreaker"))
        return 7.;
    if (name == "BattleRam")
        return 6.5;
    if (name == "Musketeer" || name == "AngryBarbarian" || name == "Assassin")
        return 6.;
    if (name == "GiantSkeleton" || name == "MiniZapMachine" || name == "Pekka" || name == "ZapMachine")
        return 5.;
    return 5.5;
}

// CRForge 81c05ce RouteFollower.crossWaterByJumping and the
// standard half-tile arena. A rider already over water should not
// turn back to a bridge when a tower or building acquires it.
inline bool water(Point p) {
    return p.y >= 15. && p.y < 17. && (p.x < 2.5 || p.x >= 4.5) &&
           (p.x < 13.5 || p.x >= 15.5);
}

inline Point crossing(const History& history, const cr::Entity& e, Point p, int tick) {
    if (!water(p) || history.tick < 0 || tick != history.tick + 5 ||
        !(e.name == "HogRider" || e.name.starts_with("RoyalHog") || e.name == "VoodooHog" ||
          e.name == "Prince" || e.name == "DarkPrince" || e.name == "DarkPrinceHero_Mount" ||
          e.name == "Ram")) return {};
    for (const auto& t : history.tracks) {
        if (t.projectile || t.id != e.entity_id || t.owner != e.owner) continue;
        const double step = std::sqrt(p.gap2(t.p));
        if (step < .67 || step > .9 || std::abs(p.y-t.p.y) < .25) break;
        return {(p.x-t.p.x)*3.2/step,(p.y-t.p.y)*3.2/step};
    }
    return {};
}

enum class Fan { none, hunter, firecracker, evolved_firecracker };

enum class GhostForm { none, royal, evolved, summon };

struct Piece {
    Point p;
    double hp, full, worth;
    bool own, building;
    bool tower = false, king = false, air = false, vs_air = false, vs_ground = true, structures = false;
    bool approaching = false, splash = false, burst = false, miner = false;
    bool jumps_to_tower = false;
    bool bandit = false, bandit_dashing = false;
    double bandit_windup = -1., dash_immunity_until = 0.;
    Point bandit_goal{};
    bool ignores_pushback = false, shield_blast = false;
    double damage = 135., period = 1.2, range = 1.2, blind = 0., speed = 1.2;
    double arrival = 0., ready = 0., next = 0., charge = 0., run = 0., jump = 0., landing = -1.;
    double lost_shield = 0., shield = 0., decay = 0., passenger_ready = .6, slowed = 0.;
    bool rider = false, split = false, zap = false;
    double windup = -1., first_release = -1.;
    Spawn spawn = Spawn::none;
    bool second_spawn = false;
    bool general = false, soldier = false, spectral = false;
    GhostForm ghost = GhostForm::none;
    double rage_leash = 0.;
    bool ghost_invisible = false, ghost_hit = false;
    double ghost_idle = 0.;
    int commander = -1;
    int drill_hides = 0;
    double birth = 1e6, death_elixir = 0., delayed = 0., untargetable_until = 0.;
    bool frost = false, ice = false, reflect = false, heals = false, healer = false;
    double chilled = 0., line = 0., blast = 0.;
    int chain = 0;
    const Missile* missile = nullptr;
    Fan fan = Fan::none;
    int destination = -1;
    double flight = 0., tower_damage = 0., spell_damage = 0.;
    cr::Id entity = -1;
    bool taunted = false;
    int target = -1, strikes = 0, beam = 0;
    double spear = -1., launch = -1.;
    bool reloading = false, drops_rage = false;
    bool in_range = false, kept = false, collector = false;
    int pursuit = -1;
    double sight = 5.5;
    Point across{}, recoil{};
    double size = .5; // Collision radius in tiles.
    double impact() const {
        return tower ? 173. : spear >= 0. ? 351. : damage;
    }
    double retained() const {
        return worth * (.25 + .75 * std::min(1., hp / full));
    }
    double material(double elapsed, double remaining) const {
        if (!collector || decay <= 0.) return retained() * (building ? .42 : 1.);
        // CharacterEntity.collectElixir pays once per 15 s. Value
        // production through this forecast and the remaining lifetime,
        // without treating future payments as available for an order.
        const double life = hp / decay;
        const double active = std::max(0.,elapsed-ready) + std::clamp(remaining,0.,life);
        // Allow for overflow, denial by spells, and the delay until
        // the first collection. Death pays the last point separately.
        return .85 * std::min(7.,active/15.) + (life <= remaining ? 1. : 0.);
    }
    double reach(const Piece& b) const { return range + size + b.size; }
    // Pause the observed tower firing cycle without stopping a shot
    // already in flight. Mobile attackers can reacquire their target:
    // gate their next action on recovery and keep their attack phase.
    void stun_for(double at, double duration) {
        const double end = at + duration;
        const double added = std::max(0.,end - std::max(at,ready));
        ready = std::max(ready,end);
        if (tower) next = std::max(ready,next + added);
        if (bandit_windup >= 0.)
            bandit_windup += added;
        strikes = 0;
        run = 0.;
    }
    bool bridges_only() const { return !air && ghost == GhostForm::none && !rage_leash; }
    bool dash_immune(double now) const {
        return bandit_dashing || dash_immunity_until > now + 1.e-6 ||
               (bandit_windup >= 0. && bandit_windup <= now + 1.e-6);
    }
    bool accepts(const Piece& b, double now, bool area = false) const {
        return own != b.own && !b.spectral && (area || !b.ghost_invisible) &&
               (!beam || !b.dash_immune(now)) && b.hp > 0 &&
               now >= b.arrival && now >= b.untargetable_until && (!structures || b.building) && (b.air ? vs_air : vs_ground);
    }
};
// Only a candidate generated from the current owner's public action mask
// carries an activation. It is not part of subsequent observations.
enum class Power { none, shield, turret, dismount, whirl, switch_lanes, upgrade };
inline Power power(std::string_view id) {
    if (id == "MiniPekkHeroAbility") return Power::upgrade;
    if (id == "MightyMinerLaneSwitch")
        return Power::switch_lanes;
    if (id == "Knight_hero_Ability")
        return Power::shield;
    if (id == "Musketeer_hero_Ability")
        return Power::turret;
    if (id == "DarkPrinceHero_Ability")
        return Power::dismount;
    if (id == "ValkyrieHero_Ability")
        return Power::whirl;
    return Power::none;
}
struct Activation {
    Power kind = Power::none;
    int source = -1;
    int child = -1;
    int start = -1;
    double delay = 0.;
};
// An incoming Barrel or an active Graveyard can draw an answer before
// the first troop appears. Track the first such threat on each flank.
struct Drop {
    const Card* card = nullptr;
    Point center{};
    double reveal = 0., landing = 0.;
};
// CRForge 81c05ce, BattleWorld.areaEffectOnHit and BuffComponent.overTime.
// The area admits a friendly troop once. Its four 250 ms heals follow it
// after it leaves the circle. Each attack starts a separate effect.
struct Healing {
    Point p;
    double start;
    bool own;
    int pulse;
    int source = -1;
    std::vector<double> entered{};

    void apply(std::vector<Piece>& units, double now, double until) {
        if (until <= start || now >= start+2.) return;
        entered.resize(units.size(), 100.);
        const bool active = now < start+1. && (source < 0 || units[source].hp > 0.);
        for (int i = 0; i < int(units.size()); ++i) {
            auto& a = units[i];
            if (a.own != own || a.tower || a.building || a.healer || a.hp <= 0. || a.arrival >= until)
                continue;
            auto& joined = entered[i];
            if (joined > now && active && p.gap2(a.p) <= 9.)
                joined = now == 0. && a.arrival <= 0. ? start : std::max({start, a.arrival, now});
            if (joined > until) continue;
            const int n = int(std::floor(4.*(until-joined)+1.e-6));
            if (n >= 1 && n <= 4 && now + 1.e-6 < joined + .25*n)
                a.hp = std::min(a.full - a.lost_shield, a.hp + pulse);
        }
    }
};

// CRForge ShapeTests.withinCircleShape tests the nearest point on a
// building square and the edge of a moving body's collision circle.
inline bool overlaps(Point center, double radius, const Piece& a) {
    if (!a.building) return center.gap2(a.p) < (radius+a.size)*(radius+a.size);
    const double dx = std::max(0., std::abs(center.x-a.p.x)-a.size);
    const double dy = std::max(0., std::abs(center.y-a.p.y)-a.size);
    return dx*dx + dy*dy < radius*radius;
}

struct Field : std::vector<Piece> {
    struct Blast { Point p; double at, damage; bool own; double radius = 3.; bool ground_only = false; double push = 0.; };
    struct Ray {
        Point origin, end;
        double next, damage;
        bool own, stops, at_muzzle, fireworks;
        std::vector<int> struck{};
    };
    struct Rocket {
        Point aim, direction;
        double at, damage;
        bool own, evolved;
    };
    struct Firework { Point p; double at, radius, lifetime; bool own; };
    struct Barrage {
        struct Bomb { Point p; double at; };
        double cannon_y;
        bool own;
        std::vector<Bomb> bombs{};
        std::vector<int> hit{};
    };
    std::vector<Blast> blasts;
    std::vector<Barrage> barrages;
    std::vector<Ray> rays;
    std::vector<Rocket> rockets;
    std::vector<Firework> fireworks;
    std::vector<Healing> healing;
    std::array<Drop, 2> drops{};
    void notice(const Card& card, Point p, double reveal, double landing) {
        auto& d = drops[p.x >= 9.];
        if (!d.card || landing < d.landing)
            d = {&card, p, std::max(.25, reveal), landing};
    }
    std::vector<Cast> committed;

    // Zap_EV1 schedules a separate, wider strike 1450 ms later.
    // Give each impact its own hit mask so both can stun a survivor.
    void cast(const Card* card, const Stats* stats, Point p, double start) {
        committed.push_back({card,p,start,true});
        if (card->id == Zap.id && stats && stats == find_stats(Zap.id,1))
            committed.push_back({card,p,start+1.45,true,4.5,true});
    }
    Activation activation;
};

inline Point direction(Point from, Point to) {
    const double distance = std::sqrt(from.gap2(to));
    return distance > 0. ? Point{(to.x - from.x) / distance, (to.y - from.y) / distance} : Point{};
}

inline Point offset(Point p, Point dir, double distance) {
    return {p.x + dir.x * distance, p.y + dir.y * distance};
}

// CannonBarrageRun and the 16.635.8 barrage action rows. The x columns are
// absolute, and both rows are in front of the cannon for either seat.
struct BarrageCell { double x, forward, fuse; };
inline constexpr BarrageCell barrage_cells[] = {
    {1.5,1.5,1.3}, {6.5,1.5,1.1}, {11.5,1.5,1.1}, {16.5,1.5,1.3},
    {1.,8.5,1.3}, {5.,8.5,1.2}, {9.,8.5,1.1}, {13.,8.5,1.2}, {17.,8.5,1.3},
};

inline void cannon_barrage(Field& f, double cannon_y, bool own, double start) {
    auto& salvo = f.barrages.emplace_back(Field::Barrage{cannon_y,own});
    for (const auto& cell : barrage_cells) {
        const double y = cannon_y + (own ? cell.forward : -cell.forward);
        if (y >= 0. && y <= 32.)
            salvo.bombs.push_back({{cell.x,y},start+cell.fuse});
    }
}

inline void observe_barrages(Field& f, const cr::Observation& o, const History& prev) {
    for (const auto& e : o.entities) {
        if (!e.position) continue;
        const bool projectile = e.entity_kind == "projectile" && e.name == "Cannon_EV1_barrage_projectile";
        if (!projectile && (e.entity_kind != "area" || !cannon_marker(e.name))) continue;
        const auto [x,y] = *e.position;
        const Point p{x*.001,o.own_y(y)*.001};
        const auto cell = std::ranges::find_if(barrage_cells,[&](const auto& a) { return std::abs(a.x-p.x) < .01; });
        if (cell == std::end(barrage_cells)) continue;
        const bool own = e.owner == o.owner;
        const double cannon_y = p.y + (own ? -cell->forward : cell->forward);
        auto salvo = std::ranges::find_if(f.barrages,[&](const auto& a) {
            return a.own == own && std::abs(a.cannon_y-cannon_y) < .01;
        });
        if (salvo == f.barrages.end()) {
            f.barrages.push_back({cannon_y,own});
            salvo = std::prev(f.barrages.end());
        }
        const double at = std::max(.05,cell->fuse-prev.age(e,o.tick)-.125);
        auto bomb = std::ranges::find_if(salvo->bombs,[&](const auto& a) { return a.p.gap2(p) < .001; });
        if (bomb == salvo->bombs.end())
            salvo->bombs.push_back({p,at});
        else
            bomb->at = std::min(bomb->at,at);
    }
    if (prev.tick < 0 || prev.tick+5 != o.tick) return;
    for (auto& salvo : f.barrages)
        for (const auto& old : prev.zones) {
            if (!old.cannon_bomb || (old.owner == o.owner) != salvo.own) continue;
            const auto p = *old.cannon_bomb;
            const auto cell = std::ranges::find_if(barrage_cells,[&](const auto& a) { return std::abs(a.x-p.x) < .01; });
            if (cell == std::end(barrage_cells) ||
                std::abs(p.y-salvo.cannon_y-(salvo.own ? cell->forward : -cell->forward)) >= .01 ||
                std::ranges::any_of(salvo.bombs,[&](const auto& a) { return a.p.gap2(p) < .001; }))
                continue;
            for (int k = 0; k < int(f.size()); ++k) {
                const auto& victim = f[k];
                if (victim.own == salvo.own || victim.spectral) continue;
                const auto track = std::ranges::find_if(prev.tracks,[&](const auto& a) {
                    return !a.projectile && a.id == victim.entity && a.owner != old.owner;
                });
                auto at_impact = victim;
                if (track != prev.tracks.end())
                    at_impact.p = track->p;
                else if (!victim.tower && std::ranges::find(prev.visible_targets,victim.entity) == prev.visible_targets.end())
                    continue;
                if (overlaps(p,2.,at_impact))
                    salvo.hit.push_back(k);
            }
        }
}

// CRForge RouteFollower.crossWaterByJumping. With no building pulling
// the rider, use its line to the same-lane princess tower. A route that
// misses the bridge stays on the water jump until the far bank.
inline bool jump_to_tower(const Piece& rider, const Piece& tower) {
    if (!rider.jumps_to_tower || !tower.tower || tower.king ||
        std::abs(rider.p.y-16.) > 4.5 ||
        (rider.p.y-16.)*(tower.p.y-16.) >= 0. ||
        (rider.p.x-9.)*(tower.p.x-9.) < 0.)
        return false;
    const double center = rider.p.x < 9. ? 3.5 : 14.5;
    const double mid = rider.p.x + (tower.p.x-rider.p.x)*(16.-rider.p.y)/(tower.p.y-rider.p.y);
    return std::abs(mid-center) >= 1.25;
}

inline Point river_step(Point p, Point travel, double dt) {
    const double bank = travel.y > 0. ? 17.25 : 14.75;
    const double until_bank = (bank-p.y)/travel.y;
    return offset(p,travel,std::clamp(until_bank,0.,dt));
}

inline Point bandit_goal(const Piece& a, const Piece& target) {
    const double distance = std::sqrt(a.p.gap2(target.p));
    const Point aim = offset(target.p,direction(target.p,a.p),std::min(distance,a.size+target.size));
    return {.5*std::floor(2.*std::clamp(aim.x,0.,17.999))+.25,
            .5*std::floor(2.*std::clamp(aim.y,0.,31.999))+.25};
}

// CRForge CharacterEntity.inDashRange, DashStart and RouteFollower.dashVisit.
// Only plain Assassin uses this path. One 50 ms native visit advances up to
// 500 units in 250-unit displacements and checks range after each.
inline bool bandit_step(Piece& a, const Field& f, int target, double now, double until,
                        Point& p, int& hit) {
    const auto* b = target < 0 ? nullptr : &f[target];
    if (!a.bandit_dashing) {
        if (!b || !a.accepts(*b,now)) {
            a.bandit_windup = -1.;
            return false;
        }
        const double d2 = a.p.gap2(b->p);
        if (a.bandit_windup < 0.) {
            const double min = 3.5 + a.size + b->size, max = 6. + b->size;
            if (now + 1.e-6 < a.next || d2 < min*min || d2 > max*max)
                return false;
            a.bandit_windup = now + .8;
        }
        a.in_range = false;
        if (a.bandit_windup > now + 1.e-6)
            return true;
        a.bandit_goal = bandit_goal(a,*b);
        a.bandit_windup = -1.;
        a.bandit_dashing = true;
    }
    for (double at = now+.025; at <= until + 1.e-6; at += .025) {
        const double remaining = std::sqrt(p.gap2(a.bandit_goal));
        p = offset(p,direction(p,a.bandit_goal),std::min(.25,remaining));
        const bool can_hit = b && a.accepts(*b,at);
        const double reach = b ? a.reach(*b) : 0.;
        if (p.gap2(a.bandit_goal) >= .25 &&
            !(can_hit && p.gap2(b->p) <= reach*reach))
            continue;
        if (can_hit && p.gap2(b->p) <= (reach+.5)*(reach+.5))
            hit = target;
        if (water(p))
            p.y = p.y < 16. ? 14.75 : 17.25;
        a.bandit_dashing = false;
        a.dash_immunity_until = at + .15;
        if (hit >= 0) {
            a.in_range = true;
            a.next = at + a.period;
        }
        break;
    }
    return true;
}

inline Point turn(Point dir, int degrees) {
    constexpr double radians = 3.141592653589793 / 180.;
    const double c = std::cos(degrees * radians), s = std::sin(degrees * radians);
    return {c * dir.x - s * dir.y, s * dir.x + c * dir.y};
}

// CRForge 81c05ce, ProjectileLauncher.launch/launchOne and BattleWorld.impactProjectile.
// Hunter's pellets share a muzzle and stop on independently selected collisions.
// The Firecracker's undamaging rocket scatters five piercing sparks at its aim.
inline void fan_attack(Field& f, const Piece& a, const Piece& target, double now) {
    const auto dir = direction(a.p, target.p);
    if (a.fan == Fan::hunter) {
        const auto muzzle = offset(a.p,dir,1.);
        for (int step = -4; step <= 5; ++step)
            f.rays.push_back({muzzle,offset(a.p,turn(dir,7*step),6.5),now,a.damage,a.own,true,true,false});
    } else {
        const double flight = std::max(0., std::sqrt(a.p.gap2(target.p)) - .2) / 10.;
        f.rockets.push_back({target.p,dir,now+flight,a.damage,a.own,a.fan==Fan::evolved_firecracker});
    }
}

template<class Strike>
inline void fan_contacts(Field& f, double now, double until, const std::vector<double>& damage, Strike strike) {
    for (const auto& rocket : f.rockets) {
        if (rocket.at > until + 1.e-6) continue;
        if (rocket.evolved)
            f.fireworks.push_back({rocket.aim,rocket.at,2.5,3.,rocket.own});
        for (int step = -2; step <= 2; ++step)
            f.rays.push_back({rocket.aim,offset(rocket.aim,turn(rocket.direction,16*step),5.),
                              rocket.at,rocket.damage,rocket.own,false,true,rocket.evolved});
    }
    std::erase_if(f.rockets,[&](const auto& rocket) { return rocket.at <= until + 1.e-6; });
    for (auto& ray : f.rays) {
        while (ray.next <= until + 1.e-6) {
            const double radius = (ray.stops ? .3 : .4) + (ray.at_muzzle ? .65 : 0.);
            int nearest = -1;
            double distance = 1.e6;
            for (int k = 0; k < int(f.size()); ++k) {
                const auto& victim = f[k];
                if (victim.own == ray.own || victim.spectral || victim.hp <= 0. || victim.arrival > ray.next || victim.dash_immune(ray.next) ||
                    !overlaps(ray.origin,radius,victim))
                    continue;
                if (ray.stops) {
                    if (damage[k] >= victim.hp) continue;
                    const auto gap = ray.origin.gap2(victim.p);
                    if (gap < distance) {
                        nearest = k;
                        distance = gap;
                    }
                } else if (std::ranges::find(ray.struck,k) == ray.struck.end()) {
                    strike(k,ray.damage);
                    ray.struck.push_back(k);
                }
            }
            if (nearest >= 0) {
                strike(nearest,ray.damage);
                ray.next = 1.e6;
                break;
            }
            const double remaining = std::sqrt(ray.origin.gap2(ray.end));
            if (remaining <= 1.e-6) {
                if (ray.fireworks) f.fireworks.push_back({ray.end,ray.next,1.2,2.5,ray.own});
                ray.next = 1.e6;
                break;
            }
            if (ray.at_muzzle && ray.stops) {
                ray.next += .1; // Expected value of the Hunter's uniform 200 ms launch delay.
            } else {
                ray.origin = offset(ray.origin,direction(ray.origin,ray.end),std::min(.55,remaining));
                ray.next += .05;
            }
            ray.at_muzzle = false;
        }
    }
    std::erase_if(f.rays,[](const auto& ray) { return ray.next >= 1.e6; });
    if (f.fireworks.empty()) return;
    for (int k = 0; k < int(f.size()); ++k) {
        const auto& victim = f[k];
        if (victim.hp <= 0. || victim.arrival > now || victim.spectral) continue;
        // The big and small zones of the same player's shot refresh one cast-specific buff.
        // Coalesce overlapping zones when the public observation has no cast id.
        for (const auto& effect : f.fireworks) {
            const double age = until - effect.at;
            const double pulse = .25 * std::floor(4. * age + 1.e-6);
            if (effect.own != victim.own && pulse >= .25 && pulse <= effect.lifetime &&
                now + 1.e-6 < effect.at + pulse && overlaps(effect.p,effect.radius,victim)) {
                strike(k,victim.tower ? 6. : 20.);
                break;
            }
        }
    }
    std::erase_if(f.fireworks,[&](const auto& effect) { return until >= effect.at+effect.lifetime; });
}

inline Piece body(const Stats* s, Point p, double hp, double full, double worth, bool own, bool building,
                  double velocity = -1.) {
    Piece a{p, hp, full, worth, own, building};
    if (s) {
        const auto name = s->unit;
        a.size = radius(name);
        a.sight = sight_range(name);
        a.shield_blast = name == "Wizard_EV1";
        a.ignores_pushback = ignores_area_pushback(name);
        if (name == "Ghost" || name == "Ghost_EV1" || name == "Ghost_EV1_Clone") {
            a.ghost = name == "Ghost_EV1" ? GhostForm::evolved : GhostForm::royal;
            a.ghost_invisible = true;
        }
        a.period = std::max(.25, s->hit_speed_ms.value_or(1200) * .001);
        a.damage = s->ranked_damage.value_or(0);
        if (name == "MiniPekkaHero" && full > 2220.)
            a.damage = std::floor(full * 295. / 543.);
        a.range = s->range.value_or(1250) * .001;
        a.blind = s->minimum_range.value_or(0) * .001;
        a.speed = s->move_speed.value_or(60) * .02;
        a.air = s->flying.value_or(false);
        a.vs_air = s->targets_air.value_or(false);
        a.vs_ground = s->targets_ground.value_or(true);
        a.structures = s->buildings_only.value_or(false);
        a.splash = s->splash.value_or(false);
        if (name.starts_with("Hunter")) {
            a.fan = Fan::hunter;
            a.splash = false;
        } else if (name.starts_with("Firecracker")) {
            a.fan = name == "Firecracker_EV1" ? Fan::evolved_firecracker : Fan::firecracker;
        }
        a.miner = name == Miner.stats.unit;
        a.jumps_to_tower = name == "HogRider" || name == "Ram";
        a.rider = name == "Ram";
        a.windup = first_strike(name);
        if (name.starts_with("AngryBarbarian_EV1"))
            a.spear = 0.;
        a.reloading = name == "ZapMachine";
        if (name == "RageBarbarian_EV1") a.spawn = Spawn::lumberjack;
        a.drops_rage = name == "RageBarbarian" || name == "RageBarbarian_EV1";
        a.missile = missile(name);
        a.frost = name.starts_with("IceWizard");
        a.ice = name.starts_with("IceSpirits");
        a.reflect = name.starts_with("ElectroGiant");
        a.heals = name == "HealSpirit";
        a.healer = name == "BattleHealer";
        if (name == "Balloon" || name == "BalloonHero") a.delayed = delayed_damage("BalloonBomb");
        if (name == "GiantSkeleton") a.delayed = delayed_damage("GiantSkeletonBomb");
        if (name == "BombTower") a.delayed = delayed_damage("BombTowerBomb");
        if (name.starts_with("IceGolemite"))
            a.blast = 134.;
        if (name == "Golem" || name.starts_with("Golem_EV"))
            a.blast = 360.;
        if (name.starts_with("ElectroSpirit"))
            a.chain = 9;
        if (name.starts_with("ElectroDragon"))
            a.chain = 3;
        if (name == "electro_dragon_ev1")
            a.chain = -1;
        if (name.starts_with("Bowler"))
            a.line = 7.;
        if (name.starts_with("EliteArcher"))
            a.line = 11.;
        a.split = name.starts_with("ElectroWizard");
        a.zap = a.split || a.chain || name.starts_with("MiniZapMachine");
        a.burst = name.starts_with("Wallbreaker") || name.ends_with("Spirit") || name.ends_with("Spirits");
        if (name.starts_with("Prince") && !name.starts_with("Princess"))
            a.charge = 2.5;
        if (name == "Ram")
            a.charge = 2.5;
        if (name.starts_with("DarkPrince") || name.starts_with("BattleRam"))
            a.charge = 3.;
        if (velocity > 1.85 && a.charge > 0.)
            a.run = a.charge;
        a.bandit = name == "Assassin";
        if (!a.bandit && name.starts_with("Assassin"))
            a.jump = 6.;
        if (name.starts_with("MegaKnight"))
            a.jump = 5.;
        if (name.starts_with("InfernoDragon"))
            a.beam = 1;
        if (name.starts_with("InfernoTower"))
            a.beam = 2;
        if (name == "MightyMiner")
            a.beam = 3;
        if (a.beam) {
            a.period = .4;
            a.windup = .16;
        }
        if (name.starts_with("BattleRam")) {
            a.burst = true;
            a.spawn = Spawn::barbarians;
        }
        if (name.starts_with("SkeletonBalloon")) {
            a.burst = true;
            a.spawn = Spawn::skeletons;
        }
        if (name.starts_with("GoblinGiant"))
            a.spawn = Spawn::spears;
        if (name == "Golem" || name.starts_with("Golem_EV"))
            a.spawn = Spawn::golemites;
        if (name.starts_with("LavaHound"))
            a.spawn = Spawn::pups;
        if (name == "Phoenix")
            a.spawn = Spawn::phoenix;
        a.death_elixir = combat::death_elixir(name);
        if (a.death_elixir > 0.)
            a.windup = .8;
        if (name == "ElixirGolem1")
            a.spawn = Spawn::halves;
        if (name == "ElixirGolem2")
            a.spawn = Spawn::blobs;
        if (name.starts_with("GoblinCage"))
            a.spawn = Spawn::brawler;
    }
    if (building) {
        a.speed = 0.;
        // Locked buildings.json LifeTime. The drill overrides decay
        // when it emerges, and the collector pays its side on death.
        const auto name = s ? s->unit : std::string_view{};
        const double life = name.starts_with("GoblinCage") ? 20. : name.starts_with("Tesla") ? 25. :
                            name == "ElixirCollector" ? 110. : 30.;
        a.decay = full / life;
        a.collector = name == "ElixirCollector";
    }
    return a;
}

// GhostEvo.attackEnded and the summon rows in locked 16.635.8. These are
// independent ground units, deployed on either side of the struck target.
struct GhostEcho {
    Point source, target;
    int reference;
    bool own;
};

inline Piece ghost_summon(Point p, double hp, double full, bool own) {
    auto a = body(&Ghost.stats,p,hp,full,.5,own,false);
    a.ghost = GhostForm::summon;
    a.ghost_invisible = false;
    a.damage = 130.;
    a.windup = .9;
    return a;
}

inline void ghost_echoes(Field& f, const GhostEcho& echo, double now) {
    const auto dir = direction(echo.source,echo.target);
    const Point across{-dir.y,dir.x};
    for (double sign : {-2.,2.}) {
        if (f.size() >= 54) return;
        auto p = offset(echo.target,across,sign);
        p = {std::clamp(p.x,.5,17.5),std::clamp(p.y,.5,31.5)};
        auto a = ghost_summon(p,130.,130.,echo.own);
        a.arrival = now + .05;
        a.ready = a.arrival + .8;
        a.target = echo.reference;
        f.push_back(a);
    }
}

// Secondary bodies may not have an independent card. Keep them in the
// same tile, second and level-16 damage units as the public card table.
inline void secondary(Piece& a, std::string_view name) {
    if (!name.empty()) {
        a.size = radius(name);
        a.sight = sight_range(name);
        a.ignores_pushback = ignores_area_pushback(name);
    }
    if (name.starts_with("Golemite")) {
        a.blast = 159.;
        a.structures = true;
        a.windup = 1.;
        a.range = .25;
        a.period = 2.5;
        a.damage = 134.;
        a.speed = .9;
        a.worth = 1.5;
    } else if (name == "DarkPrinceHero_Mount") {
        a.structures = true;
        a.range = .8;
        a.period = 1.6;
        a.damage = 286.;
        // ChargeRange uses the same hundredths of a tile as the
        // mounted hero (250 vs 300), not the attack range's millitiles.
        a.charge = 2.5;
        a.sight = 7.5;
        a.speed = 1.2;
        a.windup = .4;
        a.worth = 1.5;
    } else if (name == "GoblinBrawler" || name.ends_with("_GoblinBrawler")) {
        a.range = .8;
        a.period = 1.1;
        a.damage = 539.;
        a.speed = 1.8;
        a.worth = 2.5;
    } else if (name == "RascalGirl") {
        a.vs_air = true;
        a.missile = missile(name);
        a.range = 5.;
        a.period = 1.;
        a.damage = 200.;
        a.worth = 1.;
    } else if (name == "LavaPups") {
        a.air = a.vs_air = true;
        a.range = 1.6;
        a.period = 1.7;
        a.damage = 130.;
        a.worth = .55;
    } else if (name == "MusketeerTurret") {
        a.vs_air = true;
        a.range = 4.;
        a.period = .5;
        a.damage = 237.;
        a.decay = a.full / 10.;
        // The locked MusketeerTurret row has a 500 ms HitSpeed and zero LoadTime.
        a.size = .6;
        a.windup = a.period;
        a.missile = missile(name);
    } else if (name == "GoblinDummy") {
        a.damage = 106.;
        a.period = 1.1;
        a.speed = 2.4;
        a.range = .5;
    } else if (name == "VoodooHog") {
        a.damage = 85.;
        a.period = 1.2;
        a.range = .75;
    }
}

// The command becomes visible about a second after selection. Use the
// predicted position then, and cancel the effect if the source has died.
inline void deliver(Field& f, int step) {
    auto& event = f.activation;
    const double since = .2*step - event.delay;
    if (since + 1.e-6 < 1. || event.source < 0 || event.start >= 0)
        return;
    auto& hero = f[event.source];
    if (hero.hp <= 0.)
        return;
    if (event.kind == Power::upgrade) {
        // The public action has a 950 ms cast and a 200 ms trigger.
        // The quest counter is private. Credit the guaranteed one level
        // until the public maximum reveals the actual upgrade.
        hero.ready = std::max(hero.ready,event.delay+1.95);
        if (since + 1.e-6 < 1.2) return;
        if (hero.full == 2220.) {
            const int share = int(hero.hp) * 100000 / 2220;
            const int raised = std::max(int(hero.hp),2443 * share / 100000);
            hero.full = 2443.;
            hero.hp = raised + (2443-raised) * 30 / 100;
            hero.damage = 1327.;
        }
    } else if (event.kind == Power::switch_lanes) {
        // CharacterEntity.switchLanes @ 81c05ce. The trigger follows
        // execution by 500 ms. Only an alive miner leaves the bomb.
        if (since + 1.e-6 < 1.6) return;
        const double now = .2*step;
        f.blasts.push_back({hero.p,now+1.,delayed_damage("MightyMinerBomb"),hero.own});
        const double x = std::clamp(18.-hero.p.x,.25,17.75);
        hero.arrival = now + std::max(.05,std::abs(x-hero.p.x)/13.);
        hero.ready = hero.next = hero.arrival+1.;
        hero.p.x = x;
        if (water(hero.p)) hero.p.y = hero.p.y < 16. ? 14.75 : 17.25;
        hero.strikes = 0;
        hero.target = hero.pursuit = -1;
        hero.in_range = false;
    } else if (event.kind == Power::whirl) {
        if (!std::ranges::any_of(f, [&](const Piece& u) {
                return !u.own && !u.building && !u.air && u.hp > 0. && u.arrival <= .2 * step &&
                       u.p.gap2(hero.p) <= 30.25;
            }))
            return;
    } else if (event.kind == Power::shield) {
        const double added = std::max(0., 818. - hero.shield);
        hero.shield += added;
        hero.hp += added;
        hero.full += added;
        // Wall breakers have been observed continuing past the shield.
        // Do not rely on a structure seeker switching to a troop.
        for (auto& u : f) {
            if (u.structures || u.own || u.hp <= 0. || u.arrival > .2 * step || u.p.gap2(hero.p) > 42.25)
                continue;
            if (u.building && (u.p.gap2(hero.p) > std::pow(u.reach(hero), 2) || u.damage == 0.))
                continue;
            u.taunted = true;
        }
    } else {
        const bool turret = event.kind == Power::turret;
        const double hp = turret ? 2454. : 2167.;
        Piece child{hero.p, hp, hp, 1.5, true, turret};
        if (turret) {
            child.p.y = std::min(31.5, child.p.y + 2.5);
            child.speed = 0.;
            secondary(child, "MusketeerTurret");
        } else {
            secondary(child, "DarkPrinceHero_Mount");
            hero.p.y = std::max(.5, hero.p.y - 2.);
            hero.target = -1;
            hero.charge = 0.;
            hero.speed = 1.2;
            hero.ready = std::max(hero.ready, .2 * step + .5);
        }
        child.arrival = .2 * step;
        child.ready = child.arrival + 1.;
        event.child = f.size();
        f.push_back(child);
    }
    event.start = step;
}

inline void shield(Piece& a, double health) {
    a.shield = health;
    a.hp += health;
    a.full += health;
}

// CRForge 81c05ce30c02180c3a03234ce6f77a3ea40e15cd, CharacterEntity.java
// and CharacterSpawns.java. The first production tick overlaps deployment.
inline void production(Piece& unit, double since, bool evolved = false) {
    unit.damage = unit.speed = 0.;
    unit.decay = unit.full / 10.;
    unit.size = .5;
    unit.spawn = Spawn::drill;
    if (evolved) {
        const int share = int(100. * unit.hp / unit.full);
        unit.drill_hides = (share > 66) + (share > 33);
        since = std::max(0.,since - (2 - unit.drill_hides));
    }
    unit.birth = unit.arrival + 1.95 - since;
    while (unit.birth <= 1.e-6)
        unit.birth += 3.;
}

// Tombstone produces pairs four seconds apart, starting while
// deploying. The reworked hut waits for a target in its seven-tile
// search circle (GoblinHutLifeState and BattleGoblinHutTest, 81c05ce).
inline void spawner(Piece& a, std::string_view name, double age) {
    if (name == "Tombstone") {
        a.spawn = Spawn::tomb;
        a.birth = a.arrival + .75 - age;
        while (a.birth <= 1.e-6) {
            a.birth += a.second_spawn ? 3.5 : .5;
            a.second_spawn = !a.second_spawn;
        }
    } else if (name == "GoblinHut_Rework") {
        a.spawn = Spawn::hut;
        a.birth = a.arrival + std::max(0.,1.-age);
    }
}

// CRForge EntityDeaths.deathProjectiles and the locked PhoenixFireball,
// PhoenixEgg and PhoenixNoRespawn rows (16.635.8).
inline Piece phoenix_egg(Point p, bool own, double hp, double full, double arrival, double age = 0.) {
    auto egg = body(nullptr,p,hp,full,1.,own,false);
    egg.size = radius("PhoenixEgg");
    egg.speed = egg.damage = 0.;
    egg.arrival = arrival;
    egg.spawn = Spawn::phoenix_egg;
    egg.birth = arrival + std::max(.05,3.8-age);
    egg.untargetable_until = arrival + std::max(0.,.3-age);
    return egg;
}

inline void phoenix_fireball(Field& f, Point p, bool own, double at, bool clone = false) {
    f.blasts.push_back({p,at,261.,own,2.5,false,2.});
    if (f.size() < 54) {
        const double hp = clone ? 1. : 507.;
        f.push_back(phoenix_egg(p,own,hp,hp,at));
    }
}

inline void produce(Field& f, Piece& parent, double until) {
    if (parent.spawn == Spawn::phoenix_egg) {
        const auto stats = combat::profile("Phoenix");
        const double hp = parent.full <= 1. ? 1. : stats.stats->ranked_hitpoints.value_or(1680);
        // SpawnPlacement's first passable quarter turn, starting forward.
        const double forward = parent.own ? 1.1 : -1.1;
        const double side = parent.p.x > 9. ? 1.1 : -1.1;
        Point p{parent.p.x+.001,parent.p.y};
        for (Point d : std::array<Point,4>{{{0.,forward},{side,0.},{0.,-forward},{-side,0.}}}) {
            const Point q{parent.p.x+d.x,parent.p.y+d.y};
            if (q.x < .001 || q.y < .001 || q.x >= 17.999 || q.y >= 31.999 ||
                water(q) || water({q.x-.001,q.y}) || water({q.x,q.y-.001}) ||
                water({q.x-.001,q.y-.001}))
                continue;
            p = q;
            break;
        }
        p = {std::clamp(p.x,.25,17.75),std::clamp(p.y,.25,31.75)};
        auto reborn = body(stats.stats,p,hp,hp,stats.cost,parent.own,false);
        reborn.spawn = Spawn::none;
        reborn.windup = first_strike("PhoenixNoRespawn");
        reborn.arrival = until;
        reborn.ready = until+.75;
        parent.hp = 0.;
        if (f.size() < 54)
            f.push_back(reborn);
        return;
    }
    if (f.size() >= 54)
        return;
    Point p = parent.p;
    if (parent.spawn == Spawn::hut) {
        if (parent.ready > until) return;
        const Piece* nearest = nullptr;
        for (const auto& u : f)
            if (parent.accepts(u,until) && overlaps(p,7.,u) &&
                (!nearest || p.gap2(u.p) < p.gap2(nearest->p)))
                nearest = &u;
        if (!nearest) return;
        const double angle = std::atan2(nearest->p.y-p.y,nearest->p.x-p.x) +
                             (parent.second_spawn ? -.349066 : .349066);
        p.x += 1.2*std::cos(angle);
        p.y += 1.2*std::sin(angle);
        parent.second_spawn = !parent.second_spawn;
        parent.birth = until + 2.2;
        const double hp = *SpearGoblins.stats.ranked_hitpoints;
        auto child = body(&SpearGoblins.stats,p,hp,hp,.5,parent.own,false);
        child.arrival = until;
        child.ready = until + .5;
        f.push_back(child);
        return;
    }
    if (parent.spawn == Spawn::tomb) {
        p.y += parent.own ? 1.5 : -1.5;
        parent.birth += parent.second_spawn ? 3.5 : .5;
        parent.second_spawn = !parent.second_spawn;
        const double hp = *Skeletons.stats.ranked_hitpoints;
        auto child = body(&Skeletons.stats,p,hp,hp,.2,parent.own,false);
        child.arrival = child.ready = until;
        f.push_back(child);
        return;
    }
    p.y += parent.own ? 1. : -1.;
    parent.birth += 3.;
    const double hp = Goblins.stats.ranked_hitpoints.value_or(323);
    auto child = body(&Goblins.stats, p, hp, hp, .6, parent.own, false);
    child.windup = first_strike("Goblin");
    child.arrival = child.ready = until;
    f.push_back(child);
}

// CRForge 81c05ce GoblinDrillRelocateRun and GoblinDrill_EV1_Hide_Group.
// Stop the spawn clock while hidden. Keep the last visible tile until
// the next observation supplies the relocated position on the tower ring.
inline void hide_drill(Field& f, Piece& a, double now) {
    const int count = a.drill_hides--;
    a.arrival = a.ready = now + 1.;
    a.birth += 1.;
    const bool own = a.own;
    const auto p = a.p;
    for (int i = 0; i < count && f.size() < 54; ++i) {
        const double hp = *Goblins.stats.ranked_hitpoints;
        const double dx = (i ? .5 : -.5) * (own ? 1. : -1.);
        auto child = body(&Goblins.stats,{p.x+dx,p.y},hp,hp,.6,own,false);
        child.arrival = now + .05;
        child.ready = child.arrival + .5;
        child.windup = first_strike("Goblin");
        f.push_back(child);
    }
}

// CRForge 81c05ce, BattleRageBarbarianEvoTest. The ghost consumes
// Rage as a lifetime refresh, without gaining speed or dropping a bottle.
inline Piece lumber_ghost(Point p, bool own, double arrival) {
    auto a = body(&RageBarbarian.stats,p,4.,4.,0.,own,false);
    a.drops_rage = false;
    a.ghost_invisible = true;
    a.arrival = arrival;
    a.ready = std::max(0.,arrival + 1.);
    a.rage_leash = std::max(0.,arrival) + 1.;
    return a;
}

// Add descendants only after simultaneous hits have resolved. They may be
// targeted on the next step and pay their own deployment delay.
inline void release(Field& f, const Piece dead, double now) {
    if (dead.spawn == Spawn::phoenix) {
        phoenix_fireball(f,dead.p,dead.own,now+.05,dead.full <= 1.);
        return;
    }
    if (dead.spawn == Spawn::none || f.size() >= 54)
        return;
    const Stats* s = nullptr;
    int count = 2;
    double hp = 0., delay = .6, spread = .65, value = 0.;
    std::string_view name;
    switch (dead.spawn) {
    case Spawn::lumberjack:
        f.push_back(lumber_ghost(dead.p,dead.own,now+.55));
        return;
    case Spawn::barbarians:
        s = &Barbarians.stats;
        delay = 1.;
        value = 1.;
        break;
    case Spawn::tomb:
        s = &Skeletons.stats;
        count = 4;
        delay = .5;
        spread = 1.;
        value = .2;
        break;
    case Spawn::hut:
        count = 1;
        [[fallthrough]];
    case Spawn::spears:
        s = &SpearGoblins.stats;
        delay = .7;
        value = .6;
        break;
    case Spawn::skeletons:
        s = &Skeletons.stats;
        count = 7;
        delay = .5;
        spread = 1.1;
        value = .2;
        break;
    case Spawn::golemites:
        name = "Golemite";
        hp = 1660.;
        spread = 1.35;
        break;
    case Spawn::pups:
        name = "LavaPups";
        count = 6;
        hp = 343.;
        spread = 1.6;
        break;
    case Spawn::blobs:
    case Spawn::halves: {
        const auto child = combat::profile(dead.spawn == Spawn::blobs ? "ElixirGolem4" : "ElixirGolem2");
        s = child.stats;
        value = child.cost;
        // CharacterSpawns.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd.
        // Both rings have a .75-tile radius and no extra deployment time.
        spread = .75;
        delay = .05;
        break;
    }
    case Spawn::drill:
        s = &Goblins.stats;
        spread = .5;
        delay = .5;
        value = .6;
        break;
    case Spawn::brawler:
        name = "GoblinBrawler";
        hp = 1791.;
        count = 1;
        delay = .5;
        break;
    default:
        return;
    }
    if (s)
        hp = s->ranked_hitpoints.value_or(0);
    for (int i = 0; i < count; ++i) {
        Point p = dead.p;
        if (count > 1) {
            double angle = 6.28318530718 * i / count;
            p.x += spread * std::cos(angle);
            p.y += spread * std::sin(angle);
        }
        auto child = body(s, p, hp, hp, value, dead.own, false);
        secondary(child, name);
        if (dead.spawn == Spawn::drill)
            child.windup = first_strike("Goblin");
        child.arrival = now;
        child.ready = now + delay;
        f.push_back(child);
    }
}

// Infer a projectile's destination from its visible bearing. At the first
// sighting the firing tower stands in for the previous projectile point.
inline void track_shots(const cr::Observation& o, const History& prev, Field& f) {
    for (const auto& e : o.entities) {
        const bool king = e.name == "KingProjectile";
        if (!e.position || (!king && e.name != "TowerPrincessProjectile"))
            continue;
        const Point shot{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
        Piece* tower = nullptr;
        double distance = 100.;
        for (auto& t : f) {
            if (!t.tower || t.king != king || t.own != (e.owner == o.owner))
                continue;
            double d = t.p.gap2(shot);
            if (d < distance) {
                tower = &t;
                distance = d;
            }
        }
        if (!tower)
            continue;
        Point origin = tower->p;
        if (prev.tick + 5 == o.tick)
            for (const auto& t : prev.tracks)
                if (t.owner == e.owner && t.id == e.entity_id && t.projectile)
                    origin = t.p;
        const double length = std::sqrt(origin.gap2(shot));
        if (length < .25)
            continue;
        const double dx = (shot.x - origin.x) / length, dy = (shot.y - origin.y) / length;
        double error = 2.4;
        int target = -1;
        for (int i = 0; i < int(f.size()); ++i) {
            const auto& u = f[i];
            if (u.tower || u.own == tower->own || u.p.gap2(tower->p) > 100.)
                continue;
            const double x = u.p.x - shot.x, y = u.p.y - shot.y;
            const double along = x * dx + y * dy;
            double score = std::abs(y * dx - x * dy) + .12 * std::abs(along) + 2.5 * std::max(0., -along);
            if (score < error) {
                error = score;
                target = i;
            }
        }
        if (target < 0)
            continue;
        const double speed = king ? 20. : 12.;
        // Only the princess tower benefits from extrapolating the lock.
        if (!king) {
            tower->target = target;
            tower->in_range = true;
        }
        tower->next = std::max(0., tower->period - std::sqrt(distance) / speed);
        tower->flight = std::sqrt(shot.gap2(f[target].p)) / speed;
        tower->destination = target;
    }
}

// A public flight and a field effect can already commit troops to a
// tower before any of those troops are visible. Keep their arrival times
// on the same clock as hypothetical deployments, for either seat.
// CRForge 81c05ce30c02180c3a03234ce6f77a3ea40e15cd, Formation.java,
// CharacterSpawns.java and PushPass.java. Approximate the settled
// triangle during deployment using only live towers and the three children.
inline std::array<Point, 3> barrel_group(const Field& f, Point center, bool own) {
    const double side = center.x < 9. ? -1. : 1.;
    const double forward = own ? 1. : -1.;
    std::array<Point, 3> group{{{center.x, center.y + forward * .577},
                                {center.x + side * .499, center.y - forward * .288},
                                {center.x - side * .499, center.y - forward * .288}}};
    for (const auto& tower : f) {
        if (!tower.tower || tower.hp <= 0. || tower.p.gap2(center) > 6.25)
            continue;
        for (int pass = 0; pass < 12; ++pass) {
            auto next = group;
            bool moved = false;
            for (int i = 0; i < 3; ++i) {
                const auto p = group[i];
                Point shift{};
                int count = 0;
                auto separate = [&](Point q, double reach, double mass) {
                    const double d = std::sqrt(p.gap2(q));
                    if (d >= reach || d < .0001)
                        return;
                    const double scale = std::min(.3, mass * (reach - d)) / d;
                    shift.x += scale * (p.x - q.x);
                    shift.y += scale * (p.y - q.y);
                    ++count;
                };
                separate(tower.p, tower.size + .5, 10.);
                for (int j = 0; j < 3; ++j)
                    if (j != i)
                        separate(group[j], 1., 1.);
                if (count) {
                    next[i].x += .5 * shift.x / count;
                    next[i].y += .5 * shift.y / count;
                    moved = true;
                }
            }
            if (!moved)
                break;
            group = next;
        }
    }
    return group;
}

inline void barrel(Field& f, Point center, bool own, double at, bool decoy = false) {
    if (own) {
        const double flight = std::sqrt(center.gap2({9., 3.})) / 8.;
        f.notice(GoblinBarrel, center, at - flight + .25, at);
    }
    const auto& s = Goblins.stats;
    const double hp = decoy ? 130. : s.ranked_hitpoints.value_or(323);
    for (Point p : barrel_group(f, center, own)) {
        p.x = std::clamp(p.x, .25, 17.75);
        p.y = std::clamp(p.y, .25, 31.75);
        auto a = body(&s, p, hp, hp, decoy ? .25 : .6, own, false);
        if (decoy) secondary(a,"GoblinDummy");
        a.arrival = at;
        a.ready = at + 1.1;
        a.windup = first_strike("BarrelGoblin");
        f.push_back(a);
    }
}

inline void grave(Field& f, Point center, bool own, double age) {
    if (own && age < 5.5)
        f.notice(Graveyard, center, .25 - age, std::max(0., 2.2 - age));
    // Locked Graveyard_rework_Group delays and offsets relative to the caster.
    constexpr Point offsets[] = {{0., 3.5}, {-3.5, 0.}, {-2.5, 2.5}, {0., -3.5},
                                 {3.5, 0.}, {2.5, -2.5}, {-2.5, -2.5}, {2.5, 2.5}};
    constexpr int order[] = {1, 2, 3, 4, 5, 1, 3, 6, 4, 0, 7, 2};
    constexpr int ticks[] = {44, 54, 66, 76, 88, 98, 110, 120, 130, 142, 152, 164};
    for (int i = 0; i < 12; ++i) {
        const double at = ticks[i] * .05 - age;
        if (at <= .01)
            continue;
        const auto off = offsets[order[i]];
        Point p{std::clamp(center.x + (center.x > 9. ? -off.x : off.x), .25, 17.75),
                std::clamp(center.y + (own ? off.y : -off.y), .25, 31.75)};
        auto a = body(&Skeletons.stats, p, 130., 130., .3, own, false);
        a.arrival = at;
        a.ready = at + .5;
        f.push_back(a);
    }
}

inline void arrivals(const cr::Observation& o, const History& prev, Field& f) {
    auto rolls = prev.rolls;
    prev.add_rolls(o, rolls);
    for (const auto& r : rolls) {
        double age = (o.tick - r.tick) * .05;
        if (age >= (r.card->id == Log.id ? 2.75 : 1.5))
            continue;
        Cast active{r.card, r.p, -1.25 - age, r.owner == o.owner};
        f.committed.push_back(active);
    }
    for (const auto& e : o.entities) {
        if (!e.position)
            continue;
        const bool own = e.owner == o.owner;
        Point p{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
        if (e.entity_kind == "area" &&
            (e.name == "BattleHealerHeal" || e.name == "BattleHealerSpawnHealArea")) {
            f.healing.push_back({p, -prev.age(e,o.tick), own, e.name == "BattleHealerHeal" ? 40 : 80});
            continue;
        }
        if (const auto hit = delayed_damage(e.name)) {
            const auto& clock = e.deployment_runtime;
            const int ms = clock ? clock->remaining_wall_ms.value_or(clock->remaining_native_ms.value_or(0)) : 0;
            const double fuse = e.name == "MightyMinerBomb" ? 1. : 3.;
            const auto remaining = ms > 0 ? .001 * ms : std::max(.05, fuse - prev.age(e,o.tick));
            f.blasts.push_back({p,remaining,hit,own});
            continue;
        }
        // The marker lasts only until the second pulse. The original
        // Zap area can outlive both strikes, and must not start a third.
        if (e.entity_kind == "area" && e.name == "DummyZap_EV1_Visual") {
            const double left = 1.45-prev.age(e,o.tick);
            if (left > 0.) f.committed.push_back({&Zap,p,left-1.25,own,4.5,true});
            continue;
        }
        if (e.entity_kind == "area" && e.name == "HealSpirit") {
            f.committed.push_back({&Heal, p, -prev.age(e, o.tick), own});
            continue;
        }
        // The visible zone appears one observation before the damage
        // pulse. Never replay that pulse across a gap in our history.
        if (e.entity_kind == "area" && (e.name == "Rage" || e.name == "BarbarianRage" ||
                                       e.name == "BarbarianRageEvoAeO")) {
            const double elapsed = prev.tick + 5 == o.tick ? prev.age(e,o.tick) : .25;
            f.committed.push_back({&Rage,p,-1.25-elapsed,own,e.name == "Rage" ? 4.5 : 5.5});
            continue;
        }
        if (e.entity_kind == "area" &&
            (e.name == "Poison" || e.name == "Earthquake" || e.name == "Tornado")) {
            const auto* card = e.name == "Poison" ? &Poison : e.name == "Earthquake" ? &Earthquake : &Tornado;
            f.committed.push_back({card, p, -1.25 - prev.age(e, o.tick), own});
            continue;
        }
        if (e.entity_kind == "projectile" && e.visible_aim &&
            (e.name == "FireballSpell" || e.name == "SnowballSpell" || e.name == "RocketSpell")) {
            // The observed destination is optional. Do not extrapolate a
            // tower hit from direction alone, especially for short shots.
            Point q{(*e.visible_aim)[0] * .001, o.own_y((*e.visible_aim)[1]) * .001};
            // Barrage bombs fall vertically. Some public vocabularies expose the
            // shared FireballSpell display name; the matching marker owns that clock.
            if (e.name == "FireballSpell" && p.gap2(q) < .001 &&
                std::ranges::any_of(o.entities,[&](const auto& marker) {
                    return marker.owner == e.owner && cannon_marker(marker.name) && marker.position == e.position;
                }))
                continue;
            const auto* card = e.name == "FireballSpell" ? &Fireball :
                               e.name == "SnowballSpell" ? &Snowball : &Rocket;
            double speed = card == &Fireball ? 12. : card == &Snowball ? 16. : 7.;
            Point start{9., own ? 3. : 29.};
            if (q.x >= 0. && q.x <= 18. && q.y >= 0. && q.y <= 32. &&
                std::sqrt(p.gap2(start)) + std::sqrt(p.gap2(q)) < std::sqrt(q.gap2(start)) + .25)
                f.committed.push_back({card, q, -1. - std::sqrt(p.gap2(start)) / speed, own});
            continue;
        }
        if (e.name == "Graveyard_rework" && e.entity_kind == "area") {
            // Executed at the beginning of the five-tick sample. Skip
            // births already accounted for by the observed skeletons.
            grave(f, p, own, prev.age(e, o.tick) + .25);
            continue;
        }
        const bool decoy = e.name == "GoblinBarrelSpell_EV1_Decoy";
        if (e.entity_kind != "projectile" ||
            (!decoy && e.name != "GoblinBarrelSpell" && e.name != "GoblinBarrelSpell_EV1"))
            continue;
        const Point start{9., own ? 3. : 29.};
        const double dy = p.y - start.y;
        if (std::abs(dy) < .5)
            continue;
        Point aim{};
        double miss = 2.75;
        for (const auto& t : f) {
            if (!t.tower || t.own == own)
                continue;
            double scale = (t.p.y - start.y) / dy;
            if (scale < .85)
                continue;
            double x = start.x + scale * (p.x - start.x);
            double error = std::abs(x - t.p.x);
            if (error >= miss)
                continue;
            miss = error;
            aim = {std::clamp(x, .5, 17.5), t.p.y};
        }
        if (miss >= 2.75)
            continue;
        if (e.visible_aim) {
            Point q{(*e.visible_aim)[0] * .001, o.own_y((*e.visible_aim)[1]) * .001};
            if (q.gap2(aim) < 6.25)
                aim = q;
        }
        barrel(f, aim, own, std::max(.05, std::sqrt(p.gap2(aim)) / 8. + .1),decoy);
    }
}

// Estimate which archer released each shot and which body it is
// approaching. A missing shooter or an ambiguous path can be ignored.
inline void track_missiles(const cr::Observation& o, const History& prev, Field& f) {
    for (const auto& e : o.entities) {
        if (e.entity_kind != "projectile" || !e.position)
            continue;
        auto kind = std::ranges::find(missiles, e.name, &Missile::shot);
        if (kind == std::end(missiles))
            continue;
        const Point p{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
        std::optional<Point> last;
        if (prev.tick + 5 == o.tick)
            for (const auto& t : prev.tracks)
                if (t.owner == e.owner && t.id == e.entity_id && t.projectile)
                    last = t.p;
        Piece* source = nullptr;
        int target = -1;
        double error = 1.6;
        for (auto& a : f) {
            if (a.missile != kind || a.own != (e.owner == o.owner) || a.destination >= 0)
                continue;
            const double traveled = std::sqrt(a.p.gap2(p));
            if (traveled > a.range + (a.reloading ? 3. : 2.) || (!last && traveled > .25 * kind->speed + 1.5))
                continue;
            const Point start = last.value_or(a.p);
            const double length = std::sqrt(start.gap2(p));
            if (length < .18)
                continue;
            const double dx = (p.x - start.x) / length, dy = (p.y - start.y) / length;
            for (int i = 0; i < int(f.size()); ++i) {
                const auto& b = f[i];
                if (!a.accepts(b, 0.) || a.p.gap2(b.p) > std::pow(a.reach(b) + 1., 2))
                    continue;
                const double x = b.p.x - p.x, y = b.p.y - p.y;
                const double along = x * dx + y * dy;
                // A stationary tower can remain locked while a closer
                // defender walks into the line of an X-Bow bolt.
                const double lateral = std::abs(x * dy - y * dx);
                const bool aligned = b.tower && kind->unit == "Xbow" && lateral < .06;
                const double miss = lateral + (aligned ? .005 : .12) * std::abs(along) +
                                    2. * std::max(0., -along) + .05 * traveled;
                if (miss < error) {
                    source = &a;
                    target = i;
                    error = miss;
                }
            }
        }
        if (source) {
            const double distance = std::max(0., std::sqrt(source->p.gap2(p)) - kind->launch_radius);
            source->next = std::max(0., source->period - distance / kind->speed);
            source->flight = std::sqrt(p.gap2(f[target].p)) / kind->speed;
            source->destination = source->target = target;
            source->in_range = true;
        }
    }
}

// 16.635.8 SkeletonArmy_EV1_Check_General_Alive. Infer the group
// only when a single general is visible for the soldiers' owner.
inline void arm_general(Piece& a) {
    a.general = true;
    a.damage = 130.;
    a.worth = .2;
    a.speed = 1.8;
    a.period = 1.;
    a.windup = .5;
    a.range = 1.6;
}

inline bool revive(Field& f, Piece& a, double now) {
    if (a.commander < 0 || f[a.commander].hp <= 0.) return false;
    const Point p = a.p;
    const int index = a.commander;
    a = body(&Skeletons.stats,p,4.,4.,.2,a.own,false);
    a.speed = 1.2;
    a.arrival = now + .05;
    a.ready = a.arrival + 1.;
    a.spectral = true;
    a.commander = index;
    return true;
}

inline Field observe(const cr::Observation& o, const History& prev) {
    Field f;
    f.reserve(o.entities.size() + 12);
    for (const auto& t : o.towers) {
        if (!t.active.value_or(false) || !t.position || !t.hitpoints)
            continue;
        Point p{(*t.position)[0] * .001, o.own_y((*t.position)[1]) * .001};
        Piece a{p,  double(*t.hitpoints), double(t.max_hitpoints.value_or(*t.hitpoints)),
                0., t.owner == o.owner,   true};
        a.tower = a.vs_air = true;
        a.king = t.tower_kind == "king";
        a.size = a.king ? 1.4 : 1.;
        a.speed = 0.;
        a.range = a.king ? 7. : 7.5;
        a.period = a.king ? 1. : .8;
        if (!a.king) {
            // CRForge AttackTimerAdvance.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd.
            // The 16.635.8 PrincessTower row has 800 ms HitSpeed and no LoadTime.
            const int idle = prev.tower_idle_tick(t.owner, p, o.tick);
            if (idle >= 0) {
                const double age = .05 * (o.tick - idle) - .125;
                if (age <= a.period)
                    a.first_release = a.period - age;
                if (idle == prev.tick)
                    a.windup = a.period;
            }
        }
        const bool awake = !a.king || king_triggered(o,t);
        a.damage = awake ? 173. : 0.;
        if (a.king) {
            // CRForge TowerEntity: 70 ticks to enable targeting, then
            // 10 ticks to load the first projectile. Damage never restarts it.
            a.windup = .5;
            if (awake && prev.tick >= 0 && o.tick >= prev.tick && o.tick - prev.tick <= 5) {
                const int since = prev.king_since[t.owner] >= 0 ? prev.king_since[t.owner] : o.tick;
                const double age = .05 * (o.tick - since);
                a.ready = std::max(0., 3.5 - age);
                if (age < 4.)
                    a.first_release = 4. - age;
            }
        }
        f.push_back(a);
    }
    for (const auto& e : o.entities) {
        if (!e.position || (e.entity_kind != "character" && e.entity_kind != "building"))
            continue;
        auto [s, cost] = combat::profile(e.name);
        if (e.name == "PhoenixNoRespawn") {
            s = combat::profile("Phoenix").stats;
            cost = 4.;
        }
        if (e.name == "Graveyard_rework_Skeleton" || e.name == "SkeletonArmy_EV1_Spectral") {
            s = &Skeletons.stats;
            cost = .35;
        }
        if (e.name == "BarrelGoblin" || e.name == "Goblin") {
            s = &Goblins.stats;
            cost = .6;
        }
        if (e.name == "DarkPrinceHero_Walking") {
            s = &DarkPrince.stats;
            cost = 2.;
        }
        if (e.name.starts_with("AngryBarbarian_EV1")) {
            s = &AngryBarbarians.stats;
            cost = 3.;
        }
        if (e.name == "BarbLogBarbarianHero") {
            s = &Barbarians.stats;
            cost = 1.;
        }
        if (e.name == "SpearGoblin_Dummy") {
            s = &SpearGoblins.stats;
            cost = .5;
        }
        if (e.name == "VoodooHog") {
            s = &RoyalHogs.stats;
            cost = .7;
        }
        // Mounted rider is not another independently targetable melee body.
        if (e.name == "RamRider" || e.name.starts_with("SpearGoblinGiant") ||
            e.name == "IceWizardHeroFloatingCube" || e.name == "GhostOverlay")
            continue;
        const double hp = e.hitpoints.value_or(e.max_hitpoints.value_or(0));
        if (hp <= 0.)
            continue;
        Point p{(*e.position)[0] * .001, o.own_y((*e.position)[1]) * .001};
        auto a = body(s, p, hp, e.max_hitpoints.value_or(int(hp)), cost, e.owner == o.owner,
                      e.entity_kind == "building", prev.speed(e, p, o.tick));
        if (e.name == "PhoenixEgg") {
            const double age = prev.age(e,o.tick);
            a = phoenix_egg(p,e.owner == o.owner,hp,e.max_hitpoints.value_or(int(hp)),0.,age);
        } else if (e.name == "PhoenixNoRespawn") {
            a.spawn = Spawn::none;
            a.windup = first_strike(e.name);
            if (prev.tick + 5 == o.tick)
                a.ready = std::max(0.,.625-prev.age(e,o.tick));
        }
        if (e.name.starts_with("Ghost_EV1_Summon_"))
            a = ghost_summon(p,hp,e.max_hitpoints.value_or(130),e.owner == o.owner);
        if (e.name == "RageBarbarianEvoGhost")
            a = lumber_ghost(p,e.owner == o.owner,-prev.age(e,o.tick));
        if (e.name == "BarrelGoblin" || e.name == "Goblin")
            a.windup = first_strike(e.name);
        a.entity = e.entity_id;
        a.air = airborne(e.name);
        a.approaching = prev.approaching(e, p, o.tick);
        a.across = crossing(prev,e,p,o.tick);
        secondary(a, e.name);
        if (a.building) spawner(a,e.name,prev.age(e,o.tick));
        if (a.spawn == Spawn::hut) {
            // A recently observed child near the hut establishes a
            // lower bound on the time to its next production cycle.
            for (const auto& u : o.entities) {
                if (u.name != "SpearGoblin_Dummy" || u.owner != e.owner || !u.position) continue;
                Point q{(*u.position)[0]*.001,o.own_y((*u.position)[1])*.001};
                const double age = prev.age(u,o.tick);
                if (age < 2.2 && p.gap2(q) < std::pow(1.8+2.4*age,2))
                    a.birth = std::max(a.birth,2.2-age);
            }
        }
        if (e.name == "GoblinDrill" || e.name == "GoblinDrill_EV1")
            production(a,prev.age(e,o.tick),e.name == "GoblinDrill_EV1");
        if (e.name.starts_with("AngryBarbarian_EV1")) {
            a.spear = std::max(0., 5. - .05 * (o.tick - prev.last_shot(o, e, p)));
            a.windup = e.name == "AngryBarbarian_EV1_2" ? .5 : .55;
            a.sight = 6.;
        }
        if (e.name == "DarkPrinceHero_Walking") {
            a.charge = 0.;
            a.windup = .5;
        }
        if (a.charge > 0.) {
            // Require a second moving interval before counting a partial
            // run. One displacement alone can be a shove or a turn.
            if (prev.speed(e, p, o.tick) > 1.85)
                a.run = a.charge;
            else
                for (const auto& track : prev.tracks)
                    if (!track.projectile && track.owner == e.owner && track.id == e.entity_id && track.run > 0.)
                        a.run = std::min(a.charge, prev.run_up(e, p, o.tick));
        }
        if (e.name == "SkeletonArmy_EV1_General") arm_general(a);
        a.spectral = e.name == "SkeletonArmy_EV1_Spectral";
        a.soldier = a.spectral || e.name == "SkeletonArmy_EV1_Soldier";
        if (a.spectral) a.speed = 1.2;
        shield(a, e.shield.value_or(a.general && !e.hitpoints ? 130 : 0));
        if (e.deployment_runtime) {
            const auto& clock = *e.deployment_runtime;
            a.ready = clock.remaining_wall_ms.value_or(clock.remaining_native_ms.value_or(0)) * .001;
            if (a.spawn == Spawn::drill && clock.remaining_native_ms.value_or(0) > 0)
                a.birth = a.ready + .95;
        }
        if (a.ghost == GhostForm::royal || a.ghost == GhostForm::evolved)
            // The public SDK excludes invisible enemies but exposes no
            // invisibility bit for our own. Only infer the opening cloak.
            a.ghost_invisible = a.own && (a.ready > 0. ||
                (prev.tick >= 0 && prev.tick + 5 == o.tick && prev.age(e,o.tick) < 1.25));
        if (e.name == "DarkPrinceHero_Mount" && !e.hitpoints && prev.speed(e, p, o.tick) <= .01)
            a.ready = std::max(a.ready, 1. - prev.age(e, o.tick));
        if (e.name == "MusketeerTurret" && !e.deployment_runtime) {
            // BattleMusketeerHeroTest.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd.
            // Visible from placement, the turret deploys for 1000 ms; damage
            // taken during that time does not bring its first attack forward.
            if (prev.tick + 5 == o.tick)
                a.ready = std::max(0., .875 - prev.age(e, o.tick));
            else if (a.hp == a.full)
                a.ready = .65;
        }
        if (a.fan == Fan::firecracker || a.fan == Fan::evolved_firecracker) {
            const double since = (o.tick - prev.last_shot(o,e,p)) * .05 + .125;
            a.next = std::max(a.next,a.period-since);
        }
        // Sparky charges while moving. Range is measured to the tower edge.
        if (e.name == "ZapMachine") {
            a.windup = .5;
            // Recoil is already underway in the first sampled frame.
            const double since = (o.tick - prev.last_shot(o, e, p)) * .05 + .125;
            a.next = a.ready > 0. ? a.ready + 3. : std::max(0., a.period - since);
        }
        f.push_back(a);
    }
    if (prev.tick + 5 == o.tick && !prev.sparky_locks.empty())
        for (auto& a : f) {
            if (!a.reloading || a.ready > 0.)
                continue;
            const auto lock = std::ranges::find(prev.sparky_locks, a.entity, &History::TowerLock::shooter);
            if (lock == prev.sparky_locks.end())
                continue;
            for (int i = 0; i < int(f.size()); ++i) {
                const auto& t = f[i];
                if (!t.tower || !a.accepts(t,0.) || t.p.gap2(lock->aim) >= .01 ||
                    a.p.gap2(t.p) > std::pow(a.reach(t), 2))
                    continue;
                a.target = i;
                a.in_range = true;
                a.next = std::max(a.next, 1. - .05 * (o.tick - lock->since));
                break;
            }
        }
    for (const auto& hit : prev.recent(o)) {
        // A projectile that left the board between observations can
        // identify a princess lock until the next release. Skip overlap
        // with another active tower, and prefer a visible shot below.
        if (hit.attacker < 0) {
            for (int i = 0; i < int(f.size()); ++i) {
                const auto& b = f[i];
                if (b.tower || b.entity != hit.victim || b.own == (hit.owner == o.owner))
                    continue;
                Piece* source = nullptr;
                for (auto& a : f) {
                    if (!a.tower || a.own == b.own || !a.damage ||
                        a.p.gap2(hit.location) > std::pow(a.reach(b), 2))
                        continue;
                    if (source || a.king) {
                        source = nullptr;
                        break;
                    }
                    source = &a;
                }
                if (!source)
                    continue;
                const double age = .05 * (o.tick - hit.tick) + .125;
                const double release = source->period - age - std::sqrt(source->p.gap2(hit.location)) / 12.;
                if (release >= -.125) {
                    source->target = i;
                    source->in_range = true;
                    source->next = std::max(0., release);
                }
            }
            continue;
        }
        for (auto& a : f) {
            if (a.tower || a.own != (hit.owner == o.owner) || a.entity != hit.attacker ||
                a.p.gap2(hit.from) > .36)
                continue;
            // Approximate the impact at the midpoint of the 250 ms
            // interval. Ranged combat uses impact-to-impact timing.
            double age = .05 * (o.tick - hit.tick) + .125;
            if (age > a.period)
                continue;
            for (int i = 0; i < int(f.size()); ++i) {
                const auto& t = f[i];
                bool matches = hit.victim < 0 ? t.tower && t.p.gap2(hit.location) < .01
                                              : !t.tower && t.entity == hit.victim && a.own != t.own;
                if (!matches || a.p.gap2(t.p) > std::pow(a.reach(t) + .2, 2))
                    continue;
                a.next = a.period - age;
                if (a.missile)
                    a.next = std::max(0., a.next - std::sqrt(a.p.gap2(t.p)) / a.missile->speed);
                a.target = i;
                a.in_range = true;
                a.run = 0.;
            }
        }
    }
    track_shots(o, prev, f);
    track_missiles(o, prev, f);
    // The public SDK has no dash phase. Resume an isolated tower approach
    // only when consecutive positions distinguish the stopped wind-up or
    // the fast dash from an ordinary walk.
    if (prev.tick + 5 == o.tick)
        for (auto& a : f) {
            if (!a.bandit || a.entity < 0 || a.ready > 0. || a.next > 0.) continue;
            const auto previous = std::ranges::find_if(prev.tracks,[&](const auto& t) {
                return !t.projectile && t.id == a.entity && (t.owner == o.owner) == a.own;
            });
            if (previous == prev.tracks.end()) continue;
            const double moved = a.p.gap2(previous->p);
            const bool still = moved < .0025 && previous->still_since >= 0 &&
                               o.tick-previous->still_since >= 5;
            const bool fast = moved >= 1.3*1.3 && moved <= 2.6*2.6;
            if (!still && !fast) continue;
            bool contested = false;
            int tower = -1;
            for (int k = 0; k < int(f.size()); ++k) {
                const auto& b = f[k];
                if (!a.accepts(b,0.)) continue;
                const double d = a.p.gap2(b.p);
                if (!b.tower) {
                    contested |= d <= std::pow(a.sight+a.size+b.size,2);
                    continue;
                }
                const double minimum = still ? 3.5+a.size+b.size : a.reach(b)+.5;
                if (d < minimum*minimum || d > std::pow(6.+b.size,2)) continue;
                if (fast) {
                    const auto along = direction(previous->p,a.p), toward = direction(a.p,b.p);
                    if (along.x*toward.x + along.y*toward.y < .96) continue;
                }
                if (tower < 0 || d < a.p.gap2(f[tower].p)) tower = k;
            }
            if (contested || tower < 0) continue;
            a.target = tower;
            if (fast) {
                a.bandit_goal = bandit_goal(a,f[tower]);
                a.bandit_dashing = true;
            } else {
                a.bandit_windup = std::max(.05,.9-.05*(o.tick-previous->still_since));
            }
        }
    // A moving unit can already be pursuing someone other than the
    // nearest target. Infer a bearing only on consecutive observations.
    if (prev.tick + 5 == o.tick) {
        for (auto& a : f) {
            if (a.building || a.target >= 0 || a.entity < 0 || a.speed <= 0. || a.ready > 0.)
                continue;
            for (const auto& t : prev.tracks) {
                if (t.id != a.entity || t.projectile || (t.owner == o.owner) != a.own)
                    continue;
                const double travel = std::sqrt(t.p.gap2(a.p));
                if (travel < .125 || travel > std::max(.5, .65 * a.speed))
                    break;
                double score = 0.;
                for (int i = 0; i < int(f.size()); ++i) {
                    const auto& b = f[i];
                    if (!a.accepts(b, 0.) || (a.bridges_only() && (a.p.y - 16.) * (b.p.y - 16.) < 0.))
                        continue;
                    const auto d = std::sqrt(a.p.gap2(b.p));
                    if (d > a.sight + a.size + b.size || d <= a.blind || d < .01)
                        continue;
                    const double cosine = ((b.p.x - a.p.x) * (a.p.x - t.p.x) +
                                           (b.p.y - a.p.y) * (a.p.y - t.p.y)) / (d * travel);
                    const double match = .055 - (1. - cosine) - .004 * d;
                    // An entity first seen now can draw aggro normally,
                    // but it cannot explain the preceding motion.
                    if (match <= score)
                        continue;
                    if (!b.tower && std::ranges::find(prev.visible_targets, b.entity) == prev.visible_targets.end())
                        continue;
                    score = match;
                    a.pursuit = i;
                }
                break;
            }
        }
    }

    if (std::ranges::any_of(f, &Piece::general)) {
        for (auto& u : f) {
            if (!u.soldier) continue;
            for (int i = 0; i < int(f.size()); ++i) {
                if (!f[i].general || f[i].own != u.own) continue;
                if (u.commander >= 0) { u.commander = -1; break; }
                u.commander = i;
            }
        }
    }
    arrivals(o, prev, f);
    observe_barrages(f,o,prev);
    for (const auto& e : o.entities) {
        if (!e.position) continue;
        const bool own = e.owner == o.owner;
        const Point p{(*e.position)[0] * .001,o.own_y((*e.position)[1]) * .001};
        if (e.entity_kind == "area" &&
            (e.name == "FirecrackerFireworksBig_EV1" || e.name == "FirecrackerFireworksSmall_EV1")) {
            const bool big = e.name == "FirecrackerFireworksBig_EV1";
            f.fireworks.push_back({p,-prev.age(e,o.tick),big ? 2.5 : 1.2,big ? 3. : 2.5,own});
            continue;
        }
        if (e.entity_kind == "projectile" && e.name == "PhoenixFireball") {
            const auto aim = e.visible_aim.value_or(*e.position);
            phoenix_fireball(f,{aim[0]*.001,o.own_y(aim[1])*.001},own,.05);
            continue;
        }
        if (e.entity_kind != "projectile" || !e.visible_aim) continue;
        const Point aim{(*e.visible_aim)[0] * .001,o.own_y((*e.visible_aim)[1]) * .001};
        if (e.name == "FirecrackerProjectile" || e.name == "FirecrackerProjectile_EV1") {
            f.rockets.push_back({aim,direction(p,aim),std::sqrt(p.gap2(aim))/10.,
                                 double(Firecracker.stats.ranked_damage.value_or(102)),own,
                                 e.name == "FirecrackerProjectile_EV1"});
        } else if (e.name == "HunterProjectile" || e.name == "Hunter_EV1_shotgun_projectile") {
            f.rays.push_back({p,aim,0.,double(Hunter.stats.ranked_damage.value_or(134)),own,true,false,false});
        } else if (e.name == "FirecrackerExplosion" || e.name == "FirecrackerExplosion_EV1") {
            Field::Ray ray{p,aim,0.,double(Firecracker.stats.ranked_damage.value_or(102)),own,false,false,
                           e.name == "FirecrackerExplosion_EV1"};
            // A spark cannot hit a body a second time while it exits that body's collision radius.
            for (int k = 0; k < int(f.size()); ++k)
                if (f[k].own != own && overlaps(p,.4,f[k])) ray.struck.push_back(k);
            f.rays.push_back(std::move(ray));
        }
    }
    return f;
}

// ReferenceValidator.pendingDamageRule @ 81c05ce. Estimate only
// homing shots with a known victim, and only for fresh acquisitions.
// A firing tower can retain its existing lock until the victim dies.
inline bool incoming_lethal(const Field& f, int target, double now) {
    const auto& b = f[target];
    if (b.shield > 0. || b.dash_immune(now)) return false;
    double pending = 0.;
    for (const auto& shot : f) {
        if (shot.destination != target) continue;
        if (shot.flight > now + .600001 ||
            (b.bandit_windup >= 0. && b.bandit_windup <= shot.flight)) return false;
        pending += shot.impact();
    }
    return pending >= b.hp;
}

// RemovalNotice.retargetLoad @ 81c05ce. If a lethal arrow
// preserved the old lock, the tower can look again immediately.
// Otherwise one 200 ms forecast step approximates the five-tick wait.
inline void tower_visit(Piece& a, const Field& f, double now) {
    if (a.target < 0 || !a.in_range) {
        a.kept = false;
        return;
    }
    if (f[a.target].hp > 0.) {
        a.kept = incoming_lethal(f,a.target,now);
        return;
    }
    if (!a.kept && a.next > now)
        a.ready = std::max(a.ready,now+.2);
    a.target = -1;
    a.kept = false;
}

// Keep an acquired target through its attack. Walking units can still
// be drawn to a closer defender or a newly arrived building.
inline int choose(Piece& a, const Field& f, double now) {
    if (a.taunted && now < .2*f.activation.start + 4.) {
        const auto& hero = f[f.activation.source];
        if (hero.hp > 0. && (!a.building || a.p.gap2(hero.p) <= std::pow(a.reach(hero), 2)))
            return f.activation.source;
    }
    if (a.target >= 0) {
        const auto& b = f[a.target];
        // A projectile attacker already firing has extra tracking range.
        // A walking unit can instead be pulled away by a nearer target.
        const double margin = a.speed <= 0. ? 0. : a.missile && a.in_range ? .5 : .025;
        const double d = a.p.gap2(b.p), r = a.reach(b) + margin;
        if (a.accepts(b, now) &&
            (a.landing >= 0. || (d <= r*r && d >= a.blind*a.blind) ||
             (a.bandit_windup >= 0. && d <= (7.+b.size)*(7.+b.size))))
            return a.target;
        a.landing = -1.;
    }
    int best = -1;
    double distance = 1e6;
    for (int i = 0; i < int(f.size()); ++i) {
        auto& b = f[i];
        if (!a.accepts(b, now))
            continue;
        double d = a.p.gap2(b.p), r = a.reach(b);
        // Only crown towers are fallback targets beyond sight. Local
        // target selection includes both collision radii (CRForge
        // CandidateSelector.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd).
        const double sight = a.sight + a.size + b.size;
        if ((d > r * r && (!a.speed || (!b.tower && d > sight * sight))) || d < a.blind * a.blind)
            continue;
        if (a.bridges_only() && (a.p.y - 16.) * (b.p.y - 16.) < 0 && (a.p.x - 9.) * (b.p.x - 9.) < 0)
            d += 18.;
        // Compare center distances. For the first second a clear
        // approach vector breaks close calls, but a nearer lure
        // can still pull a moving unit off its predicted route.
        d = std::sqrt(d);
        if (i == a.pursuit && now < 1.)
            d -= 1.;
        if (d < distance) {
            if ((a.tower || a.missile) && incoming_lethal(f,i,now)) continue;
            distance = d;
            best = i;
        }
    }
    return best;
}

// CRForge 81c05ce ReferenceSetter and RemovalNotice. A unit already
// attacking can transfer its clock to a new target in reach. A charged
// shot or ramping beam has separate reload or sequence state.
inline void retarget(Piece& a, const Field& f, int next) {
    if (next == a.target) return;
    a.launch = -1.;
    a.bandit_windup = -1.;
    a.in_range = a.in_range && next >= 0 && !a.beam && !a.reloading &&
                 a.p.gap2(f[next].p) <= std::pow(a.reach(f[next]), 2);
    a.strikes = 0;
    a.target = next;
}

struct Result {
    Point objective{};
    double priority = 0., progress[2]{};
    double follow = 0.;
    Point approach{};
    double exposed = 0.;
    double loss[2]{}, first[2]{99., 99.}, survivors[2]{}, pressure[2]{};
    int destroyed[2]{};
    double live[2]{1e4, 1e4};
    double low[2]{1e4, 1e4}, nearest[2]{1e4, 1e4};
    int won = 0;
    double end = 0., crown_swing = 0.;
    bool woke[2]{};
    double king_cover = 0.;
    double early[2]{};
    double early_material = 0.;
    struct Reward { double time, amount; bool own; };
    std::vector<Reward> rewards;
    double unclaimed = 0.;

    double elixir_earned(bool own, double by = 1e6) const {
        double total = 0.;
        for (const auto& reward : rewards)
            if (reward.own == own && reward.time <= by + 1.e-6)
                total += reward.amount;
        return total;
    }
};

inline void deploy(Field& f, const Card& card, const Stats& s, Point p, double cost, bool own, double start) {
    const auto id = card.id;
    if (id == GoblinBarrel.id) {
        Point origin{9., own ? 3. : 29.};
        // MirroredExtraSpell reflects the second landing across the arena.
        const double at = start + 1. + std::sqrt(origin.gap2(p)) / 8.;
        barrel(f,p,own,at);
        if (&s == find_stats(id,1))
            barrel(f,{18.-p.x,p.y},own,at,true);
        return;
    }
    if (id == Graveyard.id)
        return grave(f, p, own, -1. - start);
    if (id == GoblinDrill.id) {
        // Underground travel has no targetable body. Use the observed
        // building as soon as it appears, including evolved resurfacings.
        const double hp = GoblinDrill.stats.ranked_hitpoints.value_or(2098);
        auto a = body(&GoblinDrill.stats, p, hp, hp, cost, own, true);
        // CRForge 81c05ce30c02180c3a03234ce6f77a3ea40e15cd, Displacement.java,
        // CharacterSpawns.java and HitPoints.java. Straight travel ignores
        // detours. The final movement budget reaches the deployment point.
        const Point king{9., own ? 3. : 29.};
        const double ticks = std::max(0., std::ceil(std::sqrt(king.gap2(p)) / .3) - 1.);
        a.arrival = start + 1. + .05 * ticks;
        a.ready = a.arrival + 1.;
        a.hp -= std::floor(hp / 200.);
        production(a, 0., s.unit == "GoblinDrill_EV1_Dig");
        f.push_back(a);
        return;
    }
    const Stats& stats = s;
    if (id == Cannon.id && s.unit == "Cannon_EV1")
        cannon_barrage(f,p.y,own,start+1.);
    const bool army = s.unit == "SkeletonArmy_EV1_Soldier";
    const int commander = int(f.size());
    if (army) {
        auto leader = body(&Skeletons.stats,{p.x,p.y+(own ? -1. : 1.)},130.,130.,.2,own,false);
        arm_general(leader);
        shield(leader,130.);
        leader.arrival = start+1.;
        leader.ready = start+2.;
        f.push_back(leader);
    }
    const bool gang = id == GoblinGang.id, rascals = id == Rascals.id;
    const int count = gang ? 6 : rascals ? 3 : std::clamp(stats.count.value_or(1), 1, 15);
    const double hp = stats.ranked_hitpoints.value_or(400);
    for (int i = 0; i < count; ++i) {
        Point q = p;
        // CardPlacement, Formation.offset and InitialDelay @ 81c05ce.
        // The first member of a pair is on the inside. Wide rows
        // start at the outside edge, with recruits staggered in depth.
        const double inner = p.x < 9. ? 1. : -1.;
        double stagger = 0.;
        if (id == RoyalHogs.id || id == RoyalRecruits.id) {
            const double width = id == RoyalHogs.id ? 3.5 : 14.;
            q.x += inner * width * (double(i)/(count-1) - .5);
            if (id == RoyalRecruits.id)
                q.y += (i % 2 ? -.25 : .25) * (own ? 1. : -1.);
            stagger = .1 * i;
        } else if (count == 2) {
            const double radius = id == SkeletonDragons.id ? 1.5 : id == Wallbreakers.id ? .75 :
                                  id == AngryBarbarians.id ? .7 : .5;
            q.x += inner * (i ? -radius : radius);
            stagger = .1 * i;
        } else if (count == 3 && !rascals) {
            // A triangle points up the lane. Its first unit appears
            // on the centre line and the two others trail its flanks.
            const double spread = id == MiniSparkys.id ? 1. :
                id == SkeletonWarriors.id || id == SpearGoblins.id ? .8 : .5;
            q.x += (i == 0 ? 0. : i == 1 ? -inner : inner) * spread;
            q.y += (own ? 1. : -1.) * spread * (i == 0 ? 1.154 : -.577);
            if (id != Skeletons.id) stagger = .1 * i;
        } else if (!gang && count >= 4 && count <= 6) {
            // Formation.offset uses an integer half-angle and an
            // additional 45 degree rotation for the bat formation.
            constexpr double radians = 3.141592653589793 / 180.;
            const int turn = count == 4 ? 45 : count == 5 ? 180 : 0;
            const double angle = radians * (360*i/count + turn + (id == Bats.id ? 45 : 0));
            const double spacing = id == Bats.id ? .75 : count == 6 ? .6 : .7;
            const double spread = spacing * .577 / std::sin(radians * (90/count));
            q.x -= inner * spread * std::sin(angle);
            q.y -= (own ? 1. : -1.) * spread * std::cos(angle);
            stagger = (id == Goblins.id ? .2 : .1) * i;
        } else if (count > 1) {
            q.x += (i % 3 - std::min(2, count - 1) * .5) * .75;
            q.y += (i / 3) * .65 * (own ? -1 : 1);
        }
        q.x = std::clamp(q.x,.25,17.75);
        q.y = std::clamp(q.y,.25,31.75);
        auto a = body(&stats, q, hp, hp, cost / count, own, card.kind == Kind::building);
        if (army) a.commander = commander;
        if (gang && i >= 3)
            a = body(&SpearGoblins.stats, q, 212., 212., cost / count, own, false);
        if (rascals && i > 0) {
            q = {p.x + (i == 1 ? -.7 : .7), p.y + (own ? -1. : 1.)};
            a = body(nullptr, q, 417., 417., 1., own, false);
            secondary(a, "RascalGirl");
        }
        if (rascals && !i) {
            a.p = p;
            a.worth = 3.;
        }
        if (stats.unit.starts_with("AngryBarbarian_EV1")) {
            a.spear = 0.;
            a.windup = i ? .5 : .55;
            a.sight = 6.;
        }
        if (a.shield_blast) shield(a,282.);
        if (id == DarkPrince.id || id == RoyalRecruits.id)
            shield(a, 384.);
        if (id == SkeletonWarriors.id)
            shield(a, 409.);
        a.arrival = start + 1. + stagger;
        if (a.building) spawner(a,stats.unit,0.);
        if (a.healer)
            f.healing.push_back({a.p, a.arrival, own, 80, int(f.size())});
        a.ready = a.arrival + ((id == Xbow.id || id == Mortar.id) ? 3.5 : id == Golem.id ? 3. : 1.);
        if (id == Miner.id)
            a.ready = a.arrival = start + 2.4;
        if (id == ZapMachine.id)
            a.next = a.ready + 3.;
        f.push_back(a);
    }
}

// A cast is aimed before the order is executed. Record the positions
// at the start of each potential impact interval on the no-order line.
struct Trajectory {
    struct Target {
        Point p;
        double hp, worth;
        bool air, tower, king;
        bool building = false;
    };
    std::array<std::vector<Target>, 26> samples;
    std::array<std::array<double,2>,26> front{};
    void record(const Field& field, int step, double now) {
        if (step < 5 || step >= int(samples.size())) return;
        auto& points = samples[step];
        for (const auto& a : field) {
            if (a.hp <= 0. || a.arrival > now) continue;
            if (!a.own)
                points.push_back({a.p, a.hp, a.worth, a.air, a.tower, a.king && !a.damage, a.building});
            else if (!a.building && a.hp >= 250. && a.damage > 0.) {
                auto& y = front[step][a.p.x >= 9.];
                y = std::max(y,a.p.y);
            }
        }
    }

    static int frame(double when) {
        return std::clamp(int(std::ceil(5. * when - 1.e-6)) - 1, 5, 25);
    }
    const auto& at(double when) const { return samples[frame(when)]; }
    bool blocking(Point p, double when) const {
        const double y = front[frame(when)][p.x >= 9.];
        return y >= 15. && p.y >= 16. && std::abs(y-p.y) <= 5.;
    }
};

// Damage and movement use the same pre-step snapshot. Time is quantized
// only when an event is applied, never added to every attack interval.
// CRForge ChainProjectileAttack uses the last two targets as its
// exclusion list, then retries with just the previous one excluded.
// From hit four on the slower projectile cannot strike a crown tower.
struct DragonChain {
    int source, last;
    double impact, end;
    int older = -1, hits = 1;

    bool launch(const Field& f, const std::vector<double>& damage) {
        const auto& a = f[source];
        if (a.hp <= 0. || impact >= end) return false;
        int target = -1;
        double range = 16.;
        for (int k = 0; k < int(f.size()); ++k) {
            const auto& b = f[k];
            if (k == last || (hits >= 3 && b.tower) || !a.accepts(b,impact,true) ||
                b.hp <= damage[k]) continue;
            const double gap = f[last].p.gap2(b.p);
            if (gap > 16.) continue;
            if (target < 0 || (target == older && k != older) ||
                (k != older && gap < range)) {
                target = k;
                range = gap;
            }
        }
        if (target < 0) return false;
        older = last;
        last = target;
        ++hits;
        const double speed = hits <= 3 ? 2. : .4;
        impact += .05 * std::max(1.,std::ceil(std::sqrt(range)/speed));
        return true;
    }
};

inline Result project(Field f, const cr::Observation& o, int steps, Cast cast = {}, Trajectory* trace = nullptr) {
    constexpr double dt = .2;
    Result out;
    if (cast.card)
        f.committed.push_back(cast);
    // The rolling barrel leaves a troop at the end of the path. A
    // barrel already seen uses the same clock as a proposed cast.
    // Once it lands, the visible Barbarian takes over.
    for (const auto& spell : f.committed) {
        if (spell.card->id != BarbLog.id || spell.start <= -2.75)
            continue;
        Point landing = spell.p;
        landing.y = std::clamp(landing.y + (spell.own ? 4.5 : -4.5), .5, 31.5);
        double hp = Barbarians.stats.ranked_hitpoints.value_or(1145);
        auto unit = body(&Barbarians.stats, landing, hp, hp, 1., spell.own, false);
        unit.arrival = spell.start + 2.75;
        unit.ready = unit.arrival + 1.;
        f.push_back(unit);
    }
    bool has_rage = std::ranges::any_of(f.committed, [](const auto& c) { return c.card->id == Rage.id; });
    bool sudden = o.phase == "overtime";
    const double left = .001 * o.remaining_ms.value_or(180000);
    int lead = 0;
    for (const auto& p : o.players)
        lead += p.owner == o.owner ? p.crowns : -p.crowns;
    const int initial_lead = lead;
    for (const auto& a : f)
        if (a.tower)
            out.low[a.own] = std::min(out.low[a.own], a.hp);
    // A target already in range may be in the middle of an attack
    // cycle. With no visible projectile, use the midpoint of the time
    // left after removing flight from the cycle.
    for (auto& tower : f) {
        if (!tower.tower || !tower.damage || tower.destination >= 0 || tower.in_range)
            continue;
        const int target = choose(tower, f, 0.);
        if (target < 0)
            continue;
        tower.target = target;
        tower.in_range = true;
        double flight = std::sqrt(tower.p.gap2(f[target].p)) / (tower.king ? 20. : 12.);
        tower.next = tower.first_release >= 0. ? tower.first_release
                                               : .5 * std::max(0., tower.period - flight);
    }
    // A skill can add one body at delivery, before combat on that step.
    for (auto& salvo : f.barrages)
        combat::rank_small(salvo.bombs.begin(),salvo.bombs.end(),
                           [](const auto& a, const auto& b) { return a.at < b.at; });
    const auto capacity = f.size() + (f.activation.source >= 0 ? 1 : 0);
    std::vector<double> damage(capacity);
    std::vector<Point> pos(capacity);
    std::vector<unsigned> connected(capacity);
    std::vector<unsigned char> stun(capacity), snare(capacity), cold(capacity);
    std::vector<GhostEcho> echoes;
    std::vector<DragonChain> chains;
    for (int step = 0; step < steps; ++step) {
        const double now = step * dt, until = now + dt;
        if (f.activation.source >= 0)
            deliver(f, step);
        if (trace) trace->record(f,step,now);
        if (f.size() > damage.size()) {
            damage.resize(f.size());
            connected.resize(f.size());
            stun.resize(f.size());
            snare.resize(f.size());
            cold.resize(f.size());
            pos.resize(f.size());
        }
        const auto& skill = f.activation;
        const int age = step - skill.start;
        std::fill(damage.begin(), damage.end(), 0.);
        std::fill(stun.begin(), stun.end(), 0);
        std::fill(cold.begin(), cold.end(), 0);
        std::fill(snare.begin(), snare.end(), 0);
        // Only the shield-breaking hit loses its excess damage. Subsequent
        // strikes in this interval can still reach the body.
        auto strike = [&](int target, double amount) {
            if (f[target].dash_immune(now)) return;
            if (target == skill.source && skill.kind == Power::whirl && skill.start >= 0 && age < 18)
                amount *= .85;
            double armor = f[target].shield - damage[target];
            damage[target] += armor > 0. ? std::min(armor, amount) : amount;
        };
        for (int i = 0; i < int(f.size()); ++i) {
            Piece& a = f[i];
            pos[i] = a.p;
            if (a.rage_leash && now >= a.arrival && a.hp > 0.) {
                for (const auto& zone : f.committed) {
                    const double start = zone.start + 1.5;
                    if (zone.card->id != Rage.id || zone.own != a.own || now < start ||
                        now >= start + zone.rage_duration || a.p.gap2(zone.p) > 12.25)
                        continue;
                    const double end = std::min(now + 1., start + zone.rage_duration);
                    a.rage_leash = std::max(a.rage_leash,end);
                }
                if (now >= std::min(a.rage_leash,a.arrival + 5.5))
                    a.hp = 0.;
            }
            if (i == skill.child && skill.kind == Power::dismount && age == 3 && a.hp > 0.) {
                for (int k = 0; k < int(f.size()); ++k) {
                    auto& b = f[k];
                    if (!b.own && !b.air && !b.tower && b.hp > 0. && b.arrival <= now && a.p.gap2(b.p) <= 9.)
                        strike(k, 491.);
                }
            }
            if (a.spawn == Spawn::drill && a.ready > a.arrival && a.arrival > now + 1.e-6 &&
                a.arrival <= until + 1.e-6 && a.hp > 0.)
                for (int k = 0; k < int(f.size()); ++k) {
                    const auto& u = f[k];
                    if (u.own == a.own || u.air || u.hp <= 0. || u.arrival > until)
                        continue;
                    if (overlaps(a.p,2.,u))
                        strike(k, u.tower ? 32. : 135.);
                }
            if (a.tower) tower_visit(a,f,now);
            if (a.destination >= 0 && until >= a.flight) {
                const auto& victim = f[a.destination];
                if (victim.hp > 0.) {
                    strike(a.destination, a.impact());
                    if (a.frost)
                        cold[a.destination] = 1;
                    if (a.splash)
                        for (int k = 0; k < int(f.size()); ++k) {
                            if (k == a.destination || !a.accepts(f[k], now, true) || victim.p.gap2(f[k].p) >= 2.25)
                                continue;
                            strike(k, a.damage);
                            if (a.frost)
                                cold[k] = 1;
                        }
                }
                a.destination = -1;
            }
            if (a.hp > 0. && (a.recoil.x || a.recoil.y)) {
                pos[i] = {a.p.x + a.recoil.x,a.p.y + a.recoil.y};
                a.recoil = {};
                continue;
            }
            if (a.hp <= 0 || now < a.ready || (!a.damage && !a.speed)) {
                if (a.ghost == GhostForm::summon && now >= a.arrival && now < a.ready)
                    a.ghost_idle += dt;
                continue;
            }
            if (i == skill.source && skill.kind == Power::whirl && skill.start >= 0 && age < 18) {
                // Integrate 250 ms pulses on the forecast's 200 ms clock.
                int pulses = std::min(14, (age + 1) * 4 / 5) - age * 4 / 5;
                double nearest = 30.25;
                int chase = -1;
                for (int k = 0; k < int(f.size()); ++k) {
                    const auto& b = f[k];
                    if (b.own || b.air || b.hp <= 0. || b.arrival > now)
                        continue;
                    double d = a.p.gap2(b.p);
                    if (!b.building && d < nearest) {
                        nearest = d;
                        chase = k;
                    }
                    if (pulses && d <= (b.tower ? 16. : 8.41))
                        strike(k, b.tower ? 78. : 155.);
                }
                if (chase >= 0 && nearest > 1.) {
                    double v = std::min(1., dt * 3. / std::sqrt(nearest));
                    pos[i] = {a.p.x + v * (f[chase].p.x - a.p.x), a.p.y + v * (f[chase].p.y - a.p.y)};
                }
                a.next = until + .25;
                continue;
            }
            // Mounted attackers share position and health with the carrier.
            if ((a.rider || a.spawn == Spawn::spears) && now >= a.passenger_ready) {
                int pick = -1;
                double nearest = a.rider ? 34.81 : 29.16;
                for (int k = 0; k < int(f.size()); ++k) {
                    const Piece& b = f[k];
                    if (a.own == b.own || b.hp <= 0. || now < b.arrival || (a.rider && b.building))
                        continue;
                    double distance = a.p.gap2(b.p);
                    if (b.tower)
                        distance *= .68;
                    if (distance < nearest) {
                        nearest = distance;
                        pick = k;
                    }
                }
                if (pick >= 0) {
                    strike(pick, a.rider ? 167. : 260.);
                    a.passenger_ready = now + (a.rider ? 1.1 : 1.6);
                    if (a.rider)
                        snare[pick] = 1;
                }
            }
            bool haste = false;
            if (has_rage && !a.building && !a.rage_leash)
                for (const auto& zone : f.committed)
                    if (zone.card->id == Rage.id && zone.own == a.own && now >= zone.start + 1.5 &&
                        now < zone.start + 1.5 + zone.rage_duration && a.p.gap2(zone.p) <= 9.) {
                        haste = true;
                        break;
                    }
            // The thrower crosses the short-lived trail a moment
            // after release. The effect on other allies is uncertain.
            if (a.spear > now + 2.5 && a.spear <= now + 4.5)
                haste = true;
            if (haste && a.next > now)
                a.next -= dt * .3;
            if (a.chilled > now && a.next > now)
                a.next += dt * .3;
            if (a.across.y) {
                const double bank = a.across.y > 0. ? 17.25 : 14.75;
                if ((bank-a.p.y)*a.across.y > 1.e-6) {
                    pos[i] = river_step(a.p,a.across,dt);
                    a.in_range = false;
                    continue;
                }
                a.across = {};
            }
            const int j = a.bandit_dashing ? a.target : choose(a, f, now);
            if (!a.bandit_dashing)
                retarget(a, f, j);
            if (a.bandit) {
                int hit = -1;
                if (bandit_step(a,f,j,now,until,pos[i],hit)) {
                    if (hit >= 0) strike(hit,621.);
                    continue;
                }
            }
            if (j < 0) {
                if (a.tower) a.in_range = false;
                if (a.ghost != GhostForm::none && !a.ghost_invisible)
                    a.ghost_idle += dt;
                continue;
            }
            const Piece& b = f[j];
            const double d2 = a.p.gap2(b.p), reach = a.reach(b);
            if (a.ghost != GhostForm::none && !a.ghost_invisible)
                a.ghost_idle = d2 <= reach * reach ? 0. : a.ghost_idle + dt;
            // The two evolved barbarians each carry one ranged attack.
            // After releasing it they close to melee while it is in flight.
            if (a.spear >= 0. && a.spear <= now) {
                const auto gap = std::sqrt(d2) - a.size - b.size;
                if (gap >= 3. && gap <= 4.5) {
                    if (a.launch < 0.)
                        a.launch = std::max(a.next, now + .4);
                    if (a.launch <= now + .1 + 1e-6) {
                        a.destination = j;
                        a.flight = now + std::sqrt(d2) / 12.;
                        a.spear = now + 5.;
                        a.launch = -1.;
                        a.in_range = false;
                    }
                    continue;
                }
                a.launch = -1.;
            }
            bool charged = a.charge > 0 && a.run >= a.charge;
            bool jump = false;
            if (d2 > reach * reach || a.landing >= 0.) {
                double d = std::sqrt(d2);
                if (a.jump && a.landing < 0 && now >= a.next && d >= 3.5 &&
                    d <= a.jump + (b.tower ? 1.5 : .4))
                    a.landing = now + (a.jump == 6. ? .8 + .1 * d : 1.6);
                if (a.landing >= 0.) {
                    if (a.landing > now + .1)
                        continue;
                    a.landing = -1.;
                    jump = true;
                    double fraction = std::max(0., 1. - reach / std::max(.01, d));
                    pos[i] = {a.p.x + (b.p.x - a.p.x) * fraction, a.p.y + (b.p.y - a.p.y) * fraction};
                } else {
                    a.in_range = false;
                    Point goal = b.p;
                    if (jump_to_tower(a,b)) {
                        const bool forward = a.p.y < 16.;
                        const double near = forward ? 14.75 : 17.25;
                        const double far = 32. - near;
                        const double center = a.p.x < 9. ? 3.5 : 14.5;
                        const double bridge_y = forward ? 16.7 : 15.3;
                        const double slope = (center-a.p.x)/(bridge_y-a.p.y);
                        if ((near-a.p.y)*(far-near) > 1.e-6) {
                            goal = {a.p.x+slope*(near-a.p.y),near};
                            d = std::sqrt(a.p.gap2(goal));
                        } else {
                            // Keep the existing bridge approach bearing at the
                            // river center. Extending the line to the crown
                            // directly from shore overstates wide landings.
                            const double turn_y = forward ? std::max(a.p.y,15.35) : std::min(a.p.y,16.65);
                            const double turn_x = a.p.x+slope*(turn_y-a.p.y);
                            const double mid_x = turn_x+(b.p.x-turn_x)*(16.-turn_y)/(b.p.y-turn_y);
                            const double land_x = a.p.x+(mid_x-a.p.x)*(far-a.p.y)/(16.-a.p.y);
                            const Point touchdown{std::clamp(land_x,.25,17.75),far};
                            a.across = offset({},direction(a.p,touchdown),3.2);
                            pos[i] = river_step(a.p,a.across,dt);
                            continue;
                        }
                    } else if (a.bridges_only() && (a.p.y - 16.) * (goal.y - 16.) < 0. &&
                               std::abs(a.p.y - 16.) > .65) {
                        goal = {a.p.x < 9 ? 3.5 : 14.5, a.p.y < 16 ? 16.7 : 15.3};
                        d = std::sqrt(a.p.gap2(goal));
                    }
                    double move = std::min(d, dt * a.speed * (charged ? 2. : 1.) * (haste ? 1.3 : 1.) *
                                                  (a.slowed > now    ? .4
                                                   : a.chilled > now ? .7
                                                                     : 1.));
                    double v = move / std::max(.01, d);
                    pos[i] = {a.p.x + (goal.x - a.p.x) * v, a.p.y + (goal.y - a.p.y) * v};
                    a.run += move;
                    continue;
                }
            }
            if (!a.in_range && !jump && !charged)
                a.next = std::max(a.next, now + (a.windup >= 0. ? a.windup : std::min(.5, a.period * .4)));
            a.in_range = true;
            if (a.next > now + .1 + 1e-6 && !jump)
                continue;
            a.next = std::max(now - .1, a.next) + a.period;
            double hit = a.damage * (jump || charged ? 2. : 1.);
            if (a.beam) {
                constexpr double beam[][3] = {{}, {57, 192, 674}, {69, 253, 1353}, {69, 327, 654}};
                hit = beam[a.beam][std::min(2, a.strikes++ / 5)];
            }
            if (a.reloading && d2 > .01) {
                double recoil = .7 / std::sqrt(d2);
                pos[i].x += (a.p.x - b.p.x) * recoil;
                pos[i].y += (a.p.y - b.p.y) * recoil;
            }
            if (a.fan != Fan::none) {
                fan_attack(f,a,b,now);
                if (a.fan != Fan::hunter) {
                    const auto away = direction(b.p,a.p);
                    // Approximate the engine's decelerating one-tile attack pushback over two steps.
                    pos[i] = offset(a.p,away,.75);
                    a.recoil = offset({},away,.25);
                }
                continue;
            }
            const double start_radius = a.reloading ? 1.2 : a.missile ? a.missile->launch_radius : 0.;
            if (a.missile && d2 > std::pow(dt * a.missile->speed + start_radius, 2)) {
                a.destination = j;
                a.flight = now + (std::sqrt(d2) - start_radius) / a.missile->speed;
                a.next = std::max(a.flight, a.next);
                continue;
            }
            if (a.tower) {
                // If a target walks away the shot is still in flight.
                a.destination = j;
                a.flight = now + std::sqrt(d2) / (a.king ? 20. : 12.);
                continue;
            }
            if (b.reflect && d2 <= 6.25) {
                strike(i, 306.);
                stun[i] = 1;
            }
            if (a.frost || a.ice)
                cold[j] = std::max<int>(cold[j], a.ice ? 2 : 1);
            if (a.rage_leash && b.tower) hit = std::ceil(hit * .5);
            strike(j, hit * (a.miner && b.tower ? .2 : 1.));
            if (a.ghost != GhostForm::none && a.ghost_invisible) {
                a.ghost_hit = true;
                if (a.ghost == GhostForm::evolved) {
                    echoes.push_back({a.p,b.p,j,a.own});
                    f.blasts.push_back({b.p,until+.25,130.,a.own,1.,true});
                }
            }
            if (a.zap) {
                stun[j] = 1;
                if (a.chain < 0) {
                    DragonChain arc{i,j,now,a.next};
                    if (arc.launch(f,damage)) chains.push_back(arc);
                } else if (a.chain) {
                    std::array<int, 9> arc{j};
                    for (int n = 1; n < a.chain; ++n) {
                        int next = -1;
                        double distance = a.chain == 3 ? 16. : 9.;
                        for (int t = 0; t < int(f.size()); ++t) {
                            if (!a.accepts(f[t], now) ||
                                std::find(arc.begin(), arc.begin() + n, t) != arc.begin() + n)
                                continue;
                            double d = f[t].p.gap2(f[arc[n - 1]].p);
                            if (d <= distance) {
                                distance = d;
                                next = t;
                            }
                        }
                        if (next < 0)
                            break;
                        arc[n] = next;
                        strike(next, hit);
                        stun[next] = 1;
                    }
                }
                if (a.split) {
                    int other = j;
                    double nearest = 1e6;
                    for (int k = 0; k < int(f.size()); ++k) {
                        if (k == j || !a.accepts(f[k], now))
                            continue;
                        double distance = a.p.gap2(f[k].p);
                        if (distance <= std::pow(a.reach(f[k]), 2) && distance < nearest) {
                            nearest = distance;
                            other = k;
                        }
                    }
                    strike(other, hit);
                    stun[other] = 1;
                }
            }
            a.run = 0.;
            if (a.healer)
                f.healing.push_back({a.p, now, a.own, 40});
            if (a.heals)
                f.committed.push_back({&Heal, b.p, now + .25, a.own});
            if (a.burst)
                damage[i] += a.hp;
            if (a.line > 0. && d2 > .01) {
                const double dx = (b.p.x - a.p.x) / std::sqrt(d2), dy = (b.p.y - a.p.y) / std::sqrt(d2);
                for (int k = 0; k < int(f.size()); ++k) {
                    if (k == j || !a.accepts(f[k], now, true))
                        continue;
                    double x = f[k].p.x - a.p.x, y = f[k].p.y - a.p.y;
                    double along = x * dx + y * dy;
                    double pad = f[k].tower ? 1.25 : .4;
                    if (along >= 0. && along <= a.line + pad &&
                        std::abs(y * dx - x * dy) < (a.line == 7. ? 1. : .25) + pad)
                        strike(k, hit);
                }
            } else if (a.splash)
                for (int k = 0; k < int(f.size()); ++k)
                    if (k != j && a.accepts(f[k], now, true) &&
                        (a.ghost == GhostForm::none ? b.p.gap2(f[k].p) < 2.25 : overlaps(b.p,1.,f[k]))) {
                        strike(k, hit);
                        if (a.frost || a.ice)
                            cold[k] = std::max<int>(cold[k], a.ice ? 2 : 1);
                    }
        }
        for (auto& arc : chains) {
            while (arc.impact <= until + 1.e-6) {
                const int k = arc.last;
                const auto& dragon = f[arc.source];
                if (f[k].hp > 0.) {
                    strike(k,arc.hits <= 3 ? dragon.damage : dragon.damage / 3.);
                    if (arc.hits <= 3) stun[k] = 1;
                }
                if (!arc.launch(f,damage)) {
                    arc.source = -1;
                    break;
                }
            }
        }
        std::erase_if(chains,[](const DragonChain& arc) { return arc.source < 0; });
        if (!f.rays.empty() || !f.rockets.empty() || !f.fireworks.empty())
            fan_contacts(f,now,until,damage,strike);
        for (auto& zone : f.healing)
            zone.apply(f,now,until);
        for (size_t index = 0; index < std::min<size_t>(f.committed.size(), 32); ++index) {
            const auto& cast = f.committed[index];
            const unsigned bit = 1u << index;
            const double direction = cast.own ? 1. : -1.;
            const auto id = cast.card->id;
            const auto& s = cast.card->stats;
            // Four quarter-second heals. Sample the circle on each
            // pulse, without reviving fallen troops or restoring shields.
            if (id == Heal.id) {
                int pulse = int(std::floor(4. * (until - cast.start) + 1e-6));
                if (pulse > 0 && pulse <= 4 && now + 1e-6 < cast.start + .25 * pulse)
                    for (auto& u : f)
                        if (u.own == cast.own && !u.building && u.hp > 0. && u.arrival <= now &&
                            u.p.gap2(cast.p) <= 6.25)
                            u.hp = std::min(u.full - u.lost_shield, u.hp + 160.);
                continue;
            }
            if (id == Rage.id) {
                if (now < cast.start + 1.5 && until >= cast.start + 1.5)
                    for (int j = 0; j < int(f.size()); ++j) {
                        auto& u = f[j];
                        if (u.own != cast.own && u.hp > 0. && u.arrival <= now &&
                            overlaps(cast.p,3.,u)) {
                            if (u.tower)
                                u.spell_damage += Rage.ranked_crown_damage;
                            strike(j, u.tower ? Rage.ranked_crown_damage : 286.);
                        }
                    }
                continue;
            }
            const double radius = cast.second_zap ? 3. : .001 * s.spell_radius.value_or(2000);
            if (id == Lightning.id) {
                // Each bolt reacquires after movement, shield breaks and
                // casualties. A target can only receive one bolt per cast.
                double elapsed = until - cast.start;
                int bolt = int(std::floor((elapsed - 1.6 + 1e-6) * 2.));
                if (bolt < 0 || bolt >= 3 || now - cast.start + 1e-6 >= 1.6 + .5 * bolt)
                    continue;
                int pick = -1;
                double gap = 0.;
                for (int i = 0; i < int(f.size()); ++i) {
                    const auto& a = f[i];
                    if (a.own == cast.own || a.hp <= 0. || a.arrival > now || a.dash_immune(now) ||
                        (connected[i] & bit))
                        continue;
                    double d = a.p.gap2(cast.p);
                    if (!overlaps(cast.p,radius,a))
                        continue;
                    if (pick < 0 || a.hp > f[pick].hp || (a.hp == f[pick].hp && d < gap)) {
                        pick = i;
                        gap = d;
                    }
                }
                if (pick >= 0) {
                    auto& a = f[pick];
                    double amount = a.tower ? Lightning.ranked_crown_damage : expert::damage(id, s);
                    if (a.tower)
                        a.spell_damage += amount;
                    connected[pick] |= bit;
                    strike(pick, amount);
                    stun[pick] = 1;
                }
                continue;
            }
            const double distance = std::sqrt(cast.p.gap2({9., cast.own ? 3. : 29.}));
            for (int i = 0; i < int(f.size()); ++i) {
                Piece& a = f[i];
                if (a.own == cast.own || a.hp <= 0. || now < a.arrival || a.dash_immune(now) ||
                    (connected[i] & bit) ||
                    (a.air && !s.targets_air.value_or(false)))
                    continue;
                // One second of pull and one damage pulse. Towers and
                // buildings can take the pulse but never move. Reduce the
                // displacement for heavy bodies and cap it at the center.
                if (id == Tornado.id) {
                    const double time = until - cast.start;
                    if (time <= 1. || time > 2. ||
                        !overlaps(cast.p,radius,a))
                        continue;
                    if (!a.building) {
                        double d = std::sqrt(cast.p.gap2(a.p));
                        double speed = a.full > 4000. ? 2.6 : a.full > 2200. ? 4. : 5.;
                        double scale = std::min(1., speed * dt / std::max(.01, d));
                        pos[i].x += scale * (cast.p.x - a.p.x);
                        pos[i].y += scale * (cast.p.y - a.p.y);
                    }
                    if (time + 1e-6 >= 1.75 && now - cast.start + 1e-6 < 1.75) {
                        if (a.tower)
                            a.spell_damage += 40.;
                        strike(i, a.tower ? 40. : 134.);
                    }
                    continue;
                }
                double at = cast.start + 1.25;
                if (id == Fireball.id || id == Rocket.id || id == Snowball.id)
                    at = cast.start + 1. + distance / (id == Rocket.id ? 7. : id == Fireball.id ? 12. : 16.);
                const int waves = id == Poison.id ? 8 : (id == Earthquake.id || id == Arrows.id) ? 3 : 1;
                if (id == Arrows.id) {
                    // Three salvos, separated by about a quarter second.
                    const double first = cast.start + 1. + distance / 22.;
                    int pulse = int(std::floor(4. * (until - first + 1e-6)));
                    if (pulse < 0 || pulse >= waves)
                        continue;
                    at = first + .25 * pulse;
                } else if (waves > 1) {
                    // Pulse times belong to the area, not the body. A late
                    // arrival sees only the remaining pulses.
                    const double first = cast.start + (id == Poison.id ? 2.5 : 2.);
                    double pulse = std::floor(until - first + 1e-6);
                    if (pulse < 0. || pulse >= waves)
                        continue;
                    at = first + pulse;
                }
                if (expert::rolling(id)) {
                    double delta = direction * (a.p.y - cast.p.y);
                    // The head sweeps one interval of travel. A moving unit that
                    // crossed the path earlier must not be struck again.
                    double front = 4. * (until - cast.start - 1.25);
                    if (cast.start < 0. && delta < 4. * (-cast.start - 1.25) - .4)
                        continue;
                    if (front < 0. || delta > front + .6 || delta < front - 1.4)
                        continue;
                } else if (at <= now + 1e-6 || at > until + 1e-6)
                    continue;
                // AreaDamage.java and AreaEffectEntity.java both use the
                // target footprint. Rolling contacts follow a swept path.
                if (expert::rolling(id)) {
                    if (!expert::contact(id,cast.p.x,direction*cast.p.y,
                        {a.p.x,direction*a.p.y,a.hp,0,false,a.building,a.tower,true,a.king},radius))
                        continue;
                } else if (!overlaps(cast.p,radius,a))
                    continue;
                if (waves == 1)
                    connected[i] |= bit;
                if (a.tower)
                    a.spell_damage += double(cast.card->ranked_crown_damage) / waves;
                double hit = expert::damage(id, s) / waves;
                if (id == Poison.id)
                    hit = 147.;
                if (id == Earthquake.id)
                    hit = a.building ? 455. : 130.;
                strike(i, a.tower ? double(cast.card->ranked_crown_damage) / waves : hit);
                if (id == Zap.id)
                    stun[i] = 1;
                if (id == Freeze.id ||
                    (!a.tower && (id == Snowball.id || expert::rolling(id)))) {
                    if (!a.building && expert::rolling(id))
                        pos[i].y += direction * .8;
                    a.ready = std::max(a.ready, until + (id == Freeze.id ? 4. : .4));
                    a.run = 0.;
                    a.strikes = 0;
                }
            }
        }
        for (const auto& area : f.blasts) {
            if (area.at <= now + 1.e-6 || area.at > until + 1.e-6) continue;
            for (int k = 0; k < int(f.size()); ++k) {
                const auto& b = f[k];
                if (b.own == area.own || b.hp <= 0. || b.arrival > now ||
                    (area.ground_only && b.air) || !overlaps(area.p,area.radius,b)) continue;
                strike(k,area.damage);
                if (area.push && !b.building && !b.ignores_pushback && !b.spectral &&
                    !b.dash_immune(now) && damage[k] < b.hp) {
                    const auto away = direction(area.p,b.p);
                    pos[k] = offset(b.p,away,.75*area.push);
                    f[k].recoil = offset({},away,.25*area.push);
                    f[k].run = 0.;
                    f[k].in_range = false;
                }
            }
        }
        // The one-hit buff lives for 400 ms and is refreshed by bombs of the
        // same Cannon cast. Its three fuses differ by only 200 ms.
        for (auto& salvo : f.barrages) {
            for (const auto& bomb : salvo.bombs) {
                if (bomb.at <= now + 1.e-6 || bomb.at > until + 1.e-6) continue;
                for (int k = 0; k < int(f.size()); ++k) {
                    auto& victim = f[k];
                    if (victim.own == salvo.own || victim.spectral || victim.hp <= 0. || victim.dash_immune(now) ||
                        victim.arrival > bomb.at || !overlaps(bomb.p,2.,victim) ||
                        std::ranges::find(salvo.hit,k) != salvo.hit.end())
                        continue;
                    salvo.hit.push_back(k);
                    strike(k,victim.tower ? 85. : 417.);
                    if (!victim.building && !victim.ignores_pushback && damage[k] < victim.hp &&
                        !victim.recoil.x && !victim.recoil.y) {
                        const auto away = direction(bomb.p,victim.p);
                        pos[k] = offset(victim.p,away,.75);
                        victim.recoil = offset({},away,.25);
                        victim.run = 0.;
                        victim.in_range = false;
                    }
                }
            }
        }
        if (!f.barrages.empty())
            std::erase_if(f.barrages,[&](const auto& salvo) {
                return salvo.bombs.empty() || salvo.bombs.back().at <= until + 1.e-6;
            });
        // Resolve a death explosion before the surviving bodies advance.
        for (size_t index = 0; index < f.size(); ++index) {
            const auto& a = f[index];
            if (!a.blast || a.hp <= 0. || damage[index] < a.hp)
                continue;
            for (int k = 0; k < int(f.size()); ++k) {
                const auto& b = f[k];
                if (b.own == a.own || b.hp <= 0. || b.arrival > now)
                    continue;
                if (a.p.gap2(b.p) > (b.tower ? 10.56 : 4.))
                    continue;
                strike(k, a.blast);
                if (a.blast == 134.)
                    cold[k] = std::max<int>(cold[k], 1);
            }
        }
        // Fan out a column of allies on the same movement layer.
        // Deflect only the overlapping part of this step. A stationary
        // defender yields less than a running unit. No hard path blocker.
        for (int i = 0; i < int(f.size()); ++i) {
            const auto& a = f[i];
            if (a.building || a.hp <= 0. || a.arrival > now || a.landing >= 0. || a.bandit_dashing)
                continue;
            for (int k = 0; k < i; ++k) {
                const auto& b = f[k];
                if (b.building || b.hp <= 0. || b.arrival > now || b.air != a.air || b.landing >= 0. || b.bandit_dashing)
                    continue;
                if (a.own != b.own || (a.in_range && b.in_range))
                    continue;
                double r = .95 * (a.size + b.size), d2 = pos[i].gap2(pos[k]);
                if (d2 >= r * r || d2 < .0001)
                    continue;
                double d = std::sqrt(d2);
                double shift = std::min(.24, .65 * (r - d)) / d;
                const double weight = a.spawn == Spawn::phoenix_egg ? 0. :
                                      b.spawn == Spawn::phoenix_egg ? 1. :
                                      a.in_range == b.in_range ? .5 : a.in_range ? .2 : .8;
                double x = (pos[i].x - pos[k].x) * shift, y = (pos[i].y - pos[k].y) * shift;
                // Forward movement through an allied group tends to
                // fan out, rather than to form a stationary queue.
                if (std::abs(y) > std::abs(x)) {
                    x = std::copysign(.8 * std::abs(y), x);
                    y *= .35;
                }
                pos[i].x += weight * x;
                pos[i].y += weight * y;
                pos[k].x -= (1. - weight) * x;
                pos[k].y -= (1. - weight) * y;
            }
        }
        int fell[2]{};
        const int present = int(f.size());
        for (int i = 0; i < present; ++i) {
            auto& a = f[i];
            a.p = {std::clamp(pos[i].x, 0., 18.), std::clamp(pos[i].y, 0., 32.)};
            if (a.hp <= 0)
                continue;
            if (a.tower && damage[i] > 0.) {
                const int side = a.own;
                const double lost = std::min(a.hp, damage[i]);
                out.loss[side] += lost;
                a.tower_damage += lost;
                // Credit damage on the closest crown at face value. Other
                // lanes earn full credit once they catch up in the race.
                double gap = std::max(0., a.hp - .5 * lost - out.low[side]);
                double share = std::min(1., gap / 3000.);
                out.progress[side] += lost * (1. - (a.king ? .65 : .35) * share);
                if (until <= 4.)
                    out.early[side] += lost;
                out.first[side] = std::min(out.first[side], until);
                if (a.king && !a.damage) {
                    out.woke[side] = true;
                    a.ready = until + 3.5;
                    a.damage = 173.;
                }
                if (a.hp <= damage[i]) {
                    fell[side] += a.king ? 3 : 1;
                    for (auto& k : f)
                        if (k.king && k.own == a.own && !k.damage) {
                            k.ready = until + 3.5;
                            k.damage = 173.;
                        }
                }
            }
            if (a.dash_immune(now))
                stun[i] = cold[i] = snare[i] = 0;
            if (cold[i] == 1)
                a.chilled = until + 2.5;
            if (cold[i] == 2) {
                a.ready = std::max(a.ready, until + 1.1);
                a.next = std::max(now, a.next) + 1.1;
                a.strikes = 0;
            }
            if (stun[i]) {
                a.stun_for(now + .5 * dt, .5);
                if (a.reloading)
                    a.next = std::max(a.next, a.ready + 3.);
            }
            if (snare[i])
                a.slowed = until + 2.;
            if (a.ghost_hit) {
                a.ghost_invisible = a.ghost_hit = false;
                a.ghost_idle = 0.;
            } else if (a.ghost != GhostForm::none && a.ghost_idle >= 2. - 1.e-6) {
                a.ghost_invisible = true;
            }
            // BattleShieldLostTest: only the transition to zero queues
            // Wizard_EV1_ShieldLostExplosion on the next damage pass.
            if (a.shield_blast && a.shield > 0. && damage[i] >= a.shield)
                f.blasts.push_back({a.p,until+.05,449.,a.own,3.,false,3.});
            a.lost_shield += std::min(a.shield, damage[i]);
            a.shield = std::max(0., a.shield - damage[i]);
            a.hp -= damage[i] + (now >= a.ready ? dt * a.decay : 0.);
            if (a.hp <= 0.) {
                if (a.general) {
                    for (auto& u : f)
                        if (u.commander == i && u.spectral) u.hp = 0.;
                }
                if (a.commander >= 0 && revive(f,a,until)) continue;
                // CRForge RageBarbarianDummyForSpawn -> bottle ->
                // BarbarianRage. The death zone lasts one second longer.
                if (a.drops_rage) {
                    f.committed.push_back({&Rage,a.p,until+.55-1.5,a.own,5.5});
                    has_rage = true;
                }
                if (a.delayed)
                    f.blasts.push_back({a.p,until+3.,a.delayed,a.own});
                if (a.collector)
                    out.rewards.push_back({until,1.,a.own});
                if (a.death_elixir > 0. && damage[i] > 0.)
                    out.rewards.push_back({until, a.death_elixir, !a.own});
                if (a.spawn != Spawn::none)
                    release(f, a, until);
            } else if (a.drill_hides && until >= a.ready &&
                       int(100. * a.hp / a.full) <= 33 * a.drill_hides)
                hide_drill(f,a,until);
            else if (until + 1.e-6 >= a.birth && until >= a.arrival)
                produce(f, a, until);
        }
        for (const auto& echo : echoes)
            ghost_echoes(f,echo,until);
        echoes.clear();
        // Snapshot material before another full pair of purchases.
        // A defender may save the tower now and die much later across
        // the river. Its presence on the next turn is still valuable.
        if (step == 19) {
            for (const auto& u : f)
                if (!u.tower && u.hp > 0. && u.arrival <= until)
                    out.early_material += (u.own ? 1. : -1.) * u.material(until,left-until);
        }
        out.end = until;
        lead += fell[0] - fell[1];
        if (fell[0] >= 3 || fell[1] >= 3 || (sudden && fell[0] != fell[1])) {
            out.won = (fell[0] > fell[1]) - (fell[0] < fell[1]);
            break;
        }
        if (until + 1e-6 >= left) {
            if (o.phase == "overtime") {
                double low[2] = {1e4, 1e4};
                for (auto& a : f)
                    if (a.tower && a.hp > 0)
                        low[a.own] = std::min(low[a.own], a.hp);
                out.won = (low[1] > low[0]) - (low[1] < low[0]);
                break;
            }
            if (lead) {
                out.won = lead > 0 ? 1 : -1;
                break;
            }
            sudden = true;
        }
    }
    // Reaching a lead and extending an existing one do not have
    // the same deadline. Only pay the premium for crossing the tie.
    // As the regulation clock runs out a partial hit on another tower
    // is less and less likely to compensate for losing that lead.
    if (!out.won && lead != initial_lead && o.phase == "normal") {
        double turns = std::max(0., left - out.end) / 12.;
        double stake = 4858. / (1. + turns);
        out.crown_swing = stake * (std::clamp(lead, -1, 1) - std::clamp(initial_lead, -1, 1));
    }
    // A push can still be hitting our tower when the forecast stops.
    // Price up to four more seconds of uninterrupted attacks, limited
    // by current defenders' damage and the tower's remaining HP.
    if (!out.won) {
        for (const auto& tower : f) {
            if (!tower.tower || !tower.own || tower.hp <= 0.)
                continue;
            double damage = 0.;
            for (const auto& a : f) {
                if (a.own || a.hp <= 0. || a.damage <= 0. || a.burst || !a.in_range ||
                    a.target < 0 || &f[a.target] != &tower)
                    continue;
                double incoming = 0.;
                for (const auto& b : f)
                    if (b.hp > 0. && b.in_range && b.target >= 0 && &f[b.target] == &a)
                        incoming += b.damage / b.period;
                const double life = std::min(4., a.hp / std::max(1., incoming));
                damage += life * a.damage / a.period * (a.miner ? .2 : 1.);
            }
            out.exposed += std::min(tower.hp, damage);
        }
    }
    for (auto& a : f) {
        if (a.tower) {
            // A guard can interrupt troops, not damage from a direct cast.
            if (!a.own && a.tower_damage > a.spell_damage + .01) {
                double score = a.tower_damage - a.spell_damage + (a.hp <= 0. ? 5000. : 0.);
                if (score > out.priority) {
                    out.priority = score;
                    out.objective = a.p;
                }
            }
            out.nearest[a.own] = std::min(out.nearest[a.own], std::max(0., a.hp));
            if (a.hp <= 0.)
                ++out.destroyed[a.own];
            else
                out.live[a.own] = std::min(out.live[a.own], a.hp);
        } else if (a.hp > 0 && a.arrival <= out.end) {
            // Count the living branch only. Earlier splits already
            // paid their rewards and those payments are spendable.
            if (a.death_elixir > 0. && (o.phase != "overtime" || left > out.end + 4.)) {
                const double children = a.spawn == Spawn::halves ? 3. : a.spawn == Spawn::blobs ? 1. : 0.;
                out.unclaimed += (a.own ? -1. : 1.) * (a.death_elixir + children);
            }
            double retained = a.retained();
            out.survivors[a.own] += a.material(out.end,left-out.end);
            // Beyond the horizon a surviving forward threat can still
            // draw a guard, even if its first projectile has not arrived.
            if (a.own && !a.building && a.damage > 0. && a.p.y >= 16. && retained > out.follow) {
                double distance = std::pow(a.range + a.speed * 2. + 2., 2);
                for (const auto& t : f)
                    if (t.tower && !t.own && t.hp > 0. && a.p.gap2(t.p) < distance) {
                        distance = a.p.gap2(t.p);
                        out.approach = t.p;
                        out.follow = retained;
                    }
            }
            double depth = a.own ? a.p.y : 32. - a.p.y;
            out.pressure[a.own] += retained * std::clamp((depth - 12.) / 9., 0., 1.);
        }
    }
    // A pull can bring a third tower into play without losing
    // either princess. Price only its defensive service beyond this
    // horizon. A tower trade would wake the king anyway.
    if (!out.won) {
        const double remaining = std::max(0.,left-out.end);
        const double credit = 865. * std::min(1.,remaining/75.);
        out.king_cover = credit * (int(out.woke[1] && !out.destroyed[1]) -
                                   int(out.woke[0] && !out.destroyed[0]));
    }
    return out;
}
} // namespace contact
