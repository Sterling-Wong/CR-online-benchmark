#pragma once

#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>

namespace arena {

enum CardId : cr::Id {
    Knight = 26000000, Archers, Goblins, Giant, Pekka, Minions, Balloon,
    Witch, Barbarians, Golem, Skeletons, Valkyrie, SkeletonArmy, Bomber,
    Musketeer, BabyDragon, Prince, Wizard, MiniPekka, SpearGoblins,
    GiantSkeleton, Hog, IceWizard = 26000023, RoyalGiant, Guards, Princess,
    DarkPrince, Lava = 26000029, IceSpirit, FireSpirit, Miner, Sparky, Bowler,
    Lumberjack, BattleRam, InfernoDragon, IceGolem, MegaMinion, DartGoblin,
    Gang, ElectroWizard, EliteBarbs, Hunter, Bandit = 26000046, Recruits,
    NightWitch, Bats, Ghost, RamRider, Zappies, Rascals, CannonCart, MegaKnight,
    SkeletonBarrel, FlyingMachine, WallBreakers, Hogs, GoblinGiant,
    Fisherman, MagicArcher, ElectroDragon, Firecracker, MightyMiner,
    ElixirGolem = 26000067, Healer, Queen = 26000072, GoldenKnight = 26000074,
    Monk = 26000077, SkeletonDragons = 26000080, MotherWitch = 26000083,
    ElectroSpirit, ElectroGiant, Phoenix = 26000087, LittlePrince = 26000093,
    Demolisher = 26000095, Berserker = 26000102, MinionGiant = 26000107,
    Cannon = 27000000, Hut, Mortar, InfernoTower, BombTower,
    Tesla = 27000006, Pump, Xbow, Tombstone, Furnace, Cage = 27000012, Drill,
    Fireball = 28000000, Arrows, Rage, Rocket, Barrel, Freeze,
    Lightning = 28000007, Zap, Poison, Graveyard, Log, Tornado,
    Earthquake = 28000014, BarbBarrel, HealSpirit, Snowball, Delivery
};

struct Vec {
    double x = 0;
    double y = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y}; }
    Vec operator*(double k) const { return {x * k, y * k}; }
};

inline double norm2(Vec p) { return p.x * p.x + p.y * p.y; }
inline double dist2(Vec a, Vec b) { return norm2(a - b); }
inline double dist(Vec a, Vec b) { return std::sqrt(dist2(a, b)); }
inline int lane(Vec p) { return p.x >= 9; }
inline double bridge(int side) { return side ? 14.5 : 3.5; }
inline double direction(int team) { return team == 0 ? 1.0 : -1.0; }
inline Vec position(const cr::Observation& obs, cr::Point p) {
    return {p[0] / 1000.0, obs.own_y(p[1]) / 1000.0};
}
inline Vec cell_position(cr::Cell c) { return {c[0] + 0.5, c[1] + 0.5}; }
inline Vec native_position(Vec p) {
    // The engine clamps deployment centers at the edge of the arena.
    return {std::clamp(p.x, 0.5, 17.5), std::clamp(p.y, 0.5, 31.5)};
}

struct Profile {
    cr::Id id = 0;
    int form = 0;
    int count = 1;
    double cost = 3;
    double hp = 950;
    double shield = 0;
    double damage = 220;
    double period = 1.3;
    double speed = 1.2;
    double range = 1.1;
    double min_range = 0;
    double splash = 0;
    double deploy = 1.0;
    double radius = 0.35;
    double life = 0;
    double tower_scale = 1;
    bool air = false;
    bool hits_air = false;
    bool hits_ground = true;
    bool building = false;
    bool building_only = false;
    bool spell = false;
    bool one_shot = false;
    bool ramp = false;
    bool charge = false;
};

inline bool is_spirit(cr::Id card) {
    return card == IceSpirit || card == FireSpirit || card == ElectroSpirit || card == HealSpirit;
}

inline bool is_siege(cr::Id card) { return card == Mortar || card == Xbow; }

inline bool is_tank(cr::Id card) {
    return card == Giant || card == Golem || card == Lava || card == GoblinGiant ||
           card == ElectroGiant || card == ElixirGolem;
}

inline bool is_remote(cr::Id card) {
    return card == Miner || card == Drill || card == Barrel || card == Graveyard;
}

inline bool is_win_condition(cr::Id card) {
    return is_tank(card) || is_remote(card) || is_siege(card) ||
           card == Hog || card == Hogs || card == RoyalGiant || card == Balloon ||
           card == MinionGiant || card == BattleRam || card == RamRider ||
           card == SkeletonBarrel || card == WallBreakers;
}

inline Profile profile(cr::Id id, int form = 0) {
    Profile p;
    p.id = id;
    p.form = form;
    const cr::cards::Card* card = cr::cards::find(id);
    if (!card) return p;
    const auto* variant = cr::cards::find_stats(id, form);
    const auto& s = variant ? *variant : card->stats;
    p.cost = card->base_cost;
    p.count = std::max(1, s.count.value_or(1));
    p.hp = s.ranked_hitpoints.value_or(950);
    p.damage = s.ranked_damage.value_or(0);
    p.period = std::max(0.25, s.hit_speed_ms.value_or(1300) / 1000.0);
    p.speed = s.move_speed.value_or(0) * 0.02;
    p.range = s.range.value_or(1000) / 1000.0;
    p.min_range = s.minimum_range.value_or(0) / 1000.0;
    p.air = s.flying.value_or(false);
    p.hits_air = s.targets_air.value_or(false);
    p.hits_ground = s.targets_ground.value_or(true);
    p.building_only = s.buildings_only.value_or(false);
    p.splash = s.splash.value_or(false) ? 1.25 : 0.0;
    p.building = card->kind == cr::cards::Kind::building && id != Furnace;
    p.spell = card->kind == cr::cards::Kind::spell && id != HealSpirit;
    p.life = p.building ? 30 : 0;
    p.radius = p.building ? 0.85 : std::clamp(p.hp / 6000, 0.22, 0.69);

    switch (id) {
        case Prince: p.charge = true; break;
        case BattleRam: p.damage = 458; p.one_shot = true; p.charge = true; break;
        case WallBreakers: p.one_shot = true; p.building_only = true; break;
        case SkeletonBarrel: p.damage = 355; p.period = 1; p.one_shot = true;
            p.building_only = true; break;
        case Miner: p.tower_scale = 0.30; p.deploy = 1.65; break;
        case Bandit: p.damage *= 1.22; break;
        case Ghost: p.splash = 1.35; break;
        case Monk: p.damage *= 1.25; break;
        case InfernoDragon: case InfernoTower: case MightyMiner: p.ramp = true; break;
        case Hunter: p.damage *= 4; p.splash = 0; break;
        case Sparky: p.splash = 1.7; break;
        case MagicArcher: case Firecracker: p.splash = 1.7; p.damage *= 1.25; break;
        case ElectroDragon: p.splash = 1.8; p.damage *= 1.1; break;
        case MegaKnight: p.splash = 1.65; p.damage *= 1.15; break;
        case ElectroGiant: p.damage *= 1.65; p.splash = 1.15;
            p.hits_air = true; break;
        case Witch: case NightWitch: case Furnace: p.damage *= 1.35; break;
        case Gang: p.count = 6; break;
        case Rascals: p.count = 3; break;
        case Healer: p.hp *= 1.15; break;
        case Guards: p.shield = 700; break;
        case Recruits: p.shield = 790; break;
        case DarkPrince: p.shield = 820; p.charge = true; break;
        case CannonCart: p.shield = 1700; break;
        case Cannon: p.life = 30; break;
        case Hut: p.damage = 160; p.period = 1.7; p.hits_air = true; break;
        case Cage: p.damage = 0; break;
        case Tombstone: p.damage = 0; break;
        case BombTower: p.splash = 1.5; break;
        case Mortar: p.deploy = 3.4; p.min_range = 3.4; p.splash = 1.8; break;
        case Xbow: p.deploy = 3.4; p.life = 30; break;
        case Drill: p.deploy = 2.2; p.damage = 0; p.life = 10; break;
        case Pump: p.life = 65; break;
        default: break;
    }
    if (is_spirit(id)) {
        p.hits_air = true;
        p.one_shot = true;
        p.splash = id == ElectroSpirit ? 1.8 : 1.4;
    }
    if (p.building) p.speed = 0;
    return p;
}

inline const std::map<std::string_view, Profile, std::less<>>& unit_profiles() {
    static const auto profiles = [] {
        std::map<std::string_view, Profile, std::less<>> values;
        const auto add_range = [&](cr::Id first, cr::Id last) {
            for (cr::Id id = first; id <= last; ++id) {
                for (int form = 0; form <= 2; ++form) {
                    const auto* stats = cr::cards::find_stats(id, form);
                    if (stats && !stats->unit.empty())
                        values.try_emplace(stats->unit, profile(id, form));
                }
            }
        };
        add_range(26000000, 26000125);
        add_range(27000000, 27000020);
        add_range(28000000, 28000018);
        values.insert_or_assign("Goblin", profile(Goblins));
        values.insert_or_assign("Skeleton", profile(Skeletons));
        values.insert_or_assign("Archer", profile(Archers));
        values.insert_or_assign("GoblinDrill", profile(Drill));
        values.insert_or_assign("GoblinDrill_EV1", profile(Drill, 1));
        values.insert_or_assign("GoblinBarrelGoblin", profile(Goblins));
        auto barrel_goblin = profile(Goblins);
        barrel_goblin.cost = 3.0;
        barrel_goblin.count = 3;
        values.insert_or_assign("BarrelGoblin", barrel_goblin);
        values.insert_or_assign("Skeleton_GiantSkeleton", profile(Skeletons));
        values.insert_or_assign("GraveyardSkeleton", profile(Skeletons));
        values.insert_or_assign("GoblinBrawler", profile(Knight));
        values.insert_or_assign("Barbarian", profile(Barbarians));
        values.insert_or_assign("Barbarian_EV1", profile(Barbarians, 1));
        values.insert_or_assign("IceSpirits", profile(IceSpirit));
        values.insert_or_assign("FireSpirits", profile(FireSpirit));
        values.insert_or_assign("ElectroSpirit", profile(ElectroSpirit));
        values.insert_or_assign("HealSpirit", profile(HealSpirit));
        values.insert_or_assign("RascalGirl", profile(DartGoblin));
        values.insert_or_assign("LavaPups", profile(Minions));
        return values;
    }();
    return profiles;
}

inline Profile entity_profile(const cr::Entity& entity) {
    const auto& table = unit_profiles();
    const auto found = table.find(entity.name);
    if (found != table.end()) return found->second;
    if (entity.name.ends_with("_EV1")) {
        const auto ordinary = table.find(std::string_view(entity.name).substr(0, entity.name.size() - 4));
        if (ordinary != table.end()) return ordinary->second;
    }
    Profile p;
    p.air = cr::cards::airborne(entity.name);
    const int hp = entity.max_hitpoints.value_or(1000);
    if (hp < 200) {
        p = profile(Skeletons);
        p.air = cr::cards::airborne(entity.name);
        p.hits_air = p.air;
    } else if (entity.name.find("Spear") != std::string::npos) {
        p = profile(SpearGoblins);
    } else if (entity.name.find("Goblin") != std::string::npos && hp < 650) {
        p = profile(Goblins);
    } else if (entity.name.find("Golemite") != std::string::npos) {
        p = profile(IceGolem);
        p.damage = 215;
    } else if (entity.name.find("Guardian") != std::string::npos) {
        p = profile(Knight);
    }
    p.hp = hp;
    p.radius = std::clamp(hp / 6000.0, 0.22, 0.69);
    return p;
}

} // namespace arena
