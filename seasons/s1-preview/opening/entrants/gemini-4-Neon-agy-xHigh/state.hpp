#pragma once

#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bot {

// Card ID constants (S1 16-level pool)
namespace cid {
inline constexpr cr::Id Knight = 26000000;
inline constexpr cr::Id Archer = 26000001;
inline constexpr cr::Id Goblins = 26000002;
inline constexpr cr::Id Giant = 26000003;
inline constexpr cr::Id Pekka = 26000004;
inline constexpr cr::Id Minions = 26000005;
inline constexpr cr::Id Balloon = 26000006;
inline constexpr cr::Id Witch = 26000007;
inline constexpr cr::Id Barbarians = 26000008;
inline constexpr cr::Id Golem = 26000009;
inline constexpr cr::Id Skeletons = 26000010;
inline constexpr cr::Id Valkyrie = 26000011;
inline constexpr cr::Id SkeletonArmy = 26000012;
inline constexpr cr::Id Bomber = 26000013;
inline constexpr cr::Id Musketeer = 26000014;
inline constexpr cr::Id BabyDragon = 26000015;
inline constexpr cr::Id Prince = 26000016;
inline constexpr cr::Id Wizard = 26000017;
inline constexpr cr::Id MiniPekka = 26000018;
inline constexpr cr::Id SpearGoblins = 26000019;
inline constexpr cr::Id GiantSkeleton = 26000020;
inline constexpr cr::Id HogRider = 26000021;
inline constexpr cr::Id IceWizard = 26000023;
inline constexpr cr::Id RoyalGiant = 26000024;
inline constexpr cr::Id Guards = 26000025;
inline constexpr cr::Id Princess = 26000026;
inline constexpr cr::Id DarkPrince = 26000027;
inline constexpr cr::Id LavaHound = 26000029;
inline constexpr cr::Id IceSpirit = 26000030;
inline constexpr cr::Id FireSpirit = 26000031;
inline constexpr cr::Id Miner = 26000032;
inline constexpr cr::Id Sparky = 26000033;
inline constexpr cr::Id Bowler = 26000034;
inline constexpr cr::Id Lumberjack = 26000035;
inline constexpr cr::Id BattleRam = 26000036;
inline constexpr cr::Id InfernoDragon = 26000037;
inline constexpr cr::Id IceGolem = 26000038;
inline constexpr cr::Id MegaMinion = 26000039;
inline constexpr cr::Id DartGoblin = 26000040;
inline constexpr cr::Id GoblinGang = 26000041;
inline constexpr cr::Id ElectroWizard = 26000042;
inline constexpr cr::Id EliteBarbs = 26000043;
inline constexpr cr::Id Hunter = 26000044;
inline constexpr cr::Id Bandit = 26000046;
inline constexpr cr::Id RoyalRecruits = 26000047;
inline constexpr cr::Id NightWitch = 26000048;
inline constexpr cr::Id Bats = 26000049;
inline constexpr cr::Id RoyalGhost = 26000050;
inline constexpr cr::Id RamRider = 26000051;
inline constexpr cr::Id Zappies = 26000052;
inline constexpr cr::Id Rascals = 26000053;
inline constexpr cr::Id CannonCart = 26000054;
inline constexpr cr::Id MegaKnight = 26000055;
inline constexpr cr::Id SkeletonBarrel = 26000056;
inline constexpr cr::Id FlyingMachine = 26000057;
inline constexpr cr::Id WallBreakers = 26000058;
inline constexpr cr::Id RoyalHogs = 26000059;
inline constexpr cr::Id GoblinGiant = 26000060;
inline constexpr cr::Id Fisherman = 26000061;
inline constexpr cr::Id MagicArcher = 26000062;
inline constexpr cr::Id ElectroDragon = 26000063;
inline constexpr cr::Id Firecracker = 26000064;
inline constexpr cr::Id MightyMiner = 26000065;
inline constexpr cr::Id ElixirGolem = 26000067;
inline constexpr cr::Id BattleHealer = 26000068;
inline constexpr cr::Id ArcherQueen = 26000072;
inline constexpr cr::Id GoldenKnight = 26000074;
inline constexpr cr::Id Monk = 26000077;
inline constexpr cr::Id SkeletonDragons = 26000080;
inline constexpr cr::Id MotherWitch = 26000083;
inline constexpr cr::Id ElectroSpirit = 26000084;
inline constexpr cr::Id ElectroGiant = 26000085;
inline constexpr cr::Id Phoenix = 26000087;
inline constexpr cr::Id LittlePrince = 26000093;
inline constexpr cr::Id GoblinDemolisher = 26000095;
inline constexpr cr::Id Berserker = 26000102;
inline constexpr cr::Id MinionGiant = 26000107;

inline constexpr cr::Id Cannon = 27000000;
inline constexpr cr::Id GoblinHut = 27000001;
inline constexpr cr::Id Mortar = 27000002;
inline constexpr cr::Id InfernoTower = 27000003;
inline constexpr cr::Id BombTower = 27000004;
inline constexpr cr::Id Tesla = 27000006;
inline constexpr cr::Id ElixirCollector = 27000007;
inline constexpr cr::Id Xbow = 27000008;
inline constexpr cr::Id Tombstone = 27000009;
inline constexpr cr::Id Furnace = 27000010;
inline constexpr cr::Id GoblinCage = 27000012;
inline constexpr cr::Id GoblinDrill = 27000013;

inline constexpr cr::Id Fireball = 28000000;
inline constexpr cr::Id Arrows = 28000001;
inline constexpr cr::Id Rage = 28000002;
inline constexpr cr::Id Rocket = 28000003;
inline constexpr cr::Id GoblinBarrel = 28000004;
inline constexpr cr::Id Freeze = 28000005;
inline constexpr cr::Id Mirror = 28000006;
inline constexpr cr::Id Lightning = 28000007;
inline constexpr cr::Id Zap = 28000008;
inline constexpr cr::Id Poison = 28000009;
inline constexpr cr::Id Graveyard = 28000010;
inline constexpr cr::Id Log = 28000011;
inline constexpr cr::Id Tornado = 28000012;
inline constexpr cr::Id Earthquake = 28000014;
inline constexpr cr::Id BarbLog = 28000015;
inline constexpr cr::Id HealSpirit = 28000016;
inline constexpr cr::Id Snowball = 28000017;
inline constexpr cr::Id RoyalDelivery = 28000018;
}  // namespace cid

// Own-frame arena coordinates: x in [0, 18000], y in [0, 32000] (own back = 0, enemy back = 32000).
inline constexpr double kLeftLaneX = 3500.0;
inline constexpr double kRightLaneX = 14500.0;
inline constexpr double kCenterX = 9000.0;
inline constexpr double kRiverY = 16000.0;
inline constexpr double kOwnKingY = 3000.0;
inline constexpr double kOwnPrincessY = 6500.0;
inline constexpr double kEnemyPrincessY = 25500.0;
inline constexpr double kEnemyKingY = 29000.0;

inline double cell_x(int col) { return col * 1000.0 + 500.0; }
inline double cell_own_y(int own_row) { return own_row * 1000.0 + 500.0; }
inline int lane_of_x(double x) { return x < kCenterX ? 0 : 1; }
inline double lane_x(int lane) { return lane == 0 ? kLeftLaneX : kRightLaneX; }

inline double dist2(double x1, double y1, double x2, double y2) {
    const double dx = x1 - x2;
    const double dy = y1 - y2;
    return dx * dx + dy * dy;
}
inline double dist(double x1, double y1, double x2, double y2) {
    return std::sqrt(dist2(x1, y1, x2, y2));
}

enum class DeckArchetype : int {
    ControlCycle = 0,
    HeavyBeatdown = 1,
    Siege = 2,
    BridgeSpam = 3,
    LogBait = 4,
    Graveyard = 5,
    AirBeatdown = 6,
    SplitLane = 7,
};

struct UnitProfile {
    double hp = 600.0;
    double dps = 150.0;
    double single_dmg = 150.0;
    double hit_speed_s = 1.2;
    double speed_ups = 1500.0;  // arena units per second
    double range = 1200.0;
    double min_range = 0.0;
    double splash_radius = 0.0;
    bool flying = false;
    bool targets_air = false;
    bool targets_ground = true;
    bool buildings_only = false;
    bool is_building = false;
    bool is_inferno = false;     // ramping DPS (Inferno Tower / Dragon / Mighty Miner)
    bool is_spirit = false;      // kamikaze single hit
    bool is_suicide_wincon = false; // Wall Breakers / Skeleton Barrel
    bool is_sparky = false;
    bool is_egiant = false;
    bool is_spawner = false;
    double death_damage = 0.0;
    double death_radius = 0.0;
    int death_spawn_count = 0;
    double elixir_value = 3.0;   // approximate per-unit elixir value for trade eval
};

struct CardRole {
    bool is_spell = false;
    bool is_damage_spell = false;
    bool is_small_spell = false;
    bool is_big_spell = false;
    bool is_dot_spell = false;
    bool is_utility_spell = false;
    bool is_direct_tower_card = false; // GoblinBarrel, Graveyard, GoblinDrill, Miner
    bool is_building = false;
    bool is_defensive_building = false;
    bool is_siege_building = false;    // X-Bow, Mortar
    bool is_pump = false;
    bool is_heavy_tank = false;        // Golem, LavaHound, E-Giant, Giant, GoblinGiant, PEKKA, MK
    bool is_fast_wincon = false;       // Hog, RamRider, BattleRam, RoyalHogs, Balloon, MinionGiant, WallBreakers, SkelBarrel, RG, E-Golem
    bool is_wincon = false;
    bool is_tank_killer = false;
    bool is_anti_air = false;
    bool is_splash = false;
    bool is_swarm = false;
    bool is_mini_tank = false;
    bool is_cycle = false;             // <= 2 elixir non-spell or spirits/skels/ice golem
    bool is_bridge_spam = false;       // Bandit, Ghost, BattleRam, RamRider, DarkPrince, Lumberjack, Prince, EBarbs, Princess, DartGoblin
    bool is_split_card = false;        // RoyalRecruits, RoyalHogs, Archers, Zappies, SkelDragons, WallBreakers, Bats, Skels, Goblins, Rascals
    bool is_flying = false;
    bool is_ranged = false;
    double cost = 3.0;
    double spell_radius = 2500.0;
    double spell_troop_dmg = 0.0;
    double spell_crown_dmg = 0.0;
    double spell_delay_s = 0.5;
};

inline bool is_true_spell_card(cr::Id id) {
    if (id == cid::HealSpirit) return false; // HealSpirit is a 1-elixir troop!
    const auto* c = cr::cards::find(id);
    return c && c->kind == cr::cards::Kind::spell;
}

inline CardRole classify_card(cr::Id id, int form_code = 0, double eff_cost = -1.0) {
    CardRole r;
    const auto* c = cr::cards::find(id);
    const auto* st = cr::cards::find_stats(id, form_code);
    if (!st && c) st = &c->stats;
    r.cost = eff_cost >= 0.0 ? eff_cost : (c ? static_cast<double>(c->base_cost) : 3.0);

    if (id == cid::HealSpirit) {
        r.is_cycle = true;
        r.is_anti_air = true;
        r.is_splash = true;
        return r;
    }
    if (id == cid::Furnace) {
        // Reworked Furnace is a ranged anti-air spawner troop!
        r.is_ranged = true;
        r.is_anti_air = true;
        r.is_splash = true;
        return r;
    }

    if (c && c->kind == cr::cards::Kind::spell) {
        r.is_spell = true;
        r.spell_radius = st && st->spell_radius ? static_cast<double>(*st->spell_radius) : 2500.0;
        r.spell_crown_dmg = static_cast<double>(c->ranked_crown_damage);
        if (st && st->ranked_damage) {
            const int waves = st->damage_waves.value_or(1);
            r.spell_troop_dmg = static_cast<double>(*st->ranked_damage) * waves;
        }
        switch (id) {
        case cid::Fireball:
            r.is_damage_spell = true; r.is_big_spell = true; r.spell_delay_s = 1.05; break;
        case cid::Rocket:
            r.is_damage_spell = true; r.is_big_spell = true; r.spell_delay_s = 1.85; break;
        case cid::Lightning:
            r.is_damage_spell = true; r.is_big_spell = true; r.spell_delay_s = 0.65; break;
        case cid::Poison:
            r.is_damage_spell = true; r.is_big_spell = true; r.is_dot_spell = true;
            r.spell_troop_dmg = 1150.0; r.spell_delay_s = 0.5; break;
        case cid::Earthquake:
            r.is_damage_spell = true; r.is_big_spell = true; r.is_dot_spell = true;
            r.spell_troop_dmg = 390.0; r.spell_delay_s = 0.45; break;
        case cid::Arrows:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 0.85; break;
        case cid::Zap:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 0.40;
            if (form_code == 1) { r.spell_troop_dmg *= 2.0; r.spell_crown_dmg *= 2.0; }
            break;
        case cid::Snowball:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 0.75; break;
        case cid::Log:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 0.70; break;
        case cid::BarbLog:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 0.65;
            r.spell_radius = 1800.0; break;
        case cid::RoyalDelivery:
            r.is_damage_spell = true; r.is_small_spell = true; r.spell_delay_s = 2.60; break;
        case cid::Tornado:
            r.is_utility_spell = true; r.is_damage_spell = true; r.spell_troop_dmg = 220.0;
            r.spell_delay_s = 0.35; break;
        case cid::Freeze:
            r.is_utility_spell = true; r.spell_delay_s = 0.35; break;
        case cid::Rage:
            r.is_utility_spell = true; r.spell_troop_dmg = 290.0; r.spell_radius = 3000.0;
            r.spell_delay_s = 0.35; break;
        case cid::GoblinBarrel:
            r.is_direct_tower_card = true; r.is_wincon = true; r.spell_delay_s = 1.25; break;
        case cid::Graveyard:
            r.is_direct_tower_card = true; r.is_wincon = true; r.spell_delay_s = 1.5; break;
        default:
            r.is_utility_spell = true; break;
        }
        return r;
    }

    if (c && c->kind == cr::cards::Kind::building) {
        r.is_building = true;
        if (id == cid::ElixirCollector) {
            r.is_pump = true;
        } else if (id == cid::Xbow || id == cid::Mortar) {
            r.is_siege_building = true;
            r.is_wincon = true;
            r.is_defensive_building = true;
            r.is_ranged = true;
            if (id == cid::Mortar) r.is_splash = true;
        } else if (id == cid::GoblinDrill) {
            r.is_direct_tower_card = true;
            r.is_wincon = true;
            r.is_defensive_building = false;
        } else {
            r.is_defensive_building = true;
            if (id == cid::InfernoTower) { r.is_tank_killer = true; r.is_anti_air = true; }
            if (id == cid::Tesla || id == cid::GoblinHut) { r.is_anti_air = true; }
            if (id == cid::BombTower) { r.is_splash = true; }
            if (id == cid::Cannon || id == cid::Tesla || id == cid::GoblinCage) { r.is_tank_killer = (id == cid::Cannon); }
        }
        return r;
    }

    // Troops
    if (st) {
        r.is_flying = st->flying.value_or(false);
        r.is_anti_air = st->targets_air.value_or(false);
        r.is_splash = st->splash.value_or(false);
        r.is_ranged = st->range.value_or(0) >= 3000;
        if (st->count.value_or(1) >= 3) r.is_swarm = true;
    }
    if (id == cid::GoblinGang || id == cid::SkeletonArmy || id == cid::Barbarians || id == cid::Bats ||
        id == cid::Minions || id == cid::Guards || id == cid::Skeletons || id == cid::Goblins ||
        id == cid::SpearGoblins || id == cid::RoyalRecruits) {
        r.is_swarm = true;
    }
    if (id == cid::GoblinGang) r.is_anti_air = true;
    if (id == cid::Firecracker || id == cid::ElectroDragon || id == cid::GoblinDemolisher ||
        id == cid::MegaKnight || id == cid::RoyalGhost || id == cid::DarkPrince || id == cid::Hunter ||
        id == cid::GiantSkeleton || id == cid::ElectroGiant) {
        r.is_splash = true;
    }

    switch (id) {
    case cid::Golem:
    case cid::LavaHound:
    case cid::ElectroGiant:
    case cid::GoblinGiant:
    case cid::Giant:
        r.is_heavy_tank = true; r.is_wincon = true; break;
    case cid::Pekka:
        r.is_heavy_tank = true; r.is_tank_killer = true; break;
    case cid::MegaKnight:
        r.is_heavy_tank = true; r.is_splash = true; break;
    case cid::GiantSkeleton:
        r.is_heavy_tank = true; break;
    case cid::RoyalGiant:
        r.is_heavy_tank = true; r.is_fast_wincon = true; r.is_wincon = true; break;
    case cid::HogRider:
    case cid::RamRider:
    case cid::BattleRam:
    case cid::RoyalHogs:
    case cid::Balloon:
    case cid::MinionGiant:
    case cid::WallBreakers:
    case cid::SkeletonBarrel:
    case cid::ElixirGolem:
        r.is_fast_wincon = true; r.is_wincon = true; break;
    case cid::Miner:
        r.is_direct_tower_card = true; r.is_wincon = true; r.is_mini_tank = true; break;
    default: break;
    }

    switch (id) {
    case cid::Pekka:
    case cid::MiniPekka:
    case cid::InfernoDragon:
    case cid::Hunter:
    case cid::MightyMiner:
    case cid::Barbarians:
    case cid::EliteBarbs:
    case cid::Prince:
    case cid::Lumberjack:
    case cid::ArcherQueen:
    case cid::Sparky:
    case cid::MegaMinion:
    case cid::Phoenix:
    case cid::CannonCart:
    case cid::Berserker:
        r.is_tank_killer = true; break;
    default: break;
    }

    switch (id) {
    case cid::Knight:
    case cid::Valkyrie:
    case cid::IceGolem:
    case cid::DarkPrince:
    case cid::RoyalGhost:
    case cid::Bandit:
    case cid::Fisherman:
    case cid::GoldenKnight:
    case cid::Monk:
    case cid::MightyMiner:
    case cid::BattleHealer:
    case cid::Bowler:
    case cid::Rascals:
    case cid::Berserker:
    case cid::Prince:
    case cid::Lumberjack:
    case cid::MiniPekka:
    case cid::CannonCart:
        r.is_mini_tank = true; break;
    default: break;
    }

    if (r.cost <= 2.0 && !r.is_wincon) r.is_cycle = true;
    if (id == cid::Bandit || id == cid::RoyalGhost || id == cid::BattleRam || id == cid::RamRider ||
        id == cid::DarkPrince || id == cid::Lumberjack || id == cid::Prince || id == cid::EliteBarbs ||
        id == cid::Princess || id == cid::DartGoblin || id == cid::WallBreakers) {
        r.is_bridge_spam = true;
    }
    if (id == cid::RoyalRecruits || id == cid::RoyalHogs || id == cid::Archer || id == cid::Zappies ||
        id == cid::SkeletonDragons || id == cid::WallBreakers || id == cid::Skeletons ||
        id == cid::Bats || id == cid::Goblins || id == cid::SpearGoblins || id == cid::Barbarians) {
        r.is_split_card = true;
    }
    return r;
}

inline DeckArchetype detect_deck_archetype(const std::vector<cr::Id>& deck) {
    auto has = [&](cr::Id id) {
        return std::find(deck.begin(), deck.end(), id) != deck.end();
    };
    if (has(cid::Xbow) || has(cid::Mortar)) return DeckArchetype::Siege;
    if (has(cid::LavaHound)) return DeckArchetype::AirBeatdown;
    if (has(cid::Golem) || has(cid::ElectroGiant) || has(cid::GoblinGiant) || has(cid::ElixirGolem)) {
        return DeckArchetype::HeavyBeatdown;
    }
    if (has(cid::Graveyard)) return DeckArchetype::Graveyard;
    if (has(cid::RoyalRecruits)) return DeckArchetype::SplitLane;
    if (has(cid::GoblinBarrel)) return DeckArchetype::LogBait;
    if (has(cid::BattleRam) || has(cid::RamRider) || has(cid::Pekka) || has(cid::MegaKnight)) {
        return DeckArchetype::BridgeSpam;
    }
    return DeckArchetype::ControlCycle;
}

inline UnitProfile profile_from_stats(const cr::cards::Stats& s, double cost, cr::Id card_id = 0) {
    UnitProfile u;
    const int count = std::max(1, s.count.value_or(1));
    u.hp = static_cast<double>(s.ranked_hitpoints.value_or(500));
    u.hit_speed_s = std::max(0.25, static_cast<double>(s.hit_speed_ms.value_or(1200)) / 1000.0);
    u.single_dmg = static_cast<double>(s.ranked_damage.value_or(150));
    u.dps = u.single_dmg / u.hit_speed_s;
    u.speed_ups = s.move_speed ? static_cast<double>(*s.move_speed) * 25.0 : 0.0;
    u.range = static_cast<double>(s.range.value_or(1200));
    u.min_range = static_cast<double>(s.minimum_range.value_or(0));
    u.flying = s.flying.value_or(false);
    u.targets_air = s.targets_air.value_or(false);
    u.targets_ground = s.targets_ground.value_or(true);
    u.buildings_only = s.buildings_only.value_or(false);
    u.splash_radius = s.splash.value_or(false) ? 1600.0 : 0.0;
    u.is_building = (!s.move_speed.has_value());
    u.elixir_value = std::max(0.35, cost / static_cast<double>(count));

    // Special unit refinements
    if (card_id == cid::InfernoTower || card_id == cid::InfernoDragon || card_id == cid::MightyMiner) {
        u.is_inferno = true;
        u.dps = (card_id == cid::InfernoTower) ? 620.0 : (card_id == cid::InfernoDragon ? 460.0 : 380.0);
    }
    if (card_id == cid::Hunter) {
        u.dps = 580.0; // 10 pellets up close!
        u.splash_radius = 1200.0;
    }
    if (card_id == cid::Sparky) {
        u.is_sparky = true;
        u.dps = 530.0;
        u.splash_radius = 1800.0;
    }
    if (card_id == cid::Balloon) {
        u.dps = 620.0; // fast first hit on tower!
        u.death_damage = 440.0;
        u.death_radius = 3000.0;
    }
    if (card_id == cid::HogRider) {
        u.dps = 355.0; // fast first hit
    }
    if (card_id == cid::BattleRam || card_id == cid::Prince || card_id == cid::DarkPrince || card_id == cid::RamRider) {
        u.speed_ups = 2450.0; // charge speed!
    }
    if (card_id == cid::ElectroGiant) {
        u.is_egiant = true;
        u.splash_radius = 2500.0;
    }
    if (card_id == cid::GiantSkeleton) {
        u.death_damage = 1450.0;
        u.death_radius = 3000.0;
    }
    if (card_id == cid::Golem) {
        u.death_damage = 410.0;
        u.death_radius = 2500.0;
        u.death_spawn_count = 2;
    }
    if (card_id == cid::LavaHound) {
        u.death_spawn_count = 6;
    }
    if (card_id == cid::GoblinDemolisher) {
        u.death_damage = 680.0;
        u.death_radius = 2500.0;
    }
    if (card_id == cid::IceSpirit || card_id == cid::FireSpirit || card_id == cid::ElectroSpirit || card_id == cid::HealSpirit) {
        u.is_spirit = true;
        u.splash_radius = 2000.0;
    }
    if (card_id == cid::WallBreakers || card_id == cid::SkeletonBarrel) {
        u.is_suicide_wincon = true;
        if (card_id == cid::WallBreakers) { u.dps = 600.0; u.single_dmg = 482.0; u.splash_radius = 1500.0; }
        if (card_id == cid::SkeletonBarrel) { u.death_damage = 220.0; u.death_radius = 2000.0; u.death_spawn_count = 7; u.dps = 300.0; }
    }
    if (card_id == cid::GoblinHut || card_id == cid::Tombstone || card_id == cid::Witch || card_id == cid::NightWitch || card_id == cid::Furnace) {
        u.is_spawner = true;
        if (card_id == cid::GoblinHut) u.dps = 175.0;
        if (card_id == cid::Tombstone) u.dps = 110.0;
        if (card_id == cid::Witch) u.dps += 180.0;
        if (card_id == cid::NightWitch) u.dps += 190.0;
    }
    if (card_id == cid::GoblinCage) {
        u.death_spawn_count = 1;
        u.dps = 220.0; // represents brawler emerging on break
    }
    if (card_id == cid::GoblinDrill) {
        u.is_spawner = true;
        u.dps = 280.0;
    }
    if (card_id == cid::Firecracker) {
        u.dps = 185.0;
        u.splash_radius = 2200.0;
    }
    if (card_id == cid::ElectroDragon) {
        u.dps = 285.0;
        u.splash_radius = 2600.0;
    }
    if (card_id == cid::Valkyrie || card_id == cid::MegaKnight || card_id == cid::Wizard ||
        card_id == cid::Bowler || card_id == cid::MagicArcher || card_id == cid::DarkPrince ||
        card_id == cid::RoyalGhost) {
        u.splash_radius = 2200.0;
    }
    if (card_id == cid::BattleRam) {
        u.death_spawn_count = 2;
        u.dps = 420.0;
    }
    if (card_id == cid::Xbow) {
        u.dps = 245.0;
    }
    if (card_id == cid::Mortar) {
        u.min_range = 3500.0;
        u.splash_radius = 2000.0;
    }
    if (card_id == cid::ElixirCollector) {
        u.dps = 0.0;
        u.elixir_value = 6.0;
    }
    if (card_id == cid::Prince || card_id == cid::DarkPrince || card_id == cid::RamRider || card_id == cid::Bandit) {
        u.dps *= 1.25; // charge / dash bonus
    }
    if (card_id == cid::RoyalHogs && s.flying.value_or(false)) {
        u.flying = true;
    }
    return u;
}

// Ignore visual-only / bomb / bottle / container dummy entities
inline bool is_dummy_entity(std::string_view n) {
    return n.find("FloatingCube") != std::string_view::npos ||
           n.find("IceCube") != std::string_view::npos ||
           n.find("Dummy") != std::string_view::npos ||
           n.find("dummy") != std::string_view::npos ||
           n.find("Bomb") != std::string_view::npos ||
           n.find("Bottle") != std::string_view::npos ||
           n.find("Container") != std::string_view::npos;
}

// Effective HP of a board entity (CRITICAL: CRForge sets hitpoints=null on undamaged Heroes/Champions/Shielded/Rework units!)
inline int entity_effective_hp(const cr::Entity& e) {
    if (e.entity_kind != "character" && e.entity_kind != "building") return 0;
    if (is_dummy_entity(e.name)) return 0;
    const int sh = e.shield.value_or(0);
    if (e.hitpoints.has_value()) {
        const int hp = *e.hitpoints;
        return (hp > 0 || sh > 0) ? (std::max(0, hp) + sh) : 0;
    }
    if (e.max_hitpoints.has_value() && *e.max_hitpoints > 0) {
        return *e.max_hitpoints + sh;
    }
    return 0;
}

// Resolve stats for an active board entity (handles shared/spawned names!)
inline UnitProfile resolve_entity_profile(const cr::Entity& e) {
    const std::string_view n = e.name;
    const int eff_hp = entity_effective_hp(e);
    if (const auto* st = cr::cards::find_by_unit(n)) {
        // Infer card id for special traits
        cr::Id special = 0;
        if (n.find("InfernoTower") != std::string_view::npos) special = cid::InfernoTower;
        else if (n.find("InfernoDragon") != std::string_view::npos) special = cid::InfernoDragon;
        else if (n.find("MightyMiner") != std::string_view::npos) special = cid::MightyMiner;
        else if (n.find("Hunter") != std::string_view::npos) special = cid::Hunter;
        else if (n.find("ZapMachine") != std::string_view::npos || n.find("Sparky") != std::string_view::npos) special = cid::Sparky;
        else if (n.find("ElectroGiant") != std::string_view::npos) special = cid::ElectroGiant;
        else if (n.find("GiantSkeleton") != std::string_view::npos) special = cid::GiantSkeleton;
        else if (n.find("Balloon") != std::string_view::npos && n.find("Skeleton") == std::string_view::npos) special = cid::Balloon;
        else if (n.find("HogRider") != std::string_view::npos) special = cid::HogRider;
        else if (n.find("Prince") != std::string_view::npos && n.find("Little") == std::string_view::npos) special = (n.find("Dark") != std::string_view::npos ? cid::DarkPrince : cid::Prince);
        else if (n.find("RamRider") != std::string_view::npos) special = cid::RamRider;
        else if (n.find("Golem") != std::string_view::npos && n.find("Ice") == std::string_view::npos && n.find("Elixir") == std::string_view::npos) special = cid::Golem;
        else if (n.find("LavaHound") != std::string_view::npos) special = cid::LavaHound;
        else if (n.find("GoblinDemolisher") != std::string_view::npos) special = cid::GoblinDemolisher;
        else if (n.find("Wallbreaker") != std::string_view::npos) special = cid::WallBreakers;
        else if (n.find("SkeletonBalloon") != std::string_view::npos) special = cid::SkeletonBarrel;
        else if (n.find("GoblinHut") != std::string_view::npos) special = cid::GoblinHut;
        else if (n.find("Tombstone") != std::string_view::npos) special = cid::Tombstone;
        else if (n.find("GoblinCage") != std::string_view::npos) special = cid::GoblinCage;
        else if (n.find("GoblinDrill") != std::string_view::npos) special = cid::GoblinDrill;
        else if (n.find("Witch") != std::string_view::npos && n.find("Mother") == std::string_view::npos && n.find("Dark") == std::string_view::npos) special = cid::Witch;
        else if (n.find("DarkWitch") != std::string_view::npos) special = cid::NightWitch;
        else if (n.find("Furnace") != std::string_view::npos) special = cid::Furnace;
        else if (n.find("Firecracker") != std::string_view::npos) special = cid::Firecracker;
        else if (n.find("ElectroDragon") != std::string_view::npos || n.find("electro_dragon") != std::string_view::npos) special = cid::ElectroDragon;
        else if (n.find("Valkyrie") != std::string_view::npos) special = cid::Valkyrie;
        else if (n.find("MegaKnight") != std::string_view::npos) special = cid::MegaKnight;
        else if (n.find("Wizard") != std::string_view::npos && n.find("Ice") == std::string_view::npos && n.find("Electro") == std::string_view::npos) special = cid::Wizard;
        else if (n.find("Bowler") != std::string_view::npos) special = cid::Bowler;
        else if (n.find("EliteArcher") != std::string_view::npos) special = cid::MagicArcher;
        else if (n.find("Ghost") != std::string_view::npos) special = cid::RoyalGhost;
        else if (n.find("BattleRam") != std::string_view::npos) special = cid::BattleRam;
        else if (n.find("Xbow") != std::string_view::npos) special = cid::Xbow;
        else if (n.find("Mortar") != std::string_view::npos) special = cid::Mortar;
        else if (n.find("ElixirCollector") != std::string_view::npos) special = cid::ElixirCollector;
        else if (n.find("Spirit") != std::string_view::npos) special = cid::IceSpirit;

        UnitProfile u = profile_from_stats(*st, 3.5, special);
        u.flying = cr::cards::airborne(n) || u.flying;
        if (e.entity_kind == "building") u.is_building = true;
        if (eff_hp > 0) u.hp = static_cast<double>(eff_hp);
        return u;
    }

    // Fallback for shared / spawned unit names
    UnitProfile u;
    u.flying = cr::cards::airborne(n);
    u.is_building = (e.entity_kind == "building");
    if (n.find("Skeleton") != std::string_view::npos && n.find("Dragon") == std::string_view::npos && n.find("Giant") == std::string_view::npos) {
        u.hp = 130.0; u.single_dmg = 130.0; u.hit_speed_s = 1.1; u.dps = 118.0;
        u.speed_ups = 2250.0; u.range = 600.0; u.elixir_value = 0.25;
    } else if (n.find("Bat") != std::string_view::npos) {
        u.hp = 130.0; u.single_dmg = 130.0; u.hit_speed_s = 1.2; u.dps = 108.0;
        u.speed_ups = 3000.0; u.range = 1200.0; u.flying = true; u.targets_air = true; u.elixir_value = 0.35;
    } else if (n.find("SpearGoblin") != std::string_view::npos) {
        u.hp = 212.0; u.single_dmg = 130.0; u.hit_speed_s = 1.6; u.dps = 81.0;
        u.speed_ups = 3000.0; u.range = 5000.0; u.targets_air = true; u.elixir_value = 0.55;
    } else if (n.find("GoblinBrawler") != std::string_view::npos || n.find("CageBrawler") != std::string_view::npos) {
        u.hp = 1800.0; u.single_dmg = 420.0; u.hit_speed_s = 1.1; u.dps = 380.0;
        u.speed_ups = 2250.0; u.range = 800.0; u.elixir_value = 3.0;
    } else if (n.find("Goblin") != std::string_view::npos) {
        u.hp = 323.0; u.single_dmg = 200.0; u.hit_speed_s = 1.1; u.dps = 182.0;
        u.speed_ups = 3000.0; u.range = 600.0; u.elixir_value = 0.55;
    } else if (n.find("Barbarian") != std::string_view::npos) {
        u.hp = 1145.0; u.single_dmg = 306.0; u.hit_speed_s = 1.4; u.dps = 218.0;
        u.speed_ups = 1500.0; u.range = 800.0; u.elixir_value = 1.0;
    } else if (n.find("LavaPup") != std::string_view::npos) {
        u.hp = 360.0; u.single_dmg = 140.0; u.hit_speed_s = 1.7; u.dps = 82.0;
        u.speed_ups = 2250.0; u.range = 2000.0; u.flying = true; u.targets_air = true; u.elixir_value = 0.5;
    } else if (n.find("Golemite") != std::string_view::npos && n.find("Ice") == std::string_view::npos) {
        u.hp = 1650.0; u.single_dmg = 110.0; u.hit_speed_s = 2.5; u.dps = 44.0;
        u.speed_ups = 1125.0; u.range = 800.0; u.buildings_only = true; u.death_damage = 200.0; u.death_radius = 2000.0; u.elixir_value = 1.5;
    } else if (n.find("ElixirGolem") != std::string_view::npos || n.find("ElixirBlob") != std::string_view::npos) {
        u.hp = 1100.0; u.single_dmg = 180.0; u.hit_speed_s = 1.1; u.dps = 160.0;
        u.speed_ups = 1125.0; u.range = 800.0; u.buildings_only = true; u.elixir_value = 0.7;
    } else if (n.find("RascalGirl") != std::string_view::npos) {
        u.hp = 486.0; u.single_dmg = 210.0; u.hit_speed_s = 1.0; u.dps = 210.0;
        u.speed_ups = 1500.0; u.range = 5000.0; u.targets_air = true; u.elixir_value = 1.2;
    } else if (n.find("Guardian") != std::string_view::npos) {
        u.hp = 2600.0; u.single_dmg = 340.0; u.hit_speed_s = 1.2; u.dps = 283.0;
        u.speed_ups = 1500.0; u.range = 1200.0; u.elixir_value = 3.0;
    } else if (n.find("Turret") != std::string_view::npos) {
        u.hp = 1200.0; u.single_dmg = 260.0; u.hit_speed_s = 0.8; u.dps = 325.0;
        u.speed_ups = 0.0; u.range = 5500.0; u.targets_air = true; u.is_building = true; u.elixir_value = 2.5;
    } else if (n.find("Egg") != std::string_view::npos) {
        u.hp = 380.0; u.dps = 0.0; u.speed_ups = 0.0; u.elixir_value = 3.5; // high kill priority!
    } else if (n.find("CursedHog") != std::string_view::npos || n.find("Hog") != std::string_view::npos) {
        u.hp = 1000.0; u.single_dmg = 110.0; u.hit_speed_s = 1.2; u.dps = 92.0;
        u.speed_ups = 3000.0; u.range = 800.0; u.buildings_only = true; u.elixir_value = 1.0;
    } else if (n.find("Spirit") != std::string_view::npos) {
        u.hp = 343.0; u.single_dmg = 220.0; u.hit_speed_s = 0.3; u.dps = 220.0;
        u.speed_ups = 3000.0; u.range = 2500.0; u.targets_air = true; u.is_spirit = true; u.splash_radius = 2000.0; u.elixir_value = 0.8;
    } else if (n.find("Recruit") != std::string_view::npos || n.find("DeliveryRecruit") != std::string_view::npos) {
        u.hp = 1275.0; u.single_dmg = 212.0; u.hit_speed_s = 1.3; u.dps = 163.0;
        u.speed_ups = 1500.0; u.range = 1600.0; u.elixir_value = 1.25;
    } else if (n.find("SkeletonWarrior") != std::string_view::npos) {
        u.hp = 530.0; u.single_dmg = 188.0; u.hit_speed_s = 1.0; u.dps = 188.0;
        u.speed_ups = 2250.0; u.range = 1600.0; u.elixir_value = 1.0;
    } else if (n.find("Broken") != std::string_view::npos || n.find("CannonCart") != std::string_view::npos) {
        u.hp = 1400.0; u.single_dmg = 323.0; u.hit_speed_s = 0.9; u.dps = 359.0;
        u.speed_ups = 0.0; u.range = 5500.0; u.is_building = true; u.elixir_value = 2.5;
    } else {
        // Reasonable generic fallback scaled by observed HP
        u.hp = eff_hp > 0 ? static_cast<double>(eff_hp) : (e.max_hitpoints ? static_cast<double>(*e.max_hitpoints) : 1000.0);
        u.dps = std::clamp(u.hp * 0.14, 90.0, 400.0);
        u.single_dmg = u.dps * 1.2;
        u.speed_ups = u.is_building ? 0.0 : 1500.0;
        u.range = u.is_building ? 5500.0 : 1600.0;
        u.targets_air = u.flying;
        u.elixir_value = std::clamp(u.hp / 700.0, 0.8, 5.0);
    }

    if (eff_hp > 0) u.hp = static_cast<double>(eff_hp);
    return u;
}

// Tower summary in own-coordinate frame
struct TowerState {
    bool own_king_alive = true;
    bool own_left_alive = true;
    bool own_right_alive = true;
    bool enemy_king_alive = true;
    bool enemy_left_alive = true;
    bool enemy_right_alive = true;

    double own_king_hp = 7728.0;
    double own_king_max_hp = 7728.0;
    double own_left_hp = 4858.0;
    double own_right_hp = 4858.0;
    double enemy_king_hp = 7728.0;
    double enemy_king_max_hp = 7728.0;
    double enemy_left_hp = 4858.0;
    double enemy_right_hp = 4858.0;

    bool own_king_awake = false;
    bool enemy_king_awake = false;

    int own_crowns = 0;
    int enemy_crowns = 0;

    double own_lane_hp(int lane) const { return lane == 0 ? own_left_hp : own_right_hp; }
    bool own_lane_alive(int lane) const { return lane == 0 ? own_left_alive : own_right_alive; }
    double enemy_lane_hp(int lane) const { return lane == 0 ? enemy_left_hp : enemy_right_hp; }
    bool enemy_lane_alive(int lane) const { return lane == 0 ? enemy_left_alive : enemy_right_alive; }

    double own_lowest_hp() const {
        double lo = 1e9;
        if (own_left_alive) lo = std::min(lo, own_left_hp);
        if (own_right_alive) lo = std::min(lo, own_right_hp);
        if (own_king_alive) lo = std::min(lo, own_king_hp);
        return lo;
    }
    double enemy_lowest_hp() const {
        double lo = 1e9;
        if (enemy_left_alive) lo = std::min(lo, enemy_left_hp);
        if (enemy_right_alive) lo = std::min(lo, enemy_right_hp);
        if (enemy_king_alive) lo = std::min(lo, enemy_king_hp);
        return lo;
    }
    int enemy_lowest_lane() const {
        if (enemy_left_alive && enemy_right_alive) {
            return enemy_left_hp <= enemy_right_hp ? 0 : 1;
        }
        if (enemy_left_alive) return 0;
        if (enemy_right_alive) return 1;
        return 0;
    }
};

inline TowerState extract_towers(const cr::Observation& obs) {
    TowerState ts;
    for (const auto& p : obs.players) {
        if (p.owner == obs.owner) ts.own_crowns = p.crowns;
        else ts.enemy_crowns = p.crowns;
    }
    for (const auto& t : obs.towers) {
        const bool is_own = (t.owner == obs.owner);
        const bool alive = t.active.value_or(true) && t.hitpoints.value_or(0) > 0;
        const double hp = alive ? static_cast<double>(t.hitpoints.value_or(0)) : 0.0;
        const double max_hp = static_cast<double>(t.max_hitpoints.value_or(t.tower_kind == "king" ? 7728 : 4858));
        if (t.tower_kind == "king") {
            if (is_own) { ts.own_king_alive = alive; ts.own_king_hp = hp; ts.own_king_max_hp = max_hp; }
            else { ts.enemy_king_alive = alive; ts.enemy_king_hp = hp; ts.enemy_king_max_hp = max_hp; }
        } else if (t.tower_kind == "princess_left") {
            if (is_own) { ts.own_left_alive = alive; ts.own_left_hp = hp; }
            else { ts.enemy_left_alive = alive; ts.enemy_left_hp = hp; }
        } else if (t.tower_kind == "princess_right") {
            if (is_own) { ts.own_right_alive = alive; ts.own_right_hp = hp; }
            else { ts.enemy_right_alive = alive; ts.enemy_right_hp = hp; }
        }
    }
    ts.own_king_awake = (!ts.own_left_alive || !ts.own_right_alive || ts.own_king_hp < ts.own_king_max_hp - 1.0);
    ts.enemy_king_awake = (!ts.enemy_left_alive || !ts.enemy_right_alive || ts.enemy_king_hp < ts.enemy_king_max_hp - 1.0);
    return ts;
}

struct HandCard {
    int slot = -1;
    cr::Id card_id = 0;
    int form_code = 0;
    double cost = 0.0;
    bool playable = false;
    CardRole role;
};

inline std::array<HandCard, cr::hand_size> extract_hand(const cr::Observation& obs) {
    std::array<HandCard, cr::hand_size> hand;
    for (int s = 0; s < cr::hand_size; ++s) {
        hand[s].slot = s;
        if (obs.placements[s]) {
            const auto& pl = *obs.placements[s];
            const cr::Id id = pl.effective_card_id.value_or(pl.visible_card_id.value_or(0));
            const int form = pl.form_code.value_or(0);
            const double cost = pl.effective_cost.value_or(
                cr::cards::find(id) ? static_cast<double>(cr::cards::find(id)->base_cost) : 3.0);
            hand[s].card_id = id;
            hand[s].form_code = form;
            hand[s].cost = cost;
            hand[s].playable = obs.hand_slots[s];
            hand[s].role = classify_card(id, form, cost);
        }
    }
    return hand;
}

}  // namespace bot
