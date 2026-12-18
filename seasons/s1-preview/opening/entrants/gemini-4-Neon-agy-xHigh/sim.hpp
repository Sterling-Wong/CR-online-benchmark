#pragma once

#include "state.hpp"
#include "tracker.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bot {

struct SimUnit {
    bool alive = false;
    bool is_own = true;
    bool is_tower = false;
    int tower_idx = -1; // 0:ownK, 1:ownL, 2:ownR, 3:enK, 4:enL, 5:enR

    double x = 0.0;
    double y = 0.0; // own-frame y [0..32000]
    double hp = 0.0;
    double max_hp = 1.0;
    double dps = 0.0;
    double single_dmg = 0.0;
    double speed_ups = 0.0;
    double range = 1200.0;
    double min_range = 0.0;
    double splash_radius = 0.0;

    bool flying = false;
    bool targets_air = false;
    bool targets_ground = true;
    bool buildings_only = false;
    bool is_building = false;
    bool is_inferno = false;
    bool is_spirit = false;
    bool is_suicide_wincon = false;
    bool is_egiant = false;
    bool is_pump = false;
    bool is_ranged_siege = false;

    double death_damage = 0.0;
    double death_radius = 0.0;
    int death_spawn_type = 0; // 0:none, 1:golemites, 2:lavapups, 3:barbs, 4:skels, 5:brawler
    double elixir_value = 1.0;

    double deploy_s = 0.0;
    double freeze_s = 0.0;
    double slow_s = 0.0;
    double rage_s = 0.0;
    double ramp_s = 0.0;
    int target_idx = -1;
    double lifetime_decay_dps = 0.0;
    bool river_jumper = false;
};

struct SimSpell {
    bool active = false;
    bool is_own = true;
    cr::Id card_id = 0;
    int form_code = 0;
    double x = 0.0;
    double y = 0.0;
    double radius = 2500.0;
    double delay_s = 0.5;
    double duration_s = 0.0; // >0 for DoT / Graveyard / Tornado
    double total_troop_dmg = 0.0;
    double total_crown_dmg = 0.0;
    double building_mult = 1.0; // Earthquake = 3.0x on buildings
    bool hits_air = true;
    bool hits_ground = true;
    bool is_lightning = false;
    bool is_freeze = false;
    bool is_rage = false;
    bool is_tornado = false;
    bool is_barrel = false;
    bool is_graveyard = false;
    bool is_log = false;
    bool is_barblog = false;
    bool is_delivery = false;
    bool is_snowball = false;
    bool is_zap = false;
    bool triggered = false;
    double elapsed_s = 0.0;
    double spawn_accum = 0.0;
};

struct SimState {
    static constexpr int kMaxUnits = 72;
    static constexpr int kMaxSpells = 8;

    std::array<SimUnit, kMaxUnits> units{};
    int num_units = 0;
    std::array<SimSpell, kMaxSpells> spells{};
    int num_spells = 0;

    bool own_king_awake = false;
    bool enemy_king_awake = false;

    // Initial tower HP snapshot for delta evaluation
    std::array<double, 6> init_tower_hp{};
    std::array<bool, 6> init_tower_alive{};
    bool init_own_king_awake = false;
    bool init_enemy_king_awake = false;

    int add_unit(const SimUnit& u) {
        if (num_units >= kMaxUnits) return -1;
        units[num_units] = u;
        return num_units++;
    }

    int add_spell(const SimSpell& sp) {
        if (num_spells >= kMaxSpells) return -1;
        spells[num_spells] = sp;
        return num_spells++;
    }
};

struct SimEvalWeights {
    double own_tower_dmg_w = 1.25;
    double enemy_tower_dmg_w = 1.00;
    double low_tower_bonus_w = 0.35;
    double own_crown_loss_pen = 4800.0;
    double enemy_crown_gain_bon = 4200.0;
    double king_kill_bon = 15000.0;
    double surviving_own_elixir_w = 295.0;   // Near-full value for surviving counterpush defenders!
    double surviving_enemy_elixir_w = 345.0; // Killing enemy threats is always top priority
    double enemy_king_wake_pen = 360.0;
    double own_king_wake_bon = 420.0;
    double spent_elixir_w = 315.0;           // Slight edge for elixir-in-hand without taxing 4-7 elixir cards!
    int target_lane = 0;
    bool overtime = false;
    bool tiebreaker_soon = false;
    int crown_diff = 0;
};

inline bool is_river_jumper_name(std::string_view n) {
    return n.find("HogRider") != std::string_view::npos ||
           n.find("RoyalHog") != std::string_view::npos ||
           n.find("RamRider") != std::string_view::npos ||
           n.find("Prince") != std::string_view::npos ||
           n.find("MegaKnight") != std::string_view::npos ||
           n.find("Bandit") != std::string_view::npos;
}

inline int death_spawn_code_for_name(std::string_view n) {
    if (n.find("Golem") != std::string_view::npos && n.find("Golemite") == std::string_view::npos &&
        n.find("Ice") == std::string_view::npos && n.find("Elixir") == std::string_view::npos) return 1;
    if (n.find("LavaHound") != std::string_view::npos) return 2;
    if (n.find("BattleRam") != std::string_view::npos) return 3;
    if (n.find("SkeletonBalloon") != std::string_view::npos) return 4;
    if (n.find("GoblinCage") != std::string_view::npos) return 5;
    return 0;
}

inline int death_spawn_code_for_id(cr::Id id) {
    if (id == cid::Golem) return 1;
    if (id == cid::LavaHound) return 2;
    if (id == cid::BattleRam) return 3;
    if (id == cid::SkeletonBarrel) return 4;
    if (id == cid::GoblinCage) return 5;
    return 0;
}

inline double deploy_delay_for_card(cr::Id id) {
    switch (id) {
    case cid::Xbow:
    case cid::Mortar: return 3.5;
    case cid::Golem: return 3.0;
    case cid::RoyalDelivery: return 2.6;
    case cid::GoblinDrill: return 1.8;
    case cid::Miner: return 1.5;
    default: return 1.0;
    }
}

inline void inject_card_into_sim(SimState& st, bool is_own, cr::Id card_id, int form_code,
                                 double x, double own_y, double extra_delay_s = 0.35) {
    const auto* c = cr::cards::find(card_id);
    const auto* stats = cr::cards::find_stats(card_id, form_code);
    if (!stats && c) stats = &c->stats;
    const double cost = c ? static_cast<double>(c->base_cost) : 3.0;
    const CardRole role = classify_card(card_id, form_code, cost);

    // Handle spells
    if (role.is_spell) {
        SimSpell sp;
        sp.active = true;
        sp.is_own = is_own;
        sp.card_id = card_id;
        sp.form_code = form_code;
        sp.x = x;
        sp.y = own_y;
        sp.radius = role.spell_radius;
        sp.delay_s = role.spell_delay_s + extra_delay_s;
        sp.total_troop_dmg = role.spell_troop_dmg;
        sp.total_crown_dmg = role.spell_crown_dmg;
        sp.hits_air = true;
        sp.hits_ground = true;

        if (card_id == cid::Log) {
            sp.is_log = true; sp.hits_air = false; sp.radius = 2200.0;
        } else if (card_id == cid::BarbLog) {
            sp.is_barblog = true; sp.hits_air = false; sp.radius = 1600.0;
        } else if (card_id == cid::RoyalDelivery) {
            sp.is_delivery = true;
        } else if (card_id == cid::Poison) {
            sp.duration_s = 7.5;
        } else if (card_id == cid::Earthquake) {
            sp.duration_s = 3.0; sp.hits_air = false; sp.building_mult = 3.0;
        } else if (card_id == cid::Lightning) {
            sp.is_lightning = true;
        } else if (card_id == cid::Freeze) {
            sp.is_freeze = true; sp.total_troop_dmg = 237.0;
        } else if (card_id == cid::Rage) {
            sp.is_rage = true; sp.duration_s = 4.5;
        } else if (card_id == cid::Tornado) {
            sp.is_tornado = true; sp.duration_s = 1.0;
        } else if (card_id == cid::GoblinBarrel) {
            sp.is_barrel = true;
        } else if (card_id == cid::Graveyard) {
            sp.is_graveyard = true; sp.duration_s = 8.5;
        } else if (card_id == cid::Snowball) {
            sp.is_snowball = true;
        } else if (card_id == cid::Zap) {
            sp.is_zap = true;
        }
        st.add_spell(sp);
        return;
    }

    // Handle troops & buildings
    UnitProfile prof;
    int count = 1;
    if (stats) {
        prof = profile_from_stats(*stats, cost, card_id);
        count = std::max(1, stats->count.value_or(1));
    }
    if (card_id == cid::SkeletonArmy) count = 10; // cap cluster count for sim speed while preserving DPS
    if (card_id == cid::GoblinGang) count = 5;
    if (card_id == cid::Rascals) count = 3;
    if (card_id == cid::RoyalRecruits) count = 6;
    if (card_id == cid::Barbarians) count = 5;
    if (card_id == cid::RoyalHogs) count = 4;
    if (card_id == cid::Zappies) count = 3;
    if (card_id == cid::Guards) count = 3;
    if (card_id == cid::Bats) count = 5;
    if (card_id == cid::Skeletons) count = 3;
    if (card_id == cid::Goblins) count = 4;
    if (card_id == cid::SpearGoblins) count = 3;
    if (card_id == cid::Minions) count = 3;
    if (card_id == cid::Archer || card_id == cid::EliteBarbs || card_id == cid::WallBreakers ||
        card_id == cid::SkeletonDragons) count = 2;

    // Limit swarm representation to max 6 units with scaled DPS/HP to keep kMaxUnits comfortable
    int sim_count = count;
    double scale = 1.0;
    if (card_id == cid::SkeletonArmy) { sim_count = 6; scale = 15.0 / 6.0; }

    for (int i = 0; i < sim_count; ++i) {
        SimUnit u;
        u.alive = true;
        u.is_own = is_own;
        u.is_tower = false;

        // Formation offsets
        double ox = 0.0, oy = 0.0;
        if (card_id == cid::RoyalRecruits) {
            // Horizontal spread across the arena!
            ox = (-2.5 + i) * 2600.0;
        } else if (sim_count == 2) {
            ox = (i == 0 ? -650.0 : 650.0);
        } else if (sim_count > 2) {
            const double ang = 6.283185 * i / sim_count;
            ox = std::cos(ang) * 700.0;
            oy = std::sin(ang) * 500.0;
        }

        u.x = std::clamp(x + ox, 500.0, 17500.0);
        u.y = std::clamp(own_y + oy, 500.0, 31500.0);

        // Special mixed cards
        if (card_id == cid::GoblinGang && i >= 3) {
            // Spear goblins in back
            u.hp = 212.0; u.max_hp = 212.0; u.dps = 81.0; u.single_dmg = 130.0;
            u.speed_ups = 3000.0; u.range = 5000.0; u.targets_air = true; u.targets_ground = true;
            u.elixir_value = 0.55;
            u.y = std::clamp(u.y + (is_own ? -700.0 : 700.0), 500.0, 31500.0);
        } else if (card_id == cid::Rascals && i >= 1) {
            // Rascal girls behind Rascal boy
            u.hp = 486.0; u.max_hp = 486.0; u.dps = 210.0; u.single_dmg = 210.0;
            u.speed_ups = 1500.0; u.range = 5000.0; u.targets_air = true; u.targets_ground = true;
            u.elixir_value = 1.25;
            u.y = std::clamp(u.y + (is_own ? -1100.0 : 1100.0), 500.0, 31500.0);
        } else {
            u.hp = prof.hp * scale;
            u.max_hp = u.hp;
            u.dps = prof.dps * scale;
            u.single_dmg = prof.single_dmg * scale;
            u.speed_ups = prof.speed_ups;
            u.range = prof.range;
            u.min_range = prof.min_range;
            u.splash_radius = prof.splash_radius;
            u.flying = prof.flying;
            u.targets_air = prof.targets_air;
            u.targets_ground = prof.targets_ground;
            u.buildings_only = prof.buildings_only;
            u.is_building = prof.is_building;
            u.is_inferno = prof.is_inferno;
            u.is_spirit = prof.is_spirit;
            u.is_suicide_wincon = prof.is_suicide_wincon;
            u.is_egiant = prof.is_egiant;
            u.death_damage = prof.death_damage;
            u.death_radius = prof.death_radius;
            u.death_spawn_type = death_spawn_code_for_id(card_id);
            u.elixir_value = std::max(0.25, cost / static_cast<double>(sim_count));

            // Evo / Hero combat boost
            if (form_code == 1) {
                u.hp *= 1.15;
                u.max_hp = u.hp;
                u.dps *= 1.22;
                if (card_id == cid::Wizard) { u.hp += 600.0; u.max_hp = u.hp; } // Evo Wizard shield!
                if (card_id == cid::Knight) { u.hp *= 1.20; u.max_hp = u.hp; } // Evo Knight dmg reduction!
                if (card_id == cid::ElectroDragon) { u.dps *= 1.25; u.splash_radius = 2500.0; }
                if (card_id == cid::WallBreakers) { u.hp *= 1.25; u.dps *= 1.35; }
            }
            // Shielded units
            if (card_id == cid::Guards) { u.hp += 400.0; u.max_hp = u.hp; }
            if (card_id == cid::DarkPrince) { u.hp += 450.0; u.max_hp = u.hp; }
            if (card_id == cid::RoyalRecruits) { u.hp += 400.0; u.max_hp = u.hp; }
            if (card_id == cid::CannonCart) { u.hp += 1100.0; u.max_hp = u.hp; }
            if (card_id == cid::GoblinGiant) { u.dps += 170.0; u.targets_air = true; } // spear gobs on back!
            if (card_id == cid::MegaKnight && i == 0) {
                // Spawn stomp damage simulated as instant spell
                SimSpell stomp;
                stomp.active = true; stomp.is_own = is_own; stomp.x = u.x; stomp.y = u.y;
                stomp.radius = 2200.0; stomp.delay_s = extra_delay_s + 0.9;
                stomp.total_troop_dmg = 860.0; stomp.total_crown_dmg = 0.0;
                stomp.hits_air = false; stomp.hits_ground = true;
                st.add_spell(stomp);
            }
            if (card_id == cid::ElectroWizard && i == 0) {
                SimSpell z;
                z.active = true; z.is_own = is_own; z.x = u.x; z.y = u.y;
                z.radius = 2500.0; z.delay_s = extra_delay_s + 0.85;
                z.total_troop_dmg = 306.0; z.total_crown_dmg = 0.0;
                z.hits_air = true; z.hits_ground = true; z.is_zap = true;
                st.add_spell(z);
            }
        }

        u.is_pump = (card_id == cid::ElixirCollector);
        u.is_ranged_siege = (card_id == cid::Xbow || card_id == cid::Mortar);
        u.deploy_s = deploy_delay_for_card(card_id) + extra_delay_s;
        if (u.is_building) {
            u.lifetime_decay_dps = u.max_hp / (card_id == cid::ElixirCollector ? 65.0 : 30.0);
        }
        if (card_id == cid::HogRider || card_id == cid::RoyalHogs || card_id == cid::RamRider ||
            card_id == cid::Prince || card_id == cid::DarkPrince || card_id == cid::MegaKnight ||
            card_id == cid::Bandit) {
            u.river_jumper = true;
        }
        st.add_unit(u);
    }
}

inline SimState build_sim_state(const cr::Observation& obs, const TowerState& ts,
                                const OpponentTracker& tracker) {
    SimState st;
    st.own_king_awake = ts.own_king_awake;
    st.enemy_king_awake = ts.enemy_king_awake;
    st.init_own_king_awake = ts.own_king_awake;
    st.init_enemy_king_awake = ts.enemy_king_awake;

    // Indices 0..5 are ALWAYS the 6 towers
    auto add_tower = [&](int idx, bool is_own, bool alive, double x, double y,
                         double hp, double max_hp, bool is_king) {
        SimUnit t;
        t.alive = alive;
        t.is_own = is_own;
        t.is_tower = true;
        t.tower_idx = idx;
        t.x = x;
        t.y = y;
        t.hp = alive ? hp : 0.0;
        t.max_hp = max_hp;
        t.dps = is_king ? 200.0 : 250.0;
        t.single_dmg = is_king ? 200.0 : 200.0;
        t.range = 8500.0; // effective center-to-center range
        t.targets_air = true;
        t.targets_ground = true;
        t.is_building = true;
        st.units[idx] = t;
        st.init_tower_hp[idx] = t.hp;
        st.init_tower_alive[idx] = alive;
    };

    add_tower(0, true,  ts.own_king_alive,     kCenterX,    kOwnKingY,      ts.own_king_hp,     ts.own_king_max_hp, true);
    add_tower(1, true,  ts.own_left_alive,     kLeftLaneX,  kOwnPrincessY,  ts.own_left_hp,     4858.0, false);
    add_tower(2, true,  ts.own_right_alive,    kRightLaneX, kOwnPrincessY,  ts.own_right_hp,    4858.0, false);
    add_tower(3, false, ts.enemy_king_alive,   kCenterX,    kEnemyKingY,    ts.enemy_king_hp,   ts.enemy_king_max_hp, true);
    add_tower(4, false, ts.enemy_left_alive,   kLeftLaneX,  kEnemyPrincessY,ts.enemy_left_hp,   4858.0, false);
    add_tower(5, false, ts.enemy_right_alive,  kRightLaneX, kEnemyPrincessY,ts.enemy_right_hp,  4858.0, false);
    st.num_units = 6;

    // Add live board entities
    for (const auto& e : obs.entities) {
        if (!e.position) continue;
        const int hp_val = entity_effective_hp(e);
        if (hp_val <= 0) continue;

        const UnitProfile prof = resolve_entity_profile(e);
        SimUnit u;
        u.alive = true;
        u.is_own = (e.owner == obs.owner);
        u.is_tower = false;
        u.x = static_cast<double>((*e.position)[0]);
        u.y = static_cast<double>(obs.own_y((*e.position)[1]));
        u.hp = static_cast<double>(hp_val);
        u.max_hp = std::max(u.hp, static_cast<double>(e.max_hitpoints.value_or(hp_val)));
        u.dps = prof.dps;
        u.single_dmg = prof.single_dmg;
        u.speed_ups = prof.speed_ups;
        u.range = prof.range;
        u.min_range = prof.min_range;
        u.splash_radius = prof.splash_radius;
        u.flying = prof.flying;
        u.targets_air = prof.targets_air;
        u.targets_ground = prof.targets_ground;
        u.buildings_only = prof.buildings_only;
        u.is_building = prof.is_building;
        u.is_inferno = prof.is_inferno;
        u.is_spirit = prof.is_spirit;
        u.is_suicide_wincon = prof.is_suicide_wincon;
        u.is_egiant = prof.is_egiant;
        u.is_pump = (e.name.find("ElixirCollector") != std::string::npos);
        u.is_ranged_siege = (e.name.find("Xbow") != std::string::npos || e.name.find("Mortar") != std::string::npos);
        u.death_damage = prof.death_damage;
        u.death_radius = prof.death_radius;
        u.death_spawn_type = death_spawn_code_for_name(e.name);
        u.elixir_value = prof.elixir_value;
        u.river_jumper = is_river_jumper_name(e.name);

        if (e.deployment_runtime && !e.deployment_runtime->complete.value_or(true)) {
            u.deploy_s = static_cast<double>(e.deployment_runtime->remaining_native_ms.value_or(500)) / 1000.0;
        }
        if (u.is_building) {
            u.lifetime_decay_dps = u.max_hp / (u.is_pump ? 65.0 : 30.0);
        }
        st.add_unit(u);
    }

    // Add tracked burrowed / stealth enemy ghosts (GoblinBarrel / Miner / Drill!)
    for (const auto& g : tracker.ghosts) {
        if (g.card_id == cid::Miner || g.card_id == cid::GoblinDrill || g.card_id == cid::GoblinBarrel) {
            bool found = false;
            for (int i = 6; i < st.num_units; ++i) {
                if (!st.units[i].is_own && dist2(st.units[i].x, st.units[i].y, g.x, g.own_y) < 1800.0 * 1800.0) {
                    found = true; break;
                }
            }
            if (!found) {
                // Once revealed, GoblinBarrel lands almost immediately (~0.25s)!
                const double gdelay = (g.card_id == cid::GoblinBarrel) ? 0.20 : 0.45;
                inject_card_into_sim(st, false, g.card_id, 0, g.x, g.own_y, gdelay);
            }
        }
    }

    // Inject our own pending_actions so we don't double-react!
    for (const auto& pa : obs.pending_actions) {
        if (pa.owner != obs.owner) continue;
        if (pa.kind == "play_card" && pa.card_id && pa.target_grid) {
            const int col = (*pa.target_grid)[0];
            const int own_r = obs.own_row((*pa.target_grid)[1]);
            const double rem_s = std::max(0.05, static_cast<double>(pa.expected_execution_tick - obs.tick) * 0.05);
            inject_card_into_sim(st, true, *pa.card_id, 0, cell_x(col), cell_own_y(own_r), rem_s);
        }
    }

    return st;
}

inline void handle_unit_death(SimState& st, int idx) {
    SimUnit& dead = st.units[idx];
    if (!dead.alive) return;
    dead.alive = false;
    dead.hp = 0.0;

    if (dead.is_tower) {
        if (dead.tower_idx == 1 || dead.tower_idx == 2) st.own_king_awake = true;
        if (dead.tower_idx == 4 || dead.tower_idx == 5) st.enemy_king_awake = true;
        return;
    }

    // Death splash damage (Giant Skeleton, Balloon, Golem, Demolisher, SkelBarrel)
    if (dead.death_damage > 0.0 && dead.death_radius > 0.0) {
        const double r2 = dead.death_radius * dead.death_radius;
        for (int j = 0; j < st.num_units; ++j) {
            SimUnit& o = st.units[j];
            if (!o.alive || o.is_own == dead.is_own) continue;
            if (dist2(dead.x, dead.y, o.x, o.y) <= r2) {
                o.hp -= dead.death_damage;
                if (o.is_tower && o.tower_idx == 0) st.own_king_awake = true;
                if (o.is_tower && o.tower_idx == 3) st.enemy_king_awake = true;
            }
        }
    }

    // Death spawns
    if (dead.death_spawn_type == 1) { // 2 Golemites
        for (int k = 0; k < 2; ++k) {
            SimUnit g;
            g.alive = true; g.is_own = dead.is_own;
            g.x = std::clamp(dead.x + (k == 0 ? -500.0 : 500.0), 500.0, 17500.0);
            g.y = dead.y; g.hp = 1650.0; g.max_hp = 1650.0; g.dps = 44.0; g.single_dmg = 110.0;
            g.speed_ups = 1125.0; g.range = 800.0; g.buildings_only = true;
            g.death_damage = 200.0; g.death_radius = 2000.0; g.elixir_value = 1.2;
            st.add_unit(g);
        }
    } else if (dead.death_spawn_type == 2) { // Lava Pups (4 condensed)
        for (int k = 0; k < 4; ++k) {
            SimUnit p;
            p.alive = true; p.is_own = dead.is_own;
            p.x = std::clamp(dead.x + ((k & 1) ? 600.0 : -600.0), 500.0, 17500.0);
            p.y = std::clamp(dead.y + ((k & 2) ? 600.0 : -600.0), 500.0, 31500.0);
            p.hp = 360.0; p.max_hp = 360.0; p.dps = 120.0; p.single_dmg = 140.0;
            p.speed_ups = 2250.0; p.range = 2000.0; p.flying = true; p.targets_air = true;
            p.elixir_value = 0.7;
            st.add_unit(p);
        }
    } else if (dead.death_spawn_type == 3) { // 2 Barbarians from BattleRam
        for (int k = 0; k < 2; ++k) {
            SimUnit b;
            b.alive = true; b.is_own = dead.is_own;
            b.x = std::clamp(dead.x + (k == 0 ? -500.0 : 500.0), 500.0, 17500.0);
            b.y = dead.y; b.hp = 1145.0; b.max_hp = 1145.0; b.dps = 218.0; b.single_dmg = 306.0;
            b.speed_ups = 1500.0; b.range = 800.0; b.elixir_value = 1.0;
            st.add_unit(b);
        }
    } else if (dead.death_spawn_type == 4) { // Skeletons from SkeletonBarrel (4 condensed)
        for (int k = 0; k < 4; ++k) {
            SimUnit s;
            s.alive = true; s.is_own = dead.is_own;
            s.x = std::clamp(dead.x + ((k & 1) ? 600.0 : -600.0), 500.0, 17500.0);
            s.y = std::clamp(dead.y + ((k & 2) ? 600.0 : -600.0), 500.0, 31500.0);
            s.hp = 230.0; s.max_hp = 230.0; s.dps = 210.0; s.single_dmg = 130.0;
            s.speed_ups = 2250.0; s.range = 600.0; s.elixir_value = 0.4;
            st.add_unit(s);
        }
    } else if (dead.death_spawn_type == 5) { // Brawler from GoblinCage
        SimUnit b;
        b.alive = true; b.is_own = dead.is_own;
        b.x = dead.x; b.y = dead.y; b.hp = 1800.0; b.max_hp = 1800.0;
        b.dps = 380.0; b.single_dmg = 420.0; b.speed_ups = 2250.0; b.range = 800.0;
        b.elixir_value = 2.8;
        st.add_unit(b);
    }
}

inline void step_spells(SimState& st, double dt) {
    for (int i = 0; i < st.num_spells; ++i) {
        SimSpell& sp = st.spells[i];
        if (!sp.active) continue;
        if (sp.delay_s > 0.0) {
            sp.delay_s -= dt;
            if (sp.delay_s > 0.0) continue;
        }

        const double r2 = sp.radius * sp.radius;

        if (sp.is_barrel) {
            // Spawn 3 Goblins around landing point
            for (int k = 0; k < 3; ++k) {
                SimUnit g;
                g.alive = true; g.is_own = sp.is_own;
                const double ang = 2.0944 * k;
                g.x = std::clamp(sp.x + std::cos(ang) * 900.0, 500.0, 17500.0);
                g.y = std::clamp(sp.y + std::sin(ang) * 900.0, 500.0, 31500.0);
                g.hp = 323.0; g.max_hp = 323.0; g.dps = 182.0; g.single_dmg = 200.0;
                g.speed_ups = 3000.0; g.range = 600.0; g.deploy_s = 0.7; g.elixir_value = 1.0;
                st.add_unit(g);
            }
            sp.active = false;
            continue;
        }

        if (sp.is_graveyard) {
            sp.elapsed_s += dt;
            sp.spawn_accum += dt;
            if (sp.spawn_accum >= 0.55) {
                sp.spawn_accum -= 0.55;
                SimUnit sk;
                sk.alive = true; sk.is_own = sp.is_own;
                const double ang = sp.elapsed_s * 2.7;
                sk.x = std::clamp(sp.x + std::cos(ang) * 1900.0, 500.0, 17500.0);
                sk.y = std::clamp(sp.y + std::sin(ang) * 1900.0, 500.0, 31500.0);
                sk.hp = 130.0; sk.max_hp = 130.0; sk.dps = 130.0; sk.single_dmg = 130.0;
                sk.speed_ups = 2250.0; sk.range = 600.0; sk.deploy_s = 0.45; sk.elixir_value = 0.3;
                st.add_unit(sk);
            }
            if (sp.elapsed_s >= sp.duration_s) sp.active = false;
            continue;
        }

        if (sp.is_lightning) {
            // Pick up to 3 highest-HP enemies in radius
            std::array<int, 3> best{-1, -1, -1};
            std::array<double, 3> best_hp{-1.0, -1.0, -1.0};
            for (int j = 0; j < st.num_units; ++j) {
                const SimUnit& o = st.units[j];
                if (!o.alive || o.is_own == sp.is_own) continue;
                if (dist2(sp.x, sp.y, o.x, o.y) > r2) continue;
                for (int k = 0; k < 3; ++k) {
                    if (o.hp > best_hp[k]) {
                        for (int m = 2; m > k; --m) { best[m] = best[m - 1]; best_hp[m] = best_hp[m - 1]; }
                        best[k] = j; best_hp[k] = o.hp;
                        break;
                    }
                }
            }
            for (int k = 0; k < 3; ++k) {
                if (best[k] >= 0) {
                    SimUnit& o = st.units[best[k]];
                    o.hp -= o.is_tower ? sp.total_crown_dmg : sp.total_troop_dmg;
                    o.freeze_s = std::max(o.freeze_s, 0.5);
                    if (o.is_tower && o.tower_idx == 0) st.own_king_awake = true;
                    if (o.is_tower && o.tower_idx == 3) st.enemy_king_awake = true;
                }
            }
            sp.active = false;
            continue;
        }

        if (sp.is_log || sp.is_barblog) {
            // Sweeps forward from cast position
            const double dir = sp.is_own ? 1.0 : -1.0;
            const double len = sp.is_log ? 10100.0 : 4500.0;
            const double half_w = sp.is_log ? 1950.0 : 1300.0;
            const double y_lo = std::min(sp.y, sp.y + dir * len);
            const double y_hi = std::max(sp.y, sp.y + dir * len);
            for (int j = 0; j < st.num_units; ++j) {
                SimUnit& o = st.units[j];
                if (!o.alive || o.is_own == sp.is_own || o.flying) continue;
                if (std::abs(o.x - sp.x) <= half_w && o.y >= y_lo - 600.0 && o.y <= y_hi + 600.0) {
                    o.hp -= o.is_tower ? sp.total_crown_dmg : sp.total_troop_dmg;
                    if (!o.is_tower && !o.is_building && sp.is_log) {
                        o.y = std::clamp(o.y + dir * 1000.0, 500.0, 31500.0);
                    }
                    if (o.is_tower && o.tower_idx == 0 && sp.total_crown_dmg > 0) st.own_king_awake = true;
                    if (o.is_tower && o.tower_idx == 3 && sp.total_crown_dmg > 0) st.enemy_king_awake = true;
                }
            }
            if (sp.is_barblog) {
                SimUnit b;
                b.alive = true; b.is_own = sp.is_own;
                b.x = sp.x; b.y = std::clamp(sp.y + dir * 4500.0, 500.0, 31500.0);
                b.hp = 1145.0; b.max_hp = 1145.0; b.dps = 218.0; b.single_dmg = 306.0;
                b.speed_ups = 1500.0; b.range = 800.0; b.deploy_s = 0.5; b.elixir_value = 1.5;
                st.add_unit(b);
            }
            sp.active = false;
            continue;
        }

        if (sp.is_rage) {
            if (!sp.triggered) {
                sp.triggered = true;
                for (int j = 0; j < st.num_units; ++j) {
                    SimUnit& o = st.units[j];
                    if (!o.alive) continue;
                    if (dist2(sp.x, sp.y, o.x, o.y) > r2) continue;
                    if (o.is_own == sp.is_own) {
                        o.rage_s = std::max(o.rage_s, 4.5);
                    } else {
                        o.hp -= o.is_tower ? sp.total_crown_dmg : sp.total_troop_dmg;
                        if (o.is_tower && o.tower_idx == 0) st.own_king_awake = true;
                        if (o.is_tower && o.tower_idx == 3) st.enemy_king_awake = true;
                    }
                }
            }
            sp.active = false;
            continue;
        }

        if (sp.is_tornado) {
            const double frac = dt / std::max(0.25, sp.duration_s);
            for (int j = 0; j < st.num_units; ++j) {
                SimUnit& o = st.units[j];
                if (!o.alive || o.is_own == sp.is_own) continue;
                const double d2 = dist2(sp.x, sp.y, o.x, o.y);
                if (d2 > r2) continue;
                o.hp -= (o.is_tower ? sp.total_crown_dmg : sp.total_troop_dmg) * frac;
                if (o.is_tower && o.tower_idx == 0) st.own_king_awake = true;
                if (o.is_tower && o.tower_idx == 3) st.enemy_king_awake = true;
                if (!o.is_tower && !o.is_building) {
                    const double d = std::sqrt(d2);
                    if (d > 200.0) {
                        const double pull = std::min(d, 4600.0 * dt);
                        o.x += (sp.x - o.x) / d * pull;
                        o.y += (sp.y - o.y) / d * pull;
                    }
                    // If own Tornado pulls an enemy troop next to our King Tower, King Tower wakes up!
                    if (sp.is_own && !st.own_king_awake && dist(o.x, o.y, kCenterX, kOwnKingY) <= 3000.0) {
                        st.own_king_awake = true;
                    }
                }
            }
            sp.elapsed_s += dt;
            if (sp.elapsed_s >= sp.duration_s) sp.active = false;
            continue;
        }

        // Standard instant or DoT damage / freeze spell
        const bool is_dot = (sp.duration_s > 0.0);
        const double frac = is_dot ? (dt / sp.duration_s) : 1.0;
        for (int j = 0; j < st.num_units; ++j) {
            SimUnit& o = st.units[j];
            if (!o.alive || o.is_own == sp.is_own) continue;
            if (o.flying && !sp.hits_air) continue;
            if (!o.flying && !sp.hits_ground) continue;
            // Include tower radius forgiveness (~1200 units)
            const double eff_r = sp.radius + (o.is_tower ? 1200.0 : 400.0);
            if (dist2(sp.x, sp.y, o.x, o.y) > eff_r * eff_r) continue;

            double dmg = o.is_tower ? sp.total_crown_dmg : sp.total_troop_dmg;
            if (o.is_building && !o.is_tower) dmg *= sp.building_mult;
            o.hp -= dmg * frac;
            if (o.is_tower && o.tower_idx == 0 && dmg > 0) st.own_king_awake = true;
            if (o.is_tower && o.tower_idx == 3 && dmg > 0) st.enemy_king_awake = true;

            if (sp.is_freeze) {
                o.freeze_s = std::max(o.freeze_s, 4.0);
                o.target_idx = -1;
            }
            if (sp.is_snowball) {
                o.slow_s = std::max(o.slow_s, 2.5);
                if (!o.is_tower && !o.is_building) {
                    const double dx = o.x - sp.x, dy = o.y - sp.y;
                    const double d = std::max(1.0, std::sqrt(dx * dx + dy * dy));
                    o.x = std::clamp(o.x + dx / d * 1200.0, 500.0, 17500.0);
                    o.y = std::clamp(o.y + dy / d * 1200.0, 500.0, 31500.0);
                }
            }
            if (sp.is_zap) {
                o.freeze_s = std::max(o.freeze_s, 0.24);
                o.ramp_s = 0.0;
                o.target_idx = -1;
            }
            if (sp.card_id == cid::Earthquake || sp.card_id == cid::Poison) {
                o.slow_s = std::max(o.slow_s, 0.5);
            }
        }
        if (sp.is_delivery && !sp.triggered) {
            sp.triggered = true;
            SimUnit rec;
            rec.alive = true; rec.is_own = sp.is_own;
            rec.x = sp.x; rec.y = sp.y;
            rec.hp = 1275.0; rec.max_hp = 1275.0; rec.dps = 163.0; rec.single_dmg = 212.0;
            rec.speed_ups = 1500.0; rec.range = 1600.0; rec.deploy_s = 0.4; rec.elixir_value = 2.0;
            st.add_unit(rec);
        }

        if (is_dot) {
            sp.elapsed_s += dt;
            if (sp.elapsed_s >= sp.duration_s) sp.active = false;
        } else {
            sp.active = false;
        }
    }
}

inline void simulate(SimState& st, double horizon_s = 7.0, double dt = 0.25) {
    const int steps = static_cast<int>(horizon_s / dt + 0.5);
    for (int step = 0; step < steps; ++step) {
        step_spells(st, dt);

        // Process any deaths caused by spells
        for (int i = 0; i < st.num_units; ++i) {
            if (st.units[i].alive && st.units[i].hp <= 0.0) {
                handle_unit_death(st, i);
            }
        }

        // Stop early if either King Tower died
        if (!st.units[0].alive || !st.units[3].alive) break;

        const int n = st.num_units;
        std::array<double, SimState::kMaxUnits> dmg_buf{};

        for (int i = 0; i < n; ++i) {
            SimUnit& u = st.units[i];
            if (!u.alive) continue;

            // Building decay
            if (u.is_building && !u.is_tower && u.lifetime_decay_dps > 0.0) {
                dmg_buf[i] += u.lifetime_decay_dps * dt;
            }

            if (u.deploy_s > 0.0) { u.deploy_s -= dt; continue; }
            if (u.freeze_s > 0.0) { u.freeze_s -= dt; u.ramp_s = 0.0; continue; }
            if (u.slow_s > 0.0) u.slow_s -= dt;
            if (u.rage_s > 0.0) u.rage_s -= dt;

            // Dormant King Tower does not fire
            if (u.is_tower) {
                if (u.tower_idx == 0 && !st.own_king_awake) continue;
                if (u.tower_idx == 3 && !st.enemy_king_awake) continue;
            }

            if (u.is_pump) continue;

            // Acquire / validate target
            auto can_target = [&](int j) -> bool {
                const SimUnit& o = st.units[j];
                if (!o.alive || o.is_own == u.is_own) return false;
                if (o.flying && !u.targets_air) return false;
                if (!o.flying && !u.targets_ground) return false;
                if (u.buildings_only && !o.is_building && !o.is_tower) return false;
                return true;
            };

            const double eff_range = u.range + (u.is_tower ? 0.0 : 400.0);
            int tgt = u.target_idx;
            if (tgt >= 0 && tgt < n && can_target(tgt)) {
                const double d = dist(u.x, u.y, st.units[tgt].x, st.units[tgt].y);
                const double bonus_r = st.units[tgt].is_tower ? 1100.0 : 0.0;
                if (d > eff_range + bonus_r || d < u.min_range) {
                    tgt = -1;
                }
            } else {
                tgt = -1;
            }

            if (tgt < 0) {
                u.ramp_s = 0.0;
                double best_d2 = 1e18;
                const double sight = u.is_tower ? u.range
                                                : (u.is_ranged_siege ? u.range + 1100.0
                                                                     : (u.buildings_only ? 6400.0 : std::max(5500.0, u.range + 800.0)));
                for (int j = 0; j < n; ++j) {
                    if (!can_target(j)) continue;
                    const SimUnit& o = st.units[j];
                    const double d2 = dist2(u.x, u.y, o.x, o.y);
                    const double bonus = o.is_tower ? 1100.0 : 0.0;
                    const double max_r = (o.is_tower && !u.is_tower && !u.is_building) ? 1e9 : (sight + bonus);
                    if (d2 > max_r * max_r) continue;
                    if (u.min_range > 0.0 && d2 < u.min_range * u.min_range) continue;

                    // Troops prioritize non-tower enemies in sight range over far towers
                    double score_d2 = d2;
                    if (!u.is_tower && !u.is_building && o.is_tower && d2 > (sight + bonus) * (sight + bonus)) {
                        score_d2 += 1e10;
                    }
                    if (score_d2 < best_d2) {
                        best_d2 = score_d2;
                        tgt = j;
                    }
                }
            }
            u.target_idx = tgt;
            if (tgt < 0) continue;

            const SimUnit& o = st.units[tgt];
            const double d = dist(u.x, u.y, o.x, o.y);
            const double hit_range = eff_range + (o.is_tower ? 1100.0 : (o.is_building ? 600.0 : 0.0));

            if (d <= hit_range && d >= u.min_range) {
                // Attack!
                double rate = 1.0;
                if (u.rage_s > 0.0) rate *= 1.35;
                if (u.slow_s > 0.0) rate *= 0.65;

                double cur_dps = u.dps * rate;
                if (u.is_inferno) {
                    u.ramp_s = std::min(4.0, u.ramp_s + dt);
                    cur_dps *= (0.35 + 0.56 * u.ramp_s);
                }

                const double dealt = cur_dps * dt;
                if (u.is_spirit) {
                    // Kamikaze jump
                    const double sr2 = u.splash_radius * u.splash_radius;
                    for (int j = 0; j < n; ++j) {
                        if (!can_target(j)) continue;
                        if (dist2(o.x, o.y, st.units[j].x, st.units[j].y) <= sr2) {
                            dmg_buf[j] += u.single_dmg;
                            st.units[j].slow_s = std::max(st.units[j].slow_s, 1.0);
                        }
                    }
                    dmg_buf[i] += u.hp + 100.0;
                } else if (u.is_suicide_wincon) {
                    dmg_buf[tgt] += u.single_dmg;
                    dmg_buf[i] += u.hp + 100.0;
                } else if (u.splash_radius > 0.0) {
                    const double sr2 = u.splash_radius * u.splash_radius;
                    for (int j = 0; j < n; ++j) {
                        if (!can_target(j)) continue;
                        if (j == tgt || dist2(o.x, o.y, st.units[j].x, st.units[j].y) <= sr2) {
                            dmg_buf[j] += dealt;
                        }
                    }
                } else {
                    dmg_buf[tgt] += dealt;
                }

                // Electro-Giant reflect damage + zap stun to nearby attackers (one-shots swarms!)
                if (o.is_egiant && !u.is_tower && d <= 3000.0) {
                    dmg_buf[i] += 360.0; // instant reflect zap per attack!
                    u.freeze_s = std::max(u.freeze_s, 0.45);
                }
            } else if (!u.is_tower && !u.is_building && u.speed_ups > 0.0) {
                // Move toward target (via bridge if ground unit crossing river!)
                double gx = o.x;
                double gy = o.y;
                if (!u.flying && !u.river_jumper) {
                    const bool crosses = (u.y < kRiverY - 600.0 && gy > kRiverY + 600.0) ||
                                         (u.y > kRiverY + 600.0 && gy < kRiverY - 600.0);
                    if (crosses) {
                        const double bx = (std::abs(u.x - kLeftLaneX) <= std::abs(u.x - kRightLaneX))
                                              ? kLeftLaneX
                                              : kRightLaneX;
                        if (std::abs(u.x - bx) > 1200.0 || std::abs(u.y - kRiverY) > 1000.0) {
                            gx = bx;
                            gy = kRiverY;
                        }
                    }
                }
                const double dx = gx - u.x;
                const double dy = gy - u.y;
                const double md = std::max(1.0, std::sqrt(dx * dx + dy * dy));
                double spd = u.speed_ups;
                if (u.rage_s > 0.0) spd *= 1.35;
                if (u.slow_s > 0.0) spd *= 0.65;
                const double move_dist = std::min(md, spd * dt);
                u.x = std::clamp(u.x + dx / md * move_dist, 500.0, 17500.0);
                u.y = std::clamp(u.y + dy / md * move_dist, 500.0, 31500.0);
            }
        }

        // Apply buffered damage & handle deaths
        for (int i = 0; i < n; ++i) {
            if (!st.units[i].alive || dmg_buf[i] <= 0.0) continue;
            st.units[i].hp -= dmg_buf[i];
            if (st.units[i].is_tower) {
                if (st.units[i].tower_idx == 0) st.own_king_awake = true;
                if (st.units[i].tower_idx == 3) st.enemy_king_awake = true;
            }
            if (st.units[i].hp <= 0.0) {
                handle_unit_death(st, i);
            }
        }
    }
}

inline double evaluate_sim(const SimState& st, const SimEvalWeights& w, double elixir_spent) {
    double score = 0.0;

    // 1. Tower damage deltas & crown bonuses
    for (int i = 0; i < 6; ++i) {
        const bool is_own = (i < 3);
        const bool is_king = (i == 0 || i == 3);
        const double init_hp = st.init_tower_hp[i];
        const double cur_hp = st.units[i].alive ? std::max(0.0, st.units[i].hp) : 0.0;
        const double dmg = std::max(0.0, init_hp - cur_hp);

        if (is_own) {
            double tw = w.own_tower_dmg_w;
            if (!is_king) {
                const int lane = (i == 1 ? 0 : 1);
                // Protect lower-HP tower extra hard in OT / tiebreaker
                const double other_hp = st.init_tower_hp[lane == 0 ? 2 : 1];
                if (init_hp <= other_hp && (w.overtime || w.tiebreaker_soon)) tw += w.low_tower_bonus_w;
            } else {
                tw *= 0.85;
            }
            score -= dmg * tw;
            if (st.init_tower_alive[i] && !st.units[i].alive) {
                score -= is_king ? w.king_kill_bon : w.own_crown_loss_pen;
            }
        } else {
            double tw = w.enemy_tower_dmg_w;
            if (!is_king) {
                const int lane = (i == 4 ? 0 : 1);
                if (lane == w.target_lane) tw += w.low_tower_bonus_w;
            } else {
                tw *= (st.init_enemy_king_awake ? 0.75 : 0.35);
            }
            score += dmg * tw;
            if (st.init_tower_alive[i] && !st.units[i].alive) {
                score += is_king ? w.king_kill_bon : w.enemy_crown_gain_bon;
            }
        }
    }

    // 2. King Tower wake bonuses / penalties
    if (!st.init_enemy_king_awake && st.enemy_king_awake && st.units[4].alive && st.units[5].alive) {
        score -= w.enemy_king_wake_pen;
    }
    if (!st.init_own_king_awake && st.own_king_awake && st.units[1].alive && st.units[2].alive) {
        score += w.own_king_wake_bon;
    }

    // 3. Surviving troop / building board presence (CONCAVE HP curve: kills matter FAR more than non-lethal scratches!)
    for (int i = 6; i < st.num_units; ++i) {
        const SimUnit& u = st.units[i];
        if (!u.alive || u.hp <= 0.0) continue;
        const double hp_frac = std::clamp(u.hp / std::max(1.0, u.max_hp), 0.01, 1.0);
        // A wounded alive unit still deals 100% DPS until dead -> concave value!
        const double eff_frac = 0.32 + 0.68 * std::sqrt(hp_frac);
        double pos_mult = 1.0;
        if (u.is_own) {
            if (!u.is_building) {
                if (u.elixir_value >= 4.0 && u.speed_ups <= 1550.0 && u.y < 14000.0) {
                    // Slow developing push tank / support in back has full future push potential!
                    pos_mult = 1.28;
                } else {
                    pos_mult = 0.92 + 0.20 * std::clamp(u.y / 26000.0, 0.0, 1.0);
                }
            } else if (u.is_pump) {
                pos_mult = 1.85; // surviving Elixir Collector generates +2 net elixir over lifetime!
            } else if (u.is_ranged_siege && u.y >= 12000.0) {
                pos_mult = 1.75; // offensive X-Bow / Mortar locked onto enemy side!
            } else {
                pos_mult = 0.95; // healthy defensive building denies next push!
            }
            score += eff_frac * u.elixir_value * w.surviving_own_elixir_w * pos_mult;
        } else {
            if (!u.is_building) {
                pos_mult = 0.90 + 0.45 * std::clamp((24000.0 - u.y) / 18000.0, 0.0, 1.0);
            } else if (u.is_pump) {
                pos_mult = 1.75;
            } else if (u.is_ranged_siege && u.y <= 20000.0) {
                pos_mult = 1.90; // enemy offensive X-Bow / Mortar MUST be shut down!
            } else {
                pos_mult = 0.85;
            }
            score -= eff_frac * u.elixir_value * w.surviving_enemy_elixir_w * pos_mult;
        }
    }

    // 4. Elixir cost spent
    score -= elixir_spent * w.spent_elixir_w;
    return score;
}

}  // namespace bot
