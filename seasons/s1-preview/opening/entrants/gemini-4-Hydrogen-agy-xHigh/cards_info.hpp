#pragma once

#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace bot {

enum class Role : std::uint32_t {
    None            = 0,
    WinCon          = 1u << 0,
    BeatdownTank    = 1u << 1,
    FastWinCon      = 1u << 2,
    Siege           = 1u << 3,
    DirectTower     = 1u << 4,
    MiniTank        = 1u << 5,
    TankKiller      = 1u << 6,
    RangedSupport   = 1u << 7,
    Splash          = 1u << 8,
    Swarm           = 1u << 9,
    Cycle           = 1u << 10,
    DefBuilding     = 1u << 11,
    Spawner         = 1u << 12,
    Pump            = 1u << 13,
    SmallSpell      = 1u << 14,
    BigSpell        = 1u << 15,
    Reset           = 1u << 16,
    Knockback       = 1u << 17,
    AirUnit         = 1u << 18,
    AntiAir         = 1u << 19,
    BuildingsOnly   = 1u << 20,
    BacklineSnipe   = 1u << 21,
    PullHook        = 1u << 22,
    DeathBomb       = 1u << 23,
    HighDmgSingle   = 1u << 24,
    SpellTroop      = 1u << 25,
    AntiSwarm       = 1u << 26,
    GlassCannon     = 1u << 27,
    BridgeThreat    = 1u << 28,
    Spirit          = 1u << 29,
};

constexpr Role operator|(Role a, Role b) {
    return static_cast<Role>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr bool has_role(Role mask, Role flag) {
    return (static_cast<std::uint32_t>(mask) & static_cast<std::uint32_t>(flag)) != 0;
}

struct CardMeta {
    cr::Id id = 0;
    const char* name = "";
    cr::cards::Kind kind = cr::cards::Kind::troop;
    int cost = 3;
    int count = 1;
    int hp = 0;
    int total_hp = 0;
    int dps = 0;
    int burst_dmg = 0;
    int crown_dmg = 0;
    int range = 1200;
    int min_range = 0;
    int spell_radius = 0;
    int move_speed = 60;
    int hit_speed_ms = 1200;
    int deploy_ms = 1000;
    bool flying = false;
    bool targets_air = false;
    bool targets_ground = true;
    bool buildings_only = false;
    bool splash = false;
    bool is_building = false;
    bool is_spell = false;
    Role roles = Role::None;
    int spell_travel_ms = 400;
    bool hits_buildings = false;
};

struct UnitInfo {
    int hp = 600;
    int dps = 150;
    int burst = 150;
    int range = 1200;
    int move_speed = 60;
    int hit_speed_ms = 1200;
    bool flying = false;
    bool targets_air = false;
    bool targets_ground = true;
    bool buildings_only = false;
    bool splash = false;
    bool is_building = false;
    bool is_tank = false;
    bool is_swarm_member = false;
    bool is_spirit = false;
    bool is_charge = false;
    bool is_resettable = false;
    bool is_egiant = false;
    bool is_death_bomb = false;
    bool is_backline_dps = false;
    bool is_wincon = false;
    bool is_monk = false;
    bool is_sparky = false;
    bool is_spawner = false;
    bool is_pump = false;
    bool is_siege = false;
    bool is_ignored = false; // Zero-HP bombs, rage bottles, spectral ghosts, dummy riders
    int elixir_value_est = 3;
};

inline CardMeta get_card_meta(cr::Id card_id, int form_code = 0) {
    CardMeta m{};
    m.id = card_id;
    const auto* card = cr::cards::find(card_id);
    const auto* st = cr::cards::find_stats(card_id, form_code);
    if (!st && card) st = &card->stats;

    if (card) {
        m.name = card->name.data();
        m.kind = card->kind;
        m.cost = card->base_cost;
        m.crown_dmg = card->ranked_crown_damage;
        m.is_building = (card->kind == cr::cards::Kind::building);
        m.is_spell = (card->kind == cr::cards::Kind::spell);
    }
    if (st) {
        m.count = st->count.value_or(1);
        if (m.count < 1) m.count = 1;
        m.hp = st->ranked_hitpoints.value_or(0);
        m.burst_dmg = st->ranked_damage.value_or(0);
        m.hit_speed_ms = st->hit_speed_ms.value_or(1200);
        if (m.hit_speed_ms <= 0) m.hit_speed_ms = 1200;
        m.move_speed = st->move_speed.value_or(m.is_building ? 0 : 60);
        m.range = st->range.value_or(m.is_spell ? 0 : 1200);
        m.min_range = st->minimum_range.value_or(0);
        m.spell_radius = st->spell_radius.value_or(0);
        m.flying = st->flying.value_or(false);
        m.targets_air = st->targets_air.value_or(false);
        m.targets_ground = st->targets_ground.value_or(true);
        m.buildings_only = st->buildings_only.value_or(false);
        m.splash = st->splash.value_or(false);
        if (m.burst_dmg > 0 && !m.is_spell) {
            m.dps = (m.burst_dmg * 1000 / m.hit_speed_ms) * m.count;
        }
        m.total_hp = m.hp * m.count;
    }

    Role r = Role::None;
    switch (card_id) {
        case 26000000: // Knight
            r = r | Role::MiniTank | Role::BacklineSnipe;
            break;
        case 26000001: // Archer
            r = r | Role::RangedSupport | Role::GlassCannon;
            break;
        case 26000002: // Goblins
            r = r | Role::Swarm | Role::Cycle | Role::BacklineSnipe | Role::TankKiller;
            break;
        case 26000003: // Giant
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly;
            break;
        case 26000004: // Pekka
            r = r | Role::TankKiller | Role::HighDmgSingle | Role::BacklineSnipe | Role::MiniTank;
            break;
        case 26000005: // Minions
            r = r | Role::Swarm | Role::AirUnit | Role::AntiAir | Role::BacklineSnipe | Role::TankKiller;
            break;
        case 26000006: // Balloon
            r = r | Role::WinCon | Role::FastWinCon | Role::AirUnit | Role::BuildingsOnly | Role::DeathBomb;
            m.dps = 511;
            break;
        case 26000007: // Witch
            r = r | Role::RangedSupport | Role::Splash | Role::GlassCannon | Role::AntiSwarm;
            m.dps += 200;
            break;
        case 26000008: // Barbarians
            r = r | Role::Swarm | Role::TankKiller | Role::BacklineSnipe;
            break;
        case 26000009: // Golem
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly;
            m.total_hp += 3320; // 2 Golemites (1660 each)
            m.deploy_ms = 3000;
            break;
        case 26000010: // Skeletons
            r = r | Role::Swarm | Role::Cycle;
            break;
        case 26000011: // Valkyrie
            r = r | Role::MiniTank | Role::Splash | Role::AntiSwarm | Role::BacklineSnipe;
            break;
        case 26000012: // SkeletonArmy
            r = r | Role::Swarm | Role::TankKiller | Role::BacklineSnipe;
            if (form_code == 1) m.total_hp += 400;
            break;
        case 26000013: // Bomber
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::GlassCannon | Role::Cycle;
            break;
        case 26000014: // Musketeer
            r = r | Role::RangedSupport | Role::GlassCannon | Role::HighDmgSingle;
            break;
        case 26000015: // BabyDragon
            r = r | Role::RangedSupport | Role::Splash | Role::AirUnit | Role::AntiSwarm | Role::MiniTank;
            break;
        case 26000016: // Prince
            r = r | Role::MiniTank | Role::TankKiller | Role::HighDmgSingle | Role::BacklineSnipe | Role::BridgeThreat;
            m.dps = 500;
            break;
        case 26000017: // Wizard
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::GlassCannon;
            break;
        case 26000018: // MiniPekka
            r = r | Role::MiniTank | Role::TankKiller | Role::HighDmgSingle | Role::BacklineSnipe;
            break;
        case 26000019: // SpearGoblins
            r = r | Role::Swarm | Role::Cycle | Role::RangedSupport;
            break;
        case 26000020: // GiantSkeleton
            r = r | Role::MiniTank | Role::DeathBomb | Role::AntiSwarm;
            break;
        case 26000021: // HogRider
            r = r | Role::WinCon | Role::FastWinCon | Role::BuildingsOnly | Role::BridgeThreat;
            break;
        case 26000023: // IceWizard
            r = r | Role::RangedSupport | Role::Splash | Role::Knockback | Role::AntiSwarm;
            break;
        case 26000024: // RoyalGiant
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly | Role::HighDmgSingle;
            break;
        case 26000025: // SkeletonWarriors (Guards: 130 HP + shield)
            r = r | Role::Swarm | Role::BacklineSnipe | Role::TankKiller;
            m.hp = 380;
            m.total_hp = 3 * 380;
            break;
        case 26000026: // Princess
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::GlassCannon;
            break;
        case 26000027: // DarkPrince
            r = r | Role::MiniTank | Role::Splash | Role::AntiSwarm | Role::BacklineSnipe | Role::BridgeThreat;
            m.total_hp += 400;
            break;
        case 26000029: // LavaHound
            r = r | Role::WinCon | Role::BeatdownTank | Role::AirUnit | Role::BuildingsOnly;
            m.total_hp += 2058; // 6 Lava Pups (343 each)
            break;
        case 26000030: // IceSpirit (SINGLE-USE! Fix fake 583 DPS!)
            m.dps = 45;
            m.burst_dmg = 175;
            m.total_hp = 343;
            r = r | Role::Cycle | Role::Reset | Role::Knockback | Role::AntiSwarm | Role::Spirit;
            break;
        case 26000031: // FireSpirit (SINGLE-USE! Fix fake 1143 DPS!)
            m.dps = 85;
            m.burst_dmg = 343;
            m.total_hp = 343;
            r = r | Role::Cycle | Role::Splash | Role::AntiSwarm | Role::Spirit;
            break;
        case 26000032: // Miner
            r = r | Role::WinCon | Role::DirectTower | Role::MiniTank | Role::BacklineSnipe;
            break;
        case 26000033: // ZapMachine (Sparky)
            r = r | Role::RangedSupport | Role::Splash | Role::TankKiller | Role::HighDmgSingle | Role::WinCon | Role::GlassCannon;
            m.dps = 531;
            break;
        case 26000034: // Bowler
            r = r | Role::MiniTank | Role::RangedSupport | Role::Splash | Role::Knockback | Role::AntiSwarm;
            break;
        case 26000035: // RageBarbarian (Lumberjack)
            r = r | Role::MiniTank | Role::TankKiller | Role::BacklineSnipe | Role::BridgeThreat | Role::HighDmgSingle;
            break;
        case 26000036: // BattleRam
            r = r | Role::WinCon | Role::FastWinCon | Role::BuildingsOnly | Role::BridgeThreat;
            m.total_hp += 2290;
            m.dps = 450;
            break;
        case 26000037: // InfernoDragon
            r = r | Role::TankKiller | Role::AirUnit | Role::AntiAir | Role::HighDmgSingle;
            m.dps = 650;
            break;
        case 26000038: // IceGolem
            r = r | Role::MiniTank | Role::Cycle | Role::BuildingsOnly | Role::Knockback;
            break;
        case 26000039: // MegaMinion
            r = r | Role::AirUnit | Role::AntiAir | Role::TankKiller | Role::BacklineSnipe;
            break;
        case 26000040: // BlowdartGoblin
            r = r | Role::RangedSupport | Role::GlassCannon;
            break;
        case 26000041: // GoblinGang (3 stab + 3 spear)
            m.count = 6;
            m.total_hp = 3 * 323 + 3 * 212;
            m.dps = 3 * 181 + 3 * 81;
            m.targets_air = true;
            m.targets_ground = true;
            r = r | Role::Swarm | Role::TankKiller | Role::AntiAir | Role::BacklineSnipe;
            break;
        case 26000042: // ElectroWizard
            r = r | Role::RangedSupport | Role::Reset | Role::Knockback | Role::GlassCannon | Role::AntiSwarm;
            m.dps = 208;
            break;
        case 26000043: // AngryBarbarians (2 Elite Barbs!)
            m.count = 2;
            m.total_hp = 2 * 2143;
            m.dps = 2 * 437;
            r = r | Role::TankKiller | Role::HighDmgSingle | Role::BacklineSnipe | Role::BridgeThreat | Role::MiniTank;
            break;
        case 26000044: // Hunter (10 pellets close up!)
            m.dps = 609;
            m.burst_dmg = 1340;
            r = r | Role::RangedSupport | Role::TankKiller | Role::HighDmgSingle | Role::Splash | Role::AntiSwarm;
            break;
        case 26000046: // Assassin (Bandit)
            r = r | Role::MiniTank | Role::BacklineSnipe | Role::BridgeThreat;
            m.dps = 360;
            break;
        case 26000047: // RoyalRecruits (6 shielded!)
            m.count = 6;
            m.hp = 1220;
            m.total_hp = 6 * 1220;
            m.dps = 6 * 163;
            r = r | Role::Swarm | Role::MiniTank | Role::TankKiller;
            break;
        case 26000048: // DarkWitch (Night Witch)
            r = r | Role::MiniTank | Role::AntiAir | Role::TankKiller;
            m.targets_air = true;
            m.dps += 260;
            break;
        case 26000049: // Bats
            r = r | Role::Swarm | Role::AirUnit | Role::AntiAir | Role::Cycle | Role::TankKiller | Role::BacklineSnipe;
            break;
        case 26000050: // Ghost
            r = r | Role::MiniTank | Role::Splash | Role::AntiSwarm | Role::BacklineSnipe | Role::BridgeThreat;
            break;
        case 26000051: // RamRider
            r = r | Role::WinCon | Role::FastWinCon | Role::BuildingsOnly | Role::Knockback | Role::BridgeThreat;
            m.targets_air = true;
            m.dps = 420;
            break;
        case 26000052: // MiniZapMachine (Zappies)
            r = r | Role::RangedSupport | Role::Reset | Role::Knockback | Role::TankKiller;
            break;
        case 26000053: // Rascals (1 boy 2928 + 2 girls 417)
            m.count = 3;
            m.total_hp = 2928 + 2 * 417;
            m.dps = 231 + 2 * 180;
            m.targets_air = true;
            r = r | Role::MiniTank | Role::RangedSupport | Role::AntiAir;
            break;
        case 26000054: // MovingCannon (Cannon Cart: 2891 + 2891 broken!)
            m.total_hp = 2891 + 2200;
            r = r | Role::RangedSupport | Role::TankKiller | Role::MiniTank;
            break;
        case 26000055: // MegaKnight
            r = r | Role::MiniTank | Role::Splash | Role::AntiSwarm | Role::BacklineSnipe | Role::Knockback | Role::WinCon;
            m.burst_dmg = 850;
            break;
        case 26000056: // SkeletonBalloon
            m.total_hp += 7 * 130;
            m.dps = 450;
            r = r | Role::WinCon | Role::FastWinCon | Role::AirUnit | Role::BuildingsOnly | Role::Swarm;
            break;
        case 26000057: // DartBarrell (Flying Machine)
            r = r | Role::RangedSupport | Role::AirUnit | Role::GlassCannon;
            break;
        case 26000058: // Wallbreakers (Kamikaze, NOT defender!)
            m.dps = 0;
            m.burst_dmg = 964;
            r = r | Role::WinCon | Role::FastWinCon | Role::BuildingsOnly | Role::Cycle | Role::BridgeThreat;
            break;
        case 26000059: // RoyalHogs
            r = r | Role::WinCon | Role::FastWinCon | Role::BuildingsOnly | Role::BridgeThreat;
            if (form_code == 1) {
                m.flying = true;
                r = r | Role::AirUnit;
            }
            break;
        case 26000060: // GoblinGiant
            m.dps += 160;
            m.targets_air = true;
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly;
            break;
        case 26000061: // Fisherman
            r = r | Role::MiniTank | Role::PullHook | Role::Knockback;
            break;
        case 26000062: // EliteArcher (Magic Archer)
            r = r | Role::RangedSupport | Role::Splash | Role::GlassCannon | Role::AntiSwarm;
            break;
        case 26000063: // ElectroDragon
            r = r | Role::RangedSupport | Role::AirUnit | Role::Reset | Role::AntiSwarm | Role::Splash;
            break;
        case 26000064: // Firecracker
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::GlassCannon;
            m.dps = 220;
            break;
        case 26000065: // MightyMiner
            r = r | Role::MiniTank | Role::TankKiller | Role::HighDmgSingle;
            m.dps = 700;
            break;
        case 26000067: // ElixirGolem (2507 + 2*1218 + 4*576)
            m.total_hp = 2507 + 2436 + 2304;
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly;
            break;
        case 26000068: // BattleHealer
            r = r | Role::MiniTank | Role::RangedSupport;
            break;
        case 26000072: // ArcherQueen
            r = r | Role::RangedSupport | Role::TankKiller | Role::HighDmgSingle | Role::GlassCannon;
            break;
        case 26000074: // GoldenKnight
            r = r | Role::MiniTank | Role::AntiSwarm | Role::BacklineSnipe | Role::BridgeThreat;
            break;
        case 26000077: // Monk
            r = r | Role::MiniTank | Role::BacklineSnipe | Role::HighDmgSingle;
            break;
        case 26000080: // SkeletonDragons
            r = r | Role::RangedSupport | Role::Splash | Role::AirUnit | Role::AntiSwarm | Role::GlassCannon;
            break;
        case 26000083: // WitchMother
            r = r | Role::RangedSupport | Role::GlassCannon | Role::AntiSwarm;
            break;
        case 26000084: // ElectroSpirit (SINGLE-USE! Fix fake 530 DPS!)
            m.dps = 40;
            m.burst_dmg = 159;
            m.total_hp = 343;
            r = r | Role::Cycle | Role::Reset | Role::Knockback | Role::AntiSwarm | Role::Spirit;
            break;
        case 26000085: // ElectroGiant
            r = r | Role::WinCon | Role::BeatdownTank | Role::BuildingsOnly | Role::AntiSwarm | Role::Reset;
            m.dps = 260;
            break;
        case 26000087: // Phoenix
            r = r | Role::AirUnit | Role::AntiAir | Role::TankKiller | Role::MiniTank | Role::BacklineSnipe;
            break;
        case 26000093: // LittlePrince
            r = r | Role::RangedSupport | Role::GlassCannon | Role::TankKiller;
            m.dps = 280;
            break;
        case 26000095: // GoblinDemolisher
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::DeathBomb;
            break;
        case 26000102: // Berserker
            r = r | Role::MiniTank | Role::Cycle | Role::BacklineSnipe | Role::TankKiller;
            break;
        case 26000107: // MinionGiant
            r = r | Role::WinCon | Role::BeatdownTank | Role::AirUnit | Role::BuildingsOnly;
            break;
        case 27000010: // FirespiritHut (Reworked Furnace - moving troop!)
            m.is_building = false;
            m.move_speed = 60;
            m.dps = 168 + 110;
            r = r | Role::RangedSupport | Role::Splash | Role::AntiSwarm | Role::GlassCannon;
            break;
        case 28000016: // HealSpirit (SINGLE-USE! Fix fake 583 DPS!)
            m.is_spell = false;
            m.dps = 35;
            m.burst_dmg = 175;
            m.total_hp = 343;
            r = r | Role::Cycle | Role::AntiSwarm | Role::Spirit;
            break;

        // --- Buildings ---
        case 27000000: // Cannon
            r = r | Role::DefBuilding | Role::TankKiller;
            break;
        case 27000001: // GoblinHut
            m.dps = 240;
            r = r | Role::DefBuilding | Role::Spawner | Role::AntiAir | Role::AntiSwarm;
            break;
        case 27000002: // Mortar
            r = r | Role::WinCon | Role::Siege | Role::DefBuilding | Role::Splash | Role::AntiSwarm;
            break;
        case 27000003: // InfernoTower
            m.dps = 1150;
            r = r | Role::DefBuilding | Role::TankKiller | Role::AntiAir | Role::HighDmgSingle;
            break;
        case 27000004: // BombTower
            r = r | Role::DefBuilding | Role::Splash | Role::AntiSwarm | Role::DeathBomb;
            break;
        case 27000006: // Tesla
            r = r | Role::DefBuilding | Role::TankKiller | Role::AntiAir;
            break;
        case 27000007: // ElixirCollector
            r = r | Role::Pump;
            break;
        case 27000008: // Xbow
            r = r | Role::WinCon | Role::Siege | Role::DefBuilding;
            break;
        case 27000009: // Tombstone
            m.dps = 180;
            r = r | Role::DefBuilding | Role::Spawner | Role::TankKiller;
            break;
        case 27000012: // GoblinCage
            m.dps = 300;
            m.total_hp += 1791;
            r = r | Role::DefBuilding | Role::Spawner | Role::TankKiller;
            break;
        case 27000013: // GoblinDrill
            m.is_building = true;
            m.dps = 420;
            r = r | Role::WinCon | Role::DirectTower | Role::DefBuilding;
            break;

        // --- Spells ---
        case 28000000: // Fireball
            m.burst_dmg = 1100;
            m.crown_dmg = 253;
            m.spell_radius = 2500;
            m.spell_travel_ms = 650;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Splash | Role::Knockback | Role::AntiAir | Role::AntiSwarm;
            break;
        case 28000001: // Arrows
            m.burst_dmg = 588;
            m.crown_dmg = 120;
            m.spell_radius = 3500;
            m.spell_travel_ms = 750;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::AntiAir | Role::AntiSwarm;
            break;
        case 28000002: // Rage
            m.burst_dmg = 280;
            m.crown_dmg = 73;
            m.spell_radius = 3000;
            m.spell_travel_ms = 200;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = false;
            r = r | Role::SmallSpell | Role::Splash | Role::AntiSwarm | Role::AntiAir;
            break;
        case 28000003: // Rocket
            m.burst_dmg = 2372;
            m.crown_dmg = 546;
            m.spell_radius = 2000;
            m.spell_travel_ms = 1400;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Splash | Role::Knockback | Role::AntiAir | Role::AntiSwarm;
            break;
        case 28000004: // GoblinBarrel
            m.is_spell = true;
            m.spell_radius = 1500;
            m.spell_travel_ms = 1100;
            m.crown_dmg = 0;
            r = r | Role::WinCon | Role::DirectTower | Role::SpellTroop;
            break;
        case 28000005: // Freeze
            m.burst_dmg = 237;
            m.crown_dmg = 61;
            m.spell_radius = 3000;
            m.spell_travel_ms = 150;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Splash | Role::Reset | Role::AntiSwarm | Role::AntiAir;
            break;
        case 28000007: // Lightning
            m.burst_dmg = 1689;
            m.crown_dmg = 423;
            m.spell_radius = 3500;
            m.spell_travel_ms = 350;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Reset | Role::AntiAir;
            break;
        case 28000008: // Zap
            m.burst_dmg = 306;
            m.crown_dmg = 77;
            m.spell_radius = 2500;
            m.spell_travel_ms = 150;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::Reset | Role::AntiAir | Role::AntiSwarm | Role::Cycle;
            break;
        case 28000009: // Poison
            m.burst_dmg = 1152;
            m.crown_dmg = 264;
            m.spell_radius = 3500;
            m.spell_travel_ms = 250;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Splash | Role::AntiAir | Role::AntiSwarm;
            break;
        case 28000010: // Graveyard
            m.is_spell = true;
            m.spell_radius = 4000;
            m.spell_travel_ms = 1500;
            m.crown_dmg = 0;
            r = r | Role::WinCon | Role::DirectTower | Role::SpellTroop;
            break;
        case 28000011: // Log
            m.burst_dmg = 429;
            m.crown_dmg = 56;
            m.spell_radius = 1950;
            m.spell_travel_ms = 550;
            m.targets_air = false; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::Knockback | Role::AntiSwarm | Role::Cycle;
            break;
        case 28000012: // Tornado
            m.burst_dmg = 135;
            m.crown_dmg = 40;
            m.spell_radius = 5500;
            m.spell_travel_ms = 100;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = false;
            r = r | Role::SmallSpell | Role::Splash | Role::Knockback | Role::AntiAir | Role::AntiSwarm;
            break;
        case 28000014: // Earthquake
            m.burst_dmg = 380;
            m.crown_dmg = 234;
            m.spell_radius = 3500;
            m.spell_travel_ms = 200;
            m.targets_air = false; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::BigSpell | Role::Splash | Role::AntiSwarm;
            break;
        case 28000015: // BarbLog
            m.burst_dmg = 343;
            m.crown_dmg = 0;
            m.spell_radius = 1300;
            m.spell_travel_ms = 450;
            m.targets_air = false; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::AntiSwarm | Role::MiniTank | Role::BacklineSnipe | Role::SpellTroop | Role::Cycle;
            break;
        case 28000017: // Snowball
            m.burst_dmg = 286;
            m.crown_dmg = 72;
            m.spell_radius = 2500;
            m.spell_travel_ms = 650;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::Knockback | Role::AntiAir | Role::AntiSwarm | Role::Cycle;
            break;
        case 28000018: // RoyalDelivery
            m.burst_dmg = 613;
            m.crown_dmg = 0;
            m.spell_radius = 3000;
            m.spell_travel_ms = 3000;
            m.targets_air = true; m.targets_ground = true; m.hits_buildings = true;
            r = r | Role::SmallSpell | Role::Splash | Role::AntiAir | Role::AntiSwarm | Role::MiniTank | Role::BacklineSnipe | Role::SpellTroop;
            break;
        default:
            break;
    }

    if (m.targets_air && !m.is_spell) r = r | Role::AntiAir;
    if (m.flying) r = r | Role::AirUnit;
    if (m.buildings_only) r = r | Role::BuildingsOnly;
    if (m.splash) r = r | Role::Splash;
    if (m.cost <= 2 && !m.is_spell && !has_role(r, Role::WinCon)) r = r | Role::Cycle;

    m.roles = r;
    return m;
}

inline UnitInfo classify_entity(const cr::Entity& e) {
    UnitInfo u{};
    const std::string_view nm = e.name;
    u.flying = cr::cards::airborne(nm);
    u.is_building = (e.entity_kind == "building");

    // Zero-HP dummy/bomb/rage entities discovered in S1 replays!
    if (nm == "BalloonBomb" || nm == "BalloonHero_Bomb" || nm == "GiantSkeletonBomb" ||
        nm == "RageBarbarianBottle" || nm == "RageBarbarianBottleEvo" || nm == "RageBottle" ||
        nm == "SkeletonContainerNew" || nm == "SkeletonArmy_EV1_Spectral" ||
        nm == "GoblinDummy" || nm == "SpearGoblin_Dummy" ||
        nm == "SpearGoblinGiant" || nm == "SpearGoblinGiant_EV1" ||
        nm == "IceWizardHeroFloatingCube") {
        u.is_ignored = true;
        u.hp = 0; u.dps = 0; u.elixir_value_est = 0;
        return u;
    }
    if (u.is_building && e.max_hitpoints.value_or(1) <= 0) {
        u.is_ignored = true;
        u.hp = 0; u.dps = 0; u.elixir_value_est = 0;
        return u;
    }

    if (const auto* st = cr::cards::find_by_unit(nm)) {
        u.hp = st->ranked_hitpoints.value_or(600);
        int dmg = st->ranked_damage.value_or(150);
        int hs = st->hit_speed_ms.value_or(1200);
        if (hs <= 0) hs = 1200;
        u.burst = dmg;
        u.dps = dmg * 1000 / hs;
        u.hit_speed_ms = hs;
        u.range = st->range.value_or(1200);
        u.move_speed = st->move_speed.value_or(u.is_building ? 0 : 60);
        u.targets_air = st->targets_air.value_or(false);
        u.targets_ground = st->targets_ground.value_or(true);
        u.buildings_only = st->buildings_only.value_or(false);
        u.splash = st->splash.value_or(false);
        u.flying = u.flying || st->flying.value_or(false);
    }

    // Spirits: single-use burst, NOT sustained DPS!
    if (nm == "IceSpirits" || nm == "IceSpirits_EV1") {
        u.hp = 343; u.dps = 45; u.burst = 175; u.range = 2500; u.move_speed = 120;
        u.targets_air = true; u.splash = true; u.is_spirit = true; u.elixir_value_est = 1;
    } else if (nm == "FireSpirits") {
        u.hp = 343; u.dps = 80; u.burst = 343; u.range = 2500; u.move_speed = 120;
        u.targets_air = true; u.splash = true; u.is_spirit = true; u.elixir_value_est = 1;
    } else if (nm == "ElectroSpirit") {
        u.hp = 343; u.dps = 40; u.burst = 159; u.range = 2500; u.move_speed = 120;
        u.targets_air = true; u.is_spirit = true; u.elixir_value_est = 1;
    } else if (nm == "HealSpirit") {
        u.hp = 343; u.dps = 35; u.burst = 175; u.range = 2500; u.move_speed = 120;
        u.targets_air = true; u.splash = true; u.is_spirit = true; u.elixir_value_est = 1;
    } else if (nm == "Skeleton" || nm == "Skeleton_EV1" || nm == "SkeletonArmy_EV1_Soldier" ||
               nm == "Graveyard_rework_Skeleton") {
        u.hp = 130; u.dps = 118; u.burst = 130; u.range = 500; u.move_speed = 90;
        u.targets_air = false; u.targets_ground = true; u.is_swarm_member = true; u.elixir_value_est = 0;
    } else if (nm == "SkeletonArmy_EV1_General") {
        u.hp = 130; u.dps = 130; u.burst = 130; u.range = 500; u.move_speed = 90;
        u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "SkeletonTrooper") {
        u.hp = 756; u.dps = 180; u.burst = 180; u.range = 1000; u.move_speed = 60;
        u.elixir_value_est = 1;
    } else if (nm == "Goblin_Stab" || nm == "Goblin" || nm == "BarrelGoblin") {
        u.hp = 323; u.dps = 181; u.burst = 200; u.range = 500; u.move_speed = 120;
        u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "SpearGoblin") {
        u.hp = 212; u.dps = 81; u.burst = 130; u.range = 5000; u.move_speed = 120;
        u.targets_air = true; u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "Barbarian" || nm == "Barbarian_EV1") {
        u.hp = 1145; u.dps = 218; u.burst = 306; u.range = 700; u.move_speed = 60;
        u.elixir_value_est = 1;
    } else if (nm == "AngryBarbarian" || nm == "AngryBarbarian_EV1" || nm == "AngryBarbarian_EV1_2") {
        u.hp = 2143; u.dps = 437; u.burst = 613; u.range = 1200; u.move_speed = 90;
        u.elixir_value_est = 3;
    } else if (nm == "Bat" || nm == "Bat_EV1") {
        u.hp = (nm == "Bat_EV1") ? 196 : 130; u.dps = 108; u.burst = 130; u.range = 1200; u.move_speed = 120;
        u.flying = true; u.targets_air = true; u.is_swarm_member = true; u.elixir_value_est = 0;
    } else if (nm == "Minion") {
        u.hp = 368; u.dps = 142; u.burst = 171; u.range = 2500; u.move_speed = 90;
        u.flying = true; u.targets_air = true; u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "LavaPups") {
        u.hp = 343; u.dps = 110; u.range = 1600; u.move_speed = 60;
        u.flying = true; u.targets_air = true; u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "Golemite") {
        u.hp = 1660; u.dps = 70; u.range = 750; u.move_speed = 45;
        u.buildings_only = true; u.is_tank = true; u.elixir_value_est = 1;
    } else if (nm == "ElixirGolem1" || nm == "ElixirGolem2" || nm == "ElixirGolem4") {
        u.buildings_only = true; u.is_wincon = true;
        u.is_tank = (nm == "ElixirGolem1");
        u.dps = (nm == "ElixirGolem1") ? 367 : (nm == "ElixirGolem2" ? 180 : 90);
        u.move_speed = 45;
        u.elixir_value_est = (nm == "ElixirGolem1") ? 3 : 1;
    } else if (nm == "RascalBoy") {
        u.hp = 2928; u.dps = 231; u.is_tank = true; u.elixir_value_est = 3;
    } else if (nm == "RascalGirl") {
        u.hp = 417; u.dps = 180; u.range = 5000; u.targets_air = true; u.is_backline_dps = true;
        u.is_swarm_member = true; u.elixir_value_est = 1;
    } else if (nm == "Recruit" || nm == "Recruit_EV1" || nm == "DeliveryRecruit") {
        u.hp = 875; u.dps = 163; u.range = 1600; u.move_speed = 60; u.elixir_value_est = 1;
    } else if (nm == "RoyalHog" || nm == "RoyalHog_EV1" || nm == "RoyalHog_EV1_Grounded") {
        u.hp = 1337; u.dps = 98; u.move_speed = 120; u.buildings_only = true; u.is_wincon = true;
        u.flying = (nm == "RoyalHog_EV1"); u.elixir_value_est = 2;
    } else if (nm == "Wallbreaker" || nm == "Wallbreaker_EV1") {
        u.hp = 527; u.dps = 380; u.burst = 482; u.move_speed = 120; u.buildings_only = true;
        u.is_wincon = true; u.elixir_value_est = 1;
    } else if (nm == "GoblinBrawler" || nm == "GoblinCage_EV1_GoblinBrawler") {
        u.hp = 1791; u.dps = 300; u.move_speed = 90; u.range = 1200; u.elixir_value_est = 2;
    } else if (nm == "SkeletonWarrior") {
        u.hp = 130; u.dps = 188; u.range = 1600; u.move_speed = 90; u.elixir_value_est = 1;
    } else if (nm == "ChampionGuard" || nm == "Guardian") {
        u.hp = 2556; u.dps = 240; u.range = 1200; u.move_speed = 60; u.is_tank = true; u.elixir_value_est = 3;
    } else if (nm == "Turret" || nm == "MusketeerTurret" || nm.find("Turret") != std::string_view::npos) {
        u.hp = 900; u.dps = 320; u.range = 5500; u.targets_air = true; u.is_building = true;
        u.is_backline_dps = true; u.elixir_value_est = 2;
    } else if (nm == "HogRider") {
        u.hp = 2711; u.dps = 317; u.move_speed = 120; u.buildings_only = true; u.is_wincon = true; u.elixir_value_est = 4;
    } else if (nm == "RamRider") {
        u.hp = 2822; u.dps = 320; u.move_speed = 90; u.buildings_only = true; u.is_wincon = true; u.is_charge = true; u.is_resettable = true; u.elixir_value_est = 5;
    } else if (nm == "BattleRam" || nm == "BattleRam_EV1") {
        u.hp = 1546; u.dps = 420; u.move_speed = 90; u.buildings_only = true; u.is_wincon = true; u.is_charge = true; u.is_resettable = true; u.elixir_value_est = 4;
    } else if (nm == "Balloon" || nm == "BalloonHero") {
        u.hp = 2678; u.dps = 511; u.burst = 1022; u.move_speed = 60; u.buildings_only = true; u.flying = true; u.is_wincon = true; u.is_death_bomb = true; u.elixir_value_est = 5;
    } else if (nm == "SkeletonBalloon" || nm == "SkeletonBalloon_EV1") {
        u.buildings_only = true; u.flying = true; u.is_wincon = true; u.dps = 300; u.elixir_value_est = 3;
    } else if (nm == "Giant") {
        u.is_tank = true; u.buildings_only = true; u.is_wincon = true; u.elixir_value_est = 5;
    } else if (nm == "Golem") {
        u.is_tank = true; u.buildings_only = true; u.is_wincon = true; u.elixir_value_est = 8;
    } else if (nm == "LavaHound") {
        u.is_tank = true; u.buildings_only = true; u.flying = true; u.is_wincon = true; u.elixir_value_est = 7;
    } else if (nm == "RoyalGiant" || nm == "RoyalGiant_EV1") {
        u.is_tank = true; u.buildings_only = true; u.is_wincon = true; u.range = 5000; u.elixir_value_est = 6;
    } else if (nm == "ElectroGiant" || nm == "ElectroGiant_EV1") {
        u.is_tank = true; u.buildings_only = true; u.is_wincon = true; u.is_egiant = true; u.splash = true; u.elixir_value_est = 7;
    } else if (nm == "GoblinGiant" || nm == "GoblinGiant_EV1") {
        u.is_tank = true; u.buildings_only = true; u.is_wincon = true; u.elixir_value_est = 6;
    } else if (nm == "MinionGiant") {
        u.is_tank = true; u.buildings_only = true; u.flying = true; u.is_wincon = true; u.range = 4000; u.elixir_value_est = 4;
    } else if (nm == "GiantSkeleton") {
        u.is_tank = true; u.is_death_bomb = true; u.elixir_value_est = 6;
    } else if (nm == "Pekka" || nm == "Pekka_EV1") {
        u.is_tank = true; u.dps = 747; u.burst = 1345; u.elixir_value_est = 7;
    } else if (nm == "MegaKnight" || nm == "MegaKnight_EV1") {
        u.is_tank = true; u.splash = true; u.is_wincon = true; u.elixir_value_est = 7;
    } else if (nm == "ZapMachine") {
        u.is_sparky = true; u.is_resettable = true; u.splash = true; u.is_backline_dps = true; u.dps = 531; u.burst = 2126; u.elixir_value_est = 6;
    } else if (nm == "MiniZapMachine") {
        u.hp = 846; u.dps = 82; u.range = 4500; u.targets_air = true; u.is_backline_dps = true; u.elixir_value_est = 2;
    } else if (nm == "InfernoDragon" || nm == "InfernoDragon_EV1") {
        u.is_resettable = true; u.flying = true; u.targets_air = true; u.dps = 600; u.elixir_value_est = 4;
    } else if (nm == "InfernoTower") {
        u.is_resettable = true; u.is_building = true; u.targets_air = true; u.dps = 1000; u.elixir_value_est = 5;
    } else if (nm == "MightyMiner") {
        u.is_resettable = true; u.is_tank = true; u.dps = 650; u.elixir_value_est = 4;
    } else if (nm == "Prince") {
        u.is_charge = true; u.is_resettable = true; u.is_tank = true; u.dps = 480; u.elixir_value_est = 5;
    } else if (nm == "DarkPrince" || nm == "DarkPrinceHero" || nm == "DarkPrinceHero_Walking" || nm == "DarkPrinceHero_Mount") {
        u.is_charge = (nm != "DarkPrinceHero_Walking"); u.is_resettable = u.is_charge; u.splash = true; u.elixir_value_est = 3;
    } else if (nm == "Monk") {
        u.is_monk = true; u.is_tank = true; u.elixir_value_est = 5;
    } else if (nm == "Xbow") {
        u.is_siege = true; u.is_building = true; u.is_wincon = true; u.range = 11500; u.dps = 245; u.elixir_value_est = 6;
    } else if (nm == "Mortar" || nm == "Mortar_EV1") {
        u.is_siege = true; u.is_building = true; u.is_wincon = true; u.splash = true; u.range = 11500; u.dps = 90; u.elixir_value_est = 4;
    } else if (nm == "ElixirCollector") {
        u.is_pump = true; u.is_building = true; u.dps = 0; u.elixir_value_est = 6;
    } else if (nm == "GoblinHut_Rework") {
        u.is_spawner = true; u.is_building = true; u.targets_air = true; u.dps = 220; u.elixir_value_est = 4;
    } else if (nm == "Tombstone") {
        u.is_spawner = true; u.is_building = true; u.dps = 120; u.elixir_value_est = 3;
    } else if (nm == "GoblinCage" || nm == "GoblinCage_EV1_TEMPNAME") {
        u.is_spawner = true; u.is_building = true; u.dps = 180; u.elixir_value_est = 4;
    } else if (nm == "GoblinDrillDig" || nm == "GoblinDrill_EV1_Dig" || nm == "GoblinDrill") {
        u.is_spawner = true; u.is_building = true; u.is_wincon = true; u.dps = 400; u.elixir_value_est = 4;
    } else if (nm == "Furnace_rework" || nm == "Furnace_EV1") {
        u.is_building = false; u.is_backline_dps = true; u.targets_air = true; u.splash = true; u.range = 5500; u.move_speed = 60; u.dps = 240; u.elixir_value_est = 4;
    } else if (nm == "Wizard" || nm == "Wizard_EV1" || nm == "WizardHero_air") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.elixir_value_est = 5;
    } else if (nm == "Witch" || nm == "Witch_EV1") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.dps = 380; u.elixir_value_est = 5;
    } else if (nm == "WitchMother") {
        u.is_backline_dps = true; u.targets_air = true; u.elixir_value_est = 4;
    } else if (nm == "Musketeer" || nm == "Musketeer_EV1" || nm == "MusketeerHero") {
        u.is_backline_dps = true; u.targets_air = true; u.elixir_value_est = 4;
    } else if (nm == "ElectroWizard" || nm == "ElectroWizardHero") {
        u.is_backline_dps = true; u.targets_air = true; u.elixir_value_est = 4;
    } else if (nm == "IceWizard" || nm == "IceWizardHero") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.elixir_value_est = 3;
    } else if (nm == "IceWizardHero_IceCube") {
        u.hp = 425; u.dps = 0; u.is_building = false; u.elixir_value_est = 0;
    } else if (nm == "EliteArcher" || nm == "EliteArcherHero") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.range = 7000; u.elixir_value_est = 4;
    } else if (nm == "Firecracker" || nm == "Firecracker_EV1") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.dps = 200; u.elixir_value_est = 3;
    } else if (nm == "BlowdartGoblin") {
        u.is_backline_dps = true; u.targets_air = true; u.range = 6500; u.elixir_value_est = 3;
    } else if (nm == "Princess") {
        u.is_backline_dps = true; u.splash = true; u.targets_air = true; u.range = 9000; u.elixir_value_est = 3;
    } else if (nm == "DartBarrell") {
        u.is_backline_dps = true; u.flying = true; u.targets_air = true; u.range = 6000; u.elixir_value_est = 4;
    } else if (nm == "ArcherQueen") {
        u.is_backline_dps = true; u.targets_air = true; u.dps = 350; u.elixir_value_est = 5;
    } else if (nm == "LittlePrince") {
        u.is_backline_dps = true; u.targets_air = true; u.dps = 280; u.elixir_value_est = 3;
    } else if (nm == "Bomber") {
        u.is_backline_dps = true; u.splash = true; u.elixir_value_est = 2;
    } else if (nm == "Bowler" || nm == "BowlerHero") {
        u.is_tank = true; u.splash = true; u.range = 4000; u.elixir_value_est = 5;
    } else if (nm == "BabyDragon" || nm == "BabyDragon_EV1") {
        u.splash = true; u.flying = true; u.targets_air = true; u.elixir_value_est = 4;
    } else if (nm == "SkeletonDragon") {
        u.splash = true; u.flying = true; u.targets_air = true; u.is_backline_dps = true; u.elixir_value_est = 2;
    } else if (nm == "ElectroDragon" || nm == "electro_dragon_ev1") {
        u.splash = true; u.flying = true; u.targets_air = true; u.is_backline_dps = true; u.elixir_value_est = 5;
    } else if (nm == "Phoenix" || nm == "PhoenixNoRespawn") {
        u.flying = true; u.targets_air = true; u.elixir_value_est = 4;
    } else if (nm == "PhoenixEgg") {
        u.hp = 507; u.dps = 0; u.flying = false; u.elixir_value_est = 2;
    } else if (nm == "MegaMinion" || nm == "MegaMinionHero") {
        u.flying = true; u.targets_air = true; u.elixir_value_est = 3;
    } else if (nm == "Hunter") {
        u.targets_air = true; u.splash = true; u.dps = 500; u.elixir_value_est = 4;
    } else if (nm == "Miner") {
        u.is_wincon = true; u.elixir_value_est = 3;
    } else if (nm == "Knight" || nm == "Knight_EV1" || nm == "KnightHero") {
        u.is_tank = true; u.elixir_value_est = 3;
    } else if (nm == "Valkyrie" || nm == "ValkyrieHero") {
        u.is_tank = true; u.splash = true; u.elixir_value_est = 4;
    } else if (nm == "MiniPekka" || nm == "MiniPekkaHero") {
        u.dps = 753; u.burst = 1206; u.elixir_value_est = 4;
    } else if (nm == "RageBarbarian" || nm == "RageBarbarian_EV1") {
        u.dps = 511; u.move_speed = 120; u.elixir_value_est = 4;
    } else if (nm == "GoblinDemolisher") {
        u.splash = true; u.is_death_bomb = true; u.is_backline_dps = true; u.elixir_value_est = 4;
    } else if (nm == "Cannon" || nm == "Cannon_EV1") {
        u.is_building = true; u.dps = 323; u.elixir_value_est = 3;
    } else if (nm == "Tesla" || nm == "Tesla_EV1") {
        u.is_building = true; u.targets_air = true; u.dps = 319; u.elixir_value_est = 4;
    } else if (nm == "BombTower") {
        u.is_building = true; u.splash = true; u.is_death_bomb = true; u.dps = 197; u.elixir_value_est = 4;
    } else if (nm == "Archer" || nm == "Archer_EV1") {
        u.targets_air = true; u.is_backline_dps = true; u.elixir_value_est = 2;
    } else if (nm == "Ghost" || nm == "Ghost_EV1") {
        u.splash = true; u.elixir_value_est = 3;
    } else if (nm == "DarkWitch") {
        u.dps = 450; u.elixir_value_est = 4;
    } else if (nm == "BattleHealer") {
        u.is_tank = true; u.elixir_value_est = 4;
    } else if (nm == "GoldenKnight") {
        u.is_tank = true; u.elixir_value_est = 4;
    } else if (nm == "MovingCannon" || nm == "BrokenCannon") {
        u.is_tank = true; u.is_backline_dps = true; u.dps = 359; u.elixir_value_est = 4;
        if (nm == "BrokenCannon") u.is_building = true;
    }

    if (e.max_hitpoints && *e.max_hitpoints > 0) {
        u.hp = *e.max_hitpoints;
    }
    if (u.hp >= 2400 && !u.is_building) {
        u.is_tank = true;
    }
    return u;
}

}  // namespace bot
