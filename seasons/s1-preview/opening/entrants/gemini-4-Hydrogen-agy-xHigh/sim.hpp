#pragma once

#include "cards_info.hpp"
#include "state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace bot {

struct SimUnit {
    int owner = 0; // 0 = own, 1 = enemy
    double x = 0, oy = 0;
    double hp = 0, max_hp = 1;
    double dps = 0;
    double range = 1200;
    double speed = 1200; // arena units per second (move_speed * 20)
    double deploy_s = 0;
    bool flying = false;
    bool targets_air = false;
    bool targets_ground = true;
    bool buildings_only = false;
    bool splash = false;
    bool is_building = false;
    bool is_egiant = false;
    bool is_wincon = false;
    bool is_backline = false;
    bool is_swarm = false;
    bool is_spirit = false;
    int spirit_kind = 0; // 1=ice, 2=elec, 3=fire, 4=heal
    bool is_charge = false;
    bool is_inferno = false;
    bool is_ewiz = false;
    bool is_icewiz = false;
    bool is_healer = false;
    bool is_sparky = false;
    bool is_delivery_pending = false;
    int death_kind = 0; // 1=golem, 2=lava, 3=battleram, 4=skelballoon, 5=egolem1, 6=egolem2, 7=cage, 8=balloon_bomb, 9=gs_bomb, 10=bombtower_bomb, 11=demolisher_bomb
    bool is_candidate = false;
    bool died = false;
    double worth = 1000.0;
    int lane = 0;
    double egiant_cd = 0;
    double stun_s = 0;
    double slow_s = 0;
    double charge_dist = 0;
    double sparky_cd = 0;
    int lock_tgt = -1;
    double lock_s = 0;
    double heal_cd = 0;
};

struct SimSpell {
    bool active = false;
    cr::Id card_id = 0;
    double cx = 0, coy = 0;
    double radius = 2500.0;
    double delay_s = 0.5;
    double dmg = 0.0;
    double dps_over_time = 0.0; // For Poison / Earthquake
    double duration_s = 0.0;
    bool hits_air = true;
    bool hits_buildings = true;
    double stun_s = 0.0;
    double slow_s = 0.0;
    double knockback = 0.0;
    bool is_log = false;
    bool is_barblog = false;
    bool fired = false;
};

struct SimResult {
    double own_tower_dmg = 0.0;
    double enemy_value_killed = 0.0;
    double backline_killed = 0.0;
    double candidate_survive_frac = 0.0;
    double candidate_dmg_dealt = 0.0;
    bool pulled_to_center = false;
    bool enemy_locked_tower = false;
    double splash_deaths = 0.0;
    double own_building_hp_left = 0.0;
};

inline int classify_death_kind_by_name(std::string_view nm) {
    if (nm == "Golem") return 1;
    if (nm == "LavaHound") return 2;
    if (nm == "BattleRam" || nm == "BattleRam_EV1") return 3;
    if (nm == "SkeletonBalloon" || nm == "SkeletonBalloon_EV1") return 4;
    if (nm == "ElixirGolem1") return 5;
    if (nm == "ElixirGolem2") return 6;
    if (nm == "GoblinCage" || nm == "GoblinCage_EV1_TEMPNAME") return 7;
    if (nm == "Balloon" || nm == "BalloonHero") return 8;
    if (nm == "GiantSkeleton") return 9;
    if (nm == "BombTower") return 10;
    if (nm == "GoblinDemolisher") return 11;
    return 0;
}

inline int classify_death_kind_by_card(cr::Id cid) {
    if (cid == 26000009) return 1;
    if (cid == 26000029) return 2;
    if (cid == 26000036) return 3;
    if (cid == 26000056) return 4;
    if (cid == 26000067) return 5;
    if (cid == 27000012) return 7;
    if (cid == 26000006) return 8;
    if (cid == 26000020) return 9;
    if (cid == 27000004) return 10;
    if (cid == 26000095) return 11;
    return 0;
}

inline SimUnit make_sim_from_tracked(const TrackedUnit& tu, int sim_owner, bool subtract_pending_spell) {
    SimUnit s{};
    s.owner = sim_owner;
    s.x = tu.x;
    s.oy = tu.oy;
    double hp = subtract_pending_spell ? std::max(0, tu.eff_hp - tu.pending_spell_dmg) : tu.eff_hp;
    s.hp = hp;
    s.max_hp = std::max(1.0, static_cast<double>(tu.max_hp + tu.shield));
    s.dps = tu.info.dps;
    s.range = std::max(600, tu.info.range);
    s.speed = tu.info.is_building ? 0.0 : std::max(400.0, tu.info.move_speed * 20.0);
    s.deploy_s = tu.deploy_ms / 1000.0;
    s.flying = tu.info.flying;
    s.targets_air = tu.info.targets_air;
    s.targets_ground = tu.info.targets_ground;
    s.buildings_only = tu.info.buildings_only;
    s.splash = tu.info.splash;
    s.is_building = tu.info.is_building;
    s.is_egiant = tu.info.is_egiant;
    s.is_wincon = tu.info.is_wincon;
    s.is_backline = tu.info.is_backline_dps;
    s.is_swarm = tu.info.is_swarm_member;
    s.is_spirit = tu.info.is_spirit;
    s.is_charge = tu.info.is_charge;
    s.is_sparky = tu.info.is_sparky;
    const std::string_view nm = tu.name;
    if (nm == "IceSpirits" || nm == "IceSpirits_EV1") s.spirit_kind = 1;
    else if (nm == "ElectroSpirit") s.spirit_kind = 2;
    else if (nm == "FireSpirits") s.spirit_kind = 3;
    else if (nm == "HealSpirit") s.spirit_kind = 4;
    s.is_inferno = (nm == "InfernoTower" || nm == "InfernoDragon" || nm == "InfernoDragon_EV1" || nm == "MightyMiner");
    s.is_ewiz = (nm == "ElectroWizard" || nm == "ElectroWizardHero" || nm == "MiniZapMachine");
    s.is_icewiz = (nm == "IceWizard" || nm == "IceWizardHero");
    s.is_healer = (nm == "BattleHealer");
    s.death_kind = classify_death_kind_by_name(nm);
    s.worth = std::max(180.0, tu.info.elixir_value_est * 350.0);
    if (tu.info.is_backline_dps || tu.info.is_sparky) s.worth += 250.0;
    if (tu.info.is_wincon) s.worth += 350.0;
    if (s.is_healer) s.worth += 220.0;
    s.lane = tu.lane;
    return s;
}

inline SimResult run_skirmish_sim(const MatchState& st, int focus_lane,
                                  const CardMeta* cand_meta, int cand_x, int cand_oy, int cand_form,
                                  double horizon_s = 7.2,
                                  const SimSpell* cand_spell = nullptr) {
    constexpr int MAX_U = 44;
    std::array<SimUnit, MAX_U> units{};
    int nu = 0;

    // Add live enemies near/in focus lane (or approaching across center).
    for (const auto& eu : st.enemy_units) {
        if (nu >= 22) break;
        if (eu.info.is_ignored) continue;
        if (eu.lane != focus_lane && std::abs(eu.x - KING_X) > 3500) continue;
        if (eu.oy > 21500 && !eu.info.is_siege) continue;
        if (eu.is_building && !eu.info.is_siege && !eu.info.is_wincon) continue;
        auto su = make_sim_from_tracked(eu, 1, true);
        if (su.hp <= 0) continue;
        units[nu++] = su;
    }

    // Add own existing defenders near focus lane (plus center buildings covering both lanes).
    for (const auto& ou : st.own_units) {
        if (nu >= 30) break;
        if (ou.info.is_ignored || ou.info.is_pump) continue;
        if (ou.oy > 17500) continue;
        bool covers = (ou.lane == focus_lane) ||
                      (ou.is_building && std::abs(ou.x - KING_X) <= 3000 && ou.oy >= 7000 && ou.oy <= 14500);
        if (!covers) continue;
        auto su = make_sim_from_tracked(ou, 0, false);
        if (su.hp <= 0) continue;
        units[nu++] = su;
    }

    // Save initial enemy HP BEFORE spawn damage so MK/EWiz/BarbLog/spell slam kills count!
    std::array<double, MAX_U> init_hp{};
    for (int i = 0; i < nu; ++i) init_hp[i] = std::max(0.0, units[i].hp);

    // Add candidate card (split multi-count cards into up to 3 representative bodies for splash accuracy).
    int cand_start = nu;
    int cand_end = nu;
    double cand_init_hp = 0.0;
    if (cand_meta) {
        const CardMeta& cm = *cand_meta;
        int sim_bodies = std::min(3, std::max(1, cm.count));
        double body_hp = static_cast<double>(cm.total_hp) / sim_bodies;
        double body_dps = static_cast<double>(cm.dps) / sim_bodies;
        bool is_delivery = (cm.id == 28000018);
        if (is_delivery) { body_hp = 875.0; body_dps = 163.0; sim_bodies = 1; }
        if (cm.id == 28000015) { body_hp = 1145.0; body_dps = 218.0; sim_bodies = 1; }
        if (cm.id == 26000053) { sim_bodies = 2; }
        if (cm.id == 26000047) { sim_bodies = 2; }

        // Instant spawn-damage cards (MK, BarbLog, EWiz). RoyalDelivery triggers after 2.8s deploy!
        double spawn_dmg = 0.0;
        double spawn_rad = 0.0;
        bool spawn_air = false;
        double spawn_stun = 0.0;
        if (cm.id == 26000055) { spawn_dmg = 710.0; spawn_rad = 2200.0; }
        else if (cm.id == 28000015) { spawn_dmg = 343.0; spawn_rad = 1500.0; }
        else if (cm.id == 26000042) { spawn_dmg = 376.0; spawn_rad = 2500.0; spawn_air = true; spawn_stun = 0.5; }
        if (spawn_dmg > 0.0) {
            for (int i = 0; i < nu; ++i) {
                if (units[i].owner != 1 || units[i].hp <= 0) continue;
                if (units[i].flying && !spawn_air) continue;
                if (std::hypot(units[i].x - cand_x, units[i].oy - cand_oy) <= spawn_rad) {
                    units[i].hp -= spawn_dmg;
                    if (spawn_stun > 0.0) {
                        units[i].stun_s = std::max(units[i].stun_s, spawn_stun);
                        units[i].charge_dist = 0;
                        units[i].lock_s = 0;
                        units[i].sparky_cd = 4.0;
                    }
                }
            }
        }
        static constexpr int ox_off[3] = {0, -700, 700};
        for (int b = 0; b < sim_bodies && nu < MAX_U; ++b) {
            SimUnit su{};
            su.owner = 0;
            su.x = std::clamp(cand_x + (sim_bodies > 1 ? ox_off[b] : 0), 500, 17500);
            su.oy = cand_oy;
            if (cm.id == 26000047) {
                su.x = (b == 0) ? lane_x(focus_lane) : lane_x(1 - focus_lane);
                if (b == 1) continue;
                su.hp = cm.total_hp * 0.5;
                su.dps = cm.dps * 0.5;
            } else if (cm.id == 26000053 && b == 0) {
                su.hp = 2928.0; su.dps = 231.0; su.range = 800.0; su.targets_air = false;
            } else if (cm.id == 26000053 && b == 1) {
                su.hp = 834.0; su.dps = 360.0; su.range = 5000.0; su.targets_air = true; su.oy = std::max(500.0, su.oy - 1200.0);
            } else {
                su.hp = body_hp;
                su.dps = body_dps;
            }
            su.max_hp = std::max(1.0, su.hp);
            su.range = std::max(600, cm.range);
            su.speed = cm.is_building ? 0.0 : std::max(400.0, cm.move_speed * 20.0);
            su.deploy_s = is_delivery ? 2.6 : (cm.deploy_ms / 1000.0);
            su.is_delivery_pending = is_delivery;
            if (cand_form == 1 && !cm.is_building) { su.hp *= 1.12; su.dps *= 1.15; }
            su.flying = cm.flying;
            su.targets_air = cm.targets_air;
            su.targets_ground = cm.targets_ground;
            su.buildings_only = cm.buildings_only;
            su.splash = cm.splash;
            su.is_building = cm.is_building;
            su.is_swarm = has_role(cm.roles, Role::Swarm) && cm.id != 26000047;
            su.is_spirit = has_role(cm.roles, Role::Spirit);
            if (cm.id == 26000030) su.spirit_kind = 1;
            else if (cm.id == 26000084) su.spirit_kind = 2;
            else if (cm.id == 26000031) su.spirit_kind = 3;
            else if (cm.id == 28000016) su.spirit_kind = 4;
            su.is_charge = (cm.id == 26000016 || cm.id == 26000027 || cm.id == 26000036 || cm.id == 26000051);
            su.is_inferno = (cm.id == 27000003 || cm.id == 26000037 || cm.id == 26000065);
            su.is_ewiz = (cm.id == 26000042 || cm.id == 26000052);
            su.is_icewiz = (cm.id == 26000023);
            su.is_healer = (cm.id == 26000068);
            su.is_sparky = (cm.id == 26000033);
            su.death_kind = classify_death_kind_by_card(cm.id);
            su.is_candidate = true;
            su.lane = focus_lane;
            cand_init_hp += su.hp;
            units[nu++] = su;
        }
        cand_end = nu;
    }

    SimSpell spell{};
    if (cand_spell) spell = *cand_spell;

    struct SimTower { double x, oy; bool alive; double dps; double range; };
    std::array<SimTower, 3> own_towers = {{
        {static_cast<double>(st.own_left.x), static_cast<double>(st.own_left.oy), st.own_left.alive, PRINCESS_DPS, 7500.0},
        {static_cast<double>(st.own_right.x), static_cast<double>(st.own_right.oy), st.own_right.alive, PRINCESS_DPS, 7500.0},
        {static_cast<double>(st.own_king.x), static_cast<double>(st.own_king.oy), st.own_king.alive && st.own_king_awake, KING_DPS, 7000.0},
    }};

    SimResult res{};
    constexpr double dt = 0.25;
    const int steps = static_cast<int>(horizon_s / dt);
    const int orig_nu = nu;

    auto spawn_child = [&](int owner, double x, double oy, double hp, double dps, double range,
                           double speed, bool flying, bool targets_air, bool bldgs_only, int lane, int dkind) {
        if (nu >= MAX_U) return;
        SimUnit c{};
        c.owner = owner;
        c.x = std::clamp(x, 500.0, 17500.0);
        c.oy = std::clamp(oy, 500.0, 31500.0);
        c.hp = hp; c.max_hp = hp; c.dps = dps; c.range = range; c.speed = speed;
        c.flying = flying; c.targets_air = targets_air; c.targets_ground = true;
        c.buildings_only = bldgs_only; c.lane = lane; c.death_kind = dkind;
        c.worth = 0.0; // Worth counted on parent unit to avoid double-counting kill value!
        units[nu++] = c;
    };

    auto apply_death_effects = [&](int idx) {
        auto& u = units[idx];
        if (u.died || u.death_kind == 0) { u.died = true; return; }
        u.died = true;
        const int dk = u.death_kind;
        if (dk == 1) { // Golem -> 2 Golemites
            spawn_child(u.owner, u.x - 450, u.oy, 1660, 70, 750, 900, false, false, true, u.lane, 0);
            spawn_child(u.owner, u.x + 450, u.oy, 1660, 70, 750, 900, false, false, true, u.lane, 0);
        } else if (dk == 2) { // LavaHound -> 6 LavaPups (2 representative bodies x 3)
            spawn_child(u.owner, u.x - 500, u.oy, 1029, 330, 1600, 1200, true, true, false, u.lane, 0);
            spawn_child(u.owner, u.x + 500, u.oy, 1029, 330, 1600, 1200, true, true, false, u.lane, 0);
        } else if (dk == 3) { // BattleRam -> 2 Barbarians
            spawn_child(u.owner, u.x - 400, u.oy, 1145, 218, 700, 1200, false, false, false, u.lane, 0);
            spawn_child(u.owner, u.x + 400, u.oy, 1145, 218, 700, 1200, false, false, false, u.lane, 0);
        } else if (dk == 4) { // SkeletonBalloon -> 7 Skeletons (2 swarm clusters)
            spawn_child(u.owner, u.x - 400, u.oy, 455, 413, 500, 1800, false, false, false, u.lane, 0);
            spawn_child(u.owner, u.x + 400, u.oy, 455, 413, 500, 1800, false, false, false, u.lane, 0);
        } else if (dk == 5) { // ElixirGolem1 -> 2 ElixirGolem2
            spawn_child(u.owner, u.x - 400, u.oy, 1218, 180, 800, 900, false, false, true, u.lane, 6);
            spawn_child(u.owner, u.x + 400, u.oy, 1218, 180, 800, 900, false, false, true, u.lane, 6);
        } else if (dk == 6) { // ElixirGolem2 -> 2 ElixirGolem4
            spawn_child(u.owner, u.x - 350, u.oy, 576, 90, 700, 900, false, false, true, u.lane, 0);
            spawn_child(u.owner, u.x + 350, u.oy, 576, 90, 700, 900, false, false, true, u.lane, 0);
        } else if (dk == 7) { // GoblinCage -> Brawler
            spawn_child(u.owner, u.x, u.oy, 1791, 300, 1200, 1800, false, false, false, u.lane, 0);
        } else if (dk == 8 || dk == 9 || dk == 10 || dk == 11) { // Death bombs!
            double bdmg = (dk == 8) ? 950.0 : (dk == 9 ? 1200.0 : (dk == 10 ? 500.0 : 650.0));
            double brad = (dk == 10) ? 2600.0 : 3000.0;
            bool hits_air = (dk != 10);
            for (int k = 0; k < nu; ++k) {
                if (units[k].owner == u.owner || units[k].hp <= 0) continue;
                if (units[k].flying && !hits_air) continue;
                if (std::hypot(units[k].x - u.x, units[k].oy - u.oy) <= brad) {
                    units[k].hp -= bdmg;
                }
            }
            if (u.owner == 1) {
                double tx = st.own_target_x(u.lane), toy = st.own_target_oy(u.lane);
                if (std::hypot(tx - u.x, toy - u.oy) <= brad + 400.0) {
                    res.own_tower_dmg += bdmg * 0.85;
                }
            }
        }
    };

    for (int step = 0; step < steps; ++step) {
        const double t_now = step * dt;

        // 0. Candidate spell impact / DoT tick.
        if (spell.active && t_now >= spell.delay_s) {
            auto hits_spell = [&](const SimUnit& target) {
                if (target.owner != 1 || target.hp <= 0) return false;
                if (target.flying && !spell.hits_air) return false;
                if (target.is_building && !spell.hits_buildings) return false;
                if (spell.is_log) {
                    return std::abs(target.x - spell.cx) <= 2000 && target.oy >= spell.coy - 1000 && target.oy <= spell.coy + 10100;
                }
                if (spell.is_barblog) {
                    return std::abs(target.x - spell.cx) <= 1450 && target.oy >= spell.coy - 800 && target.oy <= spell.coy + 4500;
                }
                return std::hypot(target.x - spell.cx, target.oy - spell.coy) <= spell.radius;
            };
            if (!spell.fired && spell.dmg > 0.0) {
                spell.fired = true;
                for (int i = 0; i < nu; ++i) {
                    if (!hits_spell(units[i])) continue;
                    units[i].hp -= spell.dmg;
                    if (spell.stun_s > 0.0) {
                        units[i].stun_s = std::max(units[i].stun_s, spell.stun_s);
                        units[i].charge_dist = 0;
                        units[i].lock_s = 0;
                        units[i].sparky_cd = 4.0;
                    }
                    if (spell.slow_s > 0.0) units[i].slow_s = std::max(units[i].slow_s, spell.slow_s);
                    if (spell.knockback > 0.0 && !units[i].is_building) {
                        units[i].oy = std::min(31000.0, units[i].oy + spell.knockback);
                    }
                }
            }
            if (spell.dps_over_time > 0.0 && t_now < spell.delay_s + spell.duration_s) {
                for (int i = 0; i < nu; ++i) {
                    if (!hits_spell(units[i])) continue;
                    units[i].hp -= spell.dps_over_time * dt;
                    if (spell.slow_s > 0.0) units[i].slow_s = std::max(units[i].slow_s, 0.4);
                }
            }
        }

        // 1. Friendly towers fire at closest enemy in range.
        for (const auto& tw : own_towers) {
            if (!tw.alive) continue;
            int tgt = -1; double best_d = tw.range;
            for (int i = 0; i < nu; ++i) {
                if (units[i].owner != 1 || units[i].hp <= 0 || units[i].deploy_s > 0) continue;
                double d = std::hypot(units[i].x - tw.x, units[i].oy - tw.oy);
                if (d <= best_d) { best_d = d; tgt = i; }
            }
            if (tgt >= 0) {
                units[tgt].hp -= tw.dps * dt;
            }
        }

        // 2. Each unit picks target, attacks or moves.
        const int cur_nu = nu;
        for (int i = 0; i < cur_nu; ++i) {
            auto& u = units[i];
            if (u.hp <= 0) continue;
            if (u.deploy_s > 0) {
                u.deploy_s -= dt;
                if (u.deploy_s <= 0 && u.is_delivery_pending) {
                    u.is_delivery_pending = false;
                    for (int k = 0; k < cur_nu; ++k) {
                        if (units[k].owner != 1 || units[k].hp <= 0) continue;
                        if (std::hypot(units[k].x - u.x, units[k].oy - u.oy) <= 3000.0) {
                            units[k].hp -= 613.0;
                        }
                    }
                }
                continue;
            }
            if (u.egiant_cd > 0) u.egiant_cd -= dt;
            if (u.stun_s > 0) { u.stun_s -= dt; u.lock_s = 0; continue; }
            if (u.slow_s > 0) u.slow_s -= dt;
            if (u.sparky_cd > 0) u.sparky_cd -= dt;
            if (u.heal_cd > 0) u.heal_cd -= dt;

            const double spd_mult = (u.slow_s > 0) ? 0.65 : 1.0;
            const double dmg_mult = (u.slow_s > 0) ? 0.65 : 1.0;

            int best_tgt = -1;
            double best_d = 1e9;
            if (!u.buildings_only) {
                for (int j = 0; j < cur_nu; ++j) {
                    if (units[j].owner == u.owner || units[j].hp <= 0) continue;
                    if (units[j].flying && !u.targets_air) continue;
                    if (!units[j].flying && !u.targets_ground) continue;
                    double d = std::hypot(units[j].x - u.x, units[j].oy - u.oy);
                    if (u.owner == 1 && !u.is_building && d > 5800.0) continue;
                    if (d < best_d) { best_d = d; best_tgt = j; }
                }
            }
            if (best_tgt < 0 || u.buildings_only) {
                for (int j = 0; j < cur_nu; ++j) {
                    if (units[j].owner == u.owner || units[j].hp <= 0 || !units[j].is_building) continue;
                    double d = std::hypot(units[j].x - u.x, units[j].oy - u.oy);
                    if (u.owner == 1 && d > 6500.0 && !u.buildings_only) continue;
                    if (u.buildings_only && d > 7200.0) continue;
                    if (d < best_d) { best_d = d; best_tgt = j; }
                }
            }

            auto compute_eff_dps = [&](SimUnit& atk, int tgt_idx) {
                double d_eff = atk.dps * dmg_mult;
                if (atk.is_charge && atk.charge_dist >= 2500.0) {
                    d_eff *= 3.0; // Double-damage charge burst over 0.25s step approximation
                    atk.charge_dist = 0.0;
                }
                if (atk.is_inferno) {
                    if (atk.lock_tgt == tgt_idx) atk.lock_s += dt;
                    else { atk.lock_tgt = tgt_idx; atk.lock_s = dt; }
                    if (atk.lock_s < 1.5) d_eff *= 0.22;
                    else if (atk.lock_s < 3.0) d_eff *= 0.65;
                    else d_eff *= 1.55;
                }
                if (atk.is_sparky) {
                    if (atk.sparky_cd > 0) d_eff = 0.0;
                    else { d_eff = 2126.0; atk.sparky_cd = 4.0; }
                }
                return d_eff;
            };

            if (u.owner == 1) {
                double tx = st.own_target_x(u.lane);
                double toy = st.own_target_oy(u.lane);
                double td = std::hypot(tx - u.x, toy - u.oy);
                double max_pull = (best_tgt >= 0 && units[best_tgt].is_building) ? 7200.0 : std::max(u.range + 400.0, 5600.0);
                // Units already swinging on our tower rarely abandon it unless a building/hook appears!
                bool glued_to_tower = (td <= u.range + 450.0 && (best_tgt < 0 || !units[best_tgt].is_building));
                if (!glued_to_tower && best_tgt >= 0 && best_d <= max_pull &&
                    (units[best_tgt].is_building || !u.buildings_only) &&
                    (best_d <= td + 1800.0 || !u.buildings_only)) {
                    auto& t = units[best_tgt];
                    if (t.is_candidate && std::abs(t.x - KING_X) <= 3000) res.pulled_to_center = true;
                    if (best_d <= u.range + 350.0) {
                        double eff = compute_eff_dps(u, best_tgt);
                        double dmg = u.is_sparky ? eff : (eff * dt);
                        t.hp -= dmg;
                        if (u.is_ewiz) { t.stun_s = std::max(t.stun_s, 0.35); t.lock_s = 0; t.charge_dist = 0; }
                        if (u.is_icewiz) t.slow_s = std::max(t.slow_s, 0.9);
                        if (u.splash && dmg > 0.0) {
                            for (int k = 0; k < cur_nu; ++k) {
                                if (k == best_tgt || units[k].owner == u.owner || units[k].hp <= 0) continue;
                                if (units[k].flying && !u.targets_air) continue;
                                if (std::hypot(units[k].x - t.x, units[k].oy - t.oy) <= 1800.0) {
                                    units[k].hp -= dmg * 0.9;
                                    if (u.is_icewiz) units[k].slow_s = std::max(units[k].slow_s, 0.9);
                                }
                            }
                        }
                        if (u.is_healer && u.heal_cd <= 0) {
                            u.heal_cd = 1.0;
                            for (int k = 0; k < cur_nu; ++k) {
                                if (units[k].owner == u.owner && units[k].hp > 0 && !units[k].is_building &&
                                    std::hypot(units[k].x - u.x, units[k].oy - u.oy) <= 4000.0) {
                                    units[k].hp = std::min(units[k].max_hp, units[k].hp + 120.0);
                                }
                            }
                        }
                        if (t.is_egiant && best_d <= 2500.0 && u.egiant_cd <= 0 && dmg > 0.0) {
                            u.hp -= 193.0; u.egiant_cd = 0.5; u.stun_s = std::max(u.stun_s, 0.25); u.lock_s = 0;
                        }
                        if (u.is_spirit) { u.hp = 0; }
                    } else if (!u.is_building) {
                        u.lock_s = 0;
                        double step_d = std::min(best_d - u.range * 0.85, u.speed * spd_mult * dt);
                        u.x += (t.x - u.x) * step_d / std::max(1.0, best_d);
                        u.oy += (t.oy - u.oy) * step_d / std::max(1.0, best_d);
                        if (u.is_charge) u.charge_dist += step_d;
                    }
                } else {
                    if (td <= u.range + 900.0) {
                        double eff = compute_eff_dps(u, -2);
                        res.own_tower_dmg += u.is_sparky ? eff : (eff * dt);
                        res.enemy_locked_tower = true;
                        if (u.is_spirit) u.hp = 0;
                    } else if (!u.is_building) {
                        u.lock_s = 0;
                        double step_d = std::min(td - 700.0, u.speed * spd_mult * dt);
                        u.x += (tx - u.x) * step_d / std::max(1.0, td);
                        u.oy += (toy - u.oy) * step_d / std::max(1.0, td);
                        if (u.is_charge) u.charge_dist += step_d;
                    }
                }
            } else {
                // Own unit / candidate!
                if (best_tgt >= 0) {
                    auto& t = units[best_tgt];
                    if (best_d <= u.range + 350.0) {
                        double eff = compute_eff_dps(u, best_tgt);
                        double dmg = u.is_sparky ? eff : (eff * dt);
                        t.hp -= dmg;
                        if (u.is_candidate) res.candidate_dmg_dealt += dmg;
                        if (u.is_ewiz) { t.stun_s = std::max(t.stun_s, 0.35); t.lock_s = 0; t.charge_dist = 0; t.sparky_cd = 4.0; }
                        if (u.is_icewiz) t.slow_s = std::max(t.slow_s, 0.9);
                        if (u.splash && dmg > 0.0) {
                            for (int k = 0; k < cur_nu; ++k) {
                                if (k == best_tgt || units[k].owner == u.owner || units[k].hp <= 0) continue;
                                if (units[k].flying && !u.targets_air) continue;
                                if (std::hypot(units[k].x - t.x, units[k].oy - t.oy) <= 1800.0) {
                                    units[k].hp -= dmg * 0.9;
                                    if (u.is_candidate) res.candidate_dmg_dealt += dmg * 0.9;
                                    if (u.is_icewiz) units[k].slow_s = std::max(units[k].slow_s, 0.9);
                                }
                            }
                        }
                        if (u.is_healer && u.heal_cd <= 0) {
                            u.heal_cd = 1.0;
                            for (int k = 0; k < cur_nu; ++k) {
                                if (units[k].owner == u.owner && units[k].hp > 0 && !units[k].is_building &&
                                    std::hypot(units[k].x - u.x, units[k].oy - u.oy) <= 4000.0) {
                                    units[k].hp = std::min(units[k].max_hp, units[k].hp + 120.0);
                                }
                            }
                        }
                        if (t.is_egiant && best_d <= 2500.0 && u.egiant_cd <= 0 && dmg > 0.0) {
                            u.hp -= 193.0; u.egiant_cd = 0.5; u.stun_s = std::max(u.stun_s, 0.25); u.lock_s = 0;
                        }
                        if (u.is_spirit) {
                            double sb = (u.spirit_kind == 3) ? 343.0 : ((u.spirit_kind == 2) ? 159.0 : 175.0);
                            double srad = (u.spirit_kind == 3) ? 2200.0 : 1900.0;
                            int hits = 0;
                            for (int k = 0; k < cur_nu; ++k) {
                                if (units[k].owner != 1 || units[k].hp <= 0) continue;
                                if (std::hypot(units[k].x - t.x, units[k].oy - t.oy) <= srad || (u.spirit_kind == 2 && hits < 5 && std::hypot(units[k].x - t.x, units[k].oy - t.oy) <= 3500.0)) {
                                    units[k].hp -= sb;
                                    if (u.is_candidate) res.candidate_dmg_dealt += sb;
                                    if (u.spirit_kind == 1) { units[k].stun_s = std::max(units[k].stun_s, 1.2); units[k].charge_dist = 0; units[k].lock_s = 0; }
                                    if (u.spirit_kind == 2) { units[k].stun_s = std::max(units[k].stun_s, 0.5); units[k].charge_dist = 0; units[k].lock_s = 0; units[k].sparky_cd = 4.0; }
                                    ++hits;
                                }
                            }
                            if (u.spirit_kind == 4) {
                                for (int k = 0; k < cur_nu; ++k) {
                                    if (units[k].owner == 0 && units[k].hp > 0 && !units[k].is_building &&
                                        std::hypot(units[k].x - t.x, units[k].oy - t.oy) <= 3500.0) {
                                        units[k].hp = std::min(units[k].max_hp, units[k].hp + 300.0);
                                    }
                                }
                            }
                            u.hp = 0;
                        }
                    } else if (!u.is_building) {
                        u.lock_s = 0;
                        double step_d = std::min(best_d - u.range * 0.85, u.speed * spd_mult * dt);
                        u.x += (t.x - u.x) * step_d / std::max(1.0, best_d);
                        u.oy += (t.oy - u.oy) * step_d / std::max(1.0, best_d);
                        if (u.is_charge) u.charge_dist += step_d;
                    }
                }
            }
        }

        // 3. Process death spawns & bombs for newly killed units.
        for (int i = 0; i < cur_nu; ++i) {
            if (units[i].hp <= 0 && !units[i].died) {
                apply_death_effects(i);
            }
        }
    }

    // Tally outcomes on original enemies (death-spawns carry worth=0 so no double counting).
    for (int i = 0; i < orig_nu; ++i) {
        if (units[i].owner == 1 && init_hp[i] > 0) {
            double dealt = init_hp[i] - std::max(0.0, units[i].hp);
            double frac = std::clamp(dealt / units[i].max_hp, 0.0, 1.0);
            res.enemy_value_killed += units[i].worth * frac;
            if (units[i].is_backline && units[i].hp <= 0) {
                res.backline_killed += units[i].worth * 0.5;
            }
        }
    }
    double cand_hp_left = 0.0;
    for (int i = cand_start; i < cand_end; ++i) {
        if (units[i].hp > 0) {
            cand_hp_left += units[i].hp;
            if (units[i].is_building) res.own_building_hp_left += units[i].hp;
        } else if (units[i].is_swarm) {
            res.splash_deaths += 1.0;
        }
    }
    if (cand_init_hp > 0) {
        res.candidate_survive_frac = std::clamp(cand_hp_left / cand_init_hp, 0.0, 1.0);
    }
    return res;
}

}  // namespace bot
