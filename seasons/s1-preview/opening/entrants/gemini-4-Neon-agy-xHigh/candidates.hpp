#pragma once

#include "sim.hpp"
#include "state.hpp"
#include "tracker.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bot {

struct BoardSummary {
    std::array<double, 2> enemy_threat{};         // weighted threat on our side per lane
    std::array<double, 2> enemy_air_threat{};
    std::array<double, 2> enemy_ground_threat{};
    std::array<double, 2> enemy_swarm_threat{};
    std::array<double, 2> enemy_tank_hp{};
    std::array<bool, 2> enemy_has_wincon{};       // building-targeter on our side
    std::array<double, 2> front_enemy_y{32000.0, 32000.0};
    std::array<double, 2> front_enemy_x{kLeftLaneX, kRightLaneX};
    std::array<double, 2> front_enemy_speed{1500.0, 1500.0};
    std::array<bool, 2> has_enemy_in_lane{false, false};

    std::array<double, 2> enemy_back_val{};       // enemy units building push in their back (y >= 19500)
    std::array<bool, 2> enemy_has_egiant{false, false};
    std::array<bool, 2> enemy_has_hard_counter{false, false}; // live PEKKA / MK / Sparky / InfernoTower in lane!
    int enemy_back_tank_lane = -1;

    int own_siege_lane = -1;
    double own_siege_x = kLeftLaneX;
    double own_siege_y = 13500.0;

    std::array<double, 2> own_push_val{};         // our troop value per lane
    std::array<double, 2> own_front_y{0.0, 0.0};
    std::array<double, 2> own_front_x{kLeftLaneX, kRightLaneX};
    std::array<bool, 2> has_own_tank{false, false};
    std::array<double, 2> own_tank_x{kLeftLaneX, kRightLaneX};
    std::array<double, 2> own_tank_y{0.0, 0.0};
    std::array<bool, 2> has_own_gy_tank{false, false}; // >= 900 HP unit crossing bridge for Graveyard!
    std::array<bool, 2> has_own_lava{false, false};    // LavaHound alive in lane for Balloon follow-up!

    int own_building_count = 0;
    bool enemy_has_pump = false;
    double enemy_pump_x = kCenterX;
    double enemy_pump_y = 29000.0;

    bool enemy_has_siege = false;
    double enemy_siege_x = kLeftLaneX;
    double enemy_siege_y = 17500.0;

    struct EnemyInfo {
        double x, y;
        double hp, dps, speed_ups, elixir_val;
        bool flying, is_building, buildings_only, is_ranged, is_tank;
        std::string name;
    };
    std::vector<EnemyInfo> enemies;
    std::vector<EnemyInfo> enemy_buildings;

    struct OwnInfo {
        cr::Id entity_id;
        double x, y;
        double hp, max_hp, dps, elixir_val;
        bool flying, is_building, buildings_only;
        std::string name;
    };
    std::vector<OwnInfo> own_units;
};

inline BoardSummary analyze_board(const cr::Observation& obs, const OpponentTracker& tracker) {
    BoardSummary bs;
    for (const auto& e : obs.entities) {
        if (!e.position) continue;
        const int hp_val = entity_effective_hp(e);
        if (hp_val <= 0) continue;

        const double x = static_cast<double>((*e.position)[0]);
        const double y = static_cast<double>(obs.own_y((*e.position)[1]));
        const int lane = lane_of_x(x);
        const UnitProfile prof = resolve_entity_profile(e);

        if (e.owner != obs.owner) {
            BoardSummary::EnemyInfo info;
            info.x = x; info.y = y;
            info.hp = static_cast<double>(hp_val);
            info.dps = prof.dps;
            info.speed_ups = prof.speed_ups;
            info.elixir_val = prof.elixir_value;
            info.flying = prof.flying;
            info.is_building = prof.is_building;
            info.buildings_only = prof.buildings_only;
            info.is_ranged = prof.range >= 3500.0;
            info.is_tank = info.hp >= 2400.0;
            info.name = e.name;
            bs.enemies.push_back(info);

            if (prof.is_building) {
                bs.enemy_buildings.push_back(info);
                if (e.name.find("ElixirCollector") != std::string::npos) {
                    bs.enemy_has_pump = true;
                    bs.enemy_pump_x = x;
                    bs.enemy_pump_y = y;
                }
                if (e.name.find("Xbow") != std::string_view::npos || e.name.find("Mortar") != std::string_view::npos) {
                    if (y <= 20000.0) {
                        bs.enemy_has_siege = true;
                        bs.enemy_siege_x = x;
                        bs.enemy_siege_y = y;
                    }
                }
            }

            if (e.name.find("ElectroGiant") != std::string::npos) {
                bs.enemy_has_egiant[lane] = true;
            }
            if (e.name.find("Pekka") != std::string::npos || e.name.find("MegaKnight") != std::string::npos ||
                e.name.find("ZapMachine") != std::string::npos || e.name.find("Sparky") != std::string::npos ||
                e.name.find("InfernoTower") != std::string::npos) {
                bs.enemy_has_hard_counter[lane] = true;
            }
            if (y >= 19500.0 && !prof.is_building) {
                bs.enemy_back_val[lane] += info.elixir_val;
                if (info.hp >= 2600.0) {
                    bs.enemy_back_tank_lane = lane;
                }
            }

            // Threat weighting increases sharply as enemy approaches/crosses river
            if (y < 21000.0 || (prof.is_building && y < 20000.0)) {
                double prox = std::clamp((22000.0 - y) / 14000.0, 0.25, 1.5);
                if ((info.buildings_only || info.speed_ups >= 2400.0) && y < 19500.0) {
                    prox = std::max(prox, 0.95); // immediate high alert for Balloon/Hog/Ram/RoyalHogs at bridge!
                }
                const double thr = (info.hp * 0.00055 + info.dps * 0.004 + info.elixir_val * 0.55) * prox;
                bs.enemy_threat[lane] += thr;
                if (info.flying) bs.enemy_air_threat[lane] += thr;
                else bs.enemy_ground_threat[lane] += thr;
                if (info.hp <= 550.0 && !info.is_building) bs.enemy_swarm_threat[lane] += thr;
                if (info.hp >= 2200.0 && y < 19500.0) bs.enemy_tank_hp[lane] += info.hp;
                if (info.buildings_only && y < 19500.0) bs.enemy_has_wincon[lane] = true;
                if (y < bs.front_enemy_y[lane]) {
                    bs.front_enemy_y[lane] = y;
                    bs.front_enemy_x[lane] = x;
                    bs.front_enemy_speed[lane] = info.speed_ups;
                    bs.has_enemy_in_lane[lane] = true;
                }
            }
        } else {
            BoardSummary::OwnInfo info;
            info.entity_id = e.entity_id;
            info.x = x; info.y = y;
            info.hp = static_cast<double>(hp_val);
            info.max_hp = std::max(info.hp, static_cast<double>(e.max_hitpoints.value_or(hp_val)));
            info.dps = prof.dps;
            info.elixir_val = prof.elixir_value;
            info.flying = prof.flying;
            info.is_building = prof.is_building;
            info.buildings_only = prof.buildings_only;
            info.name = e.name;
            bs.own_units.push_back(info);

            if (prof.is_building && e.name.find("ElixirCollector") == std::string::npos) {
                bs.own_building_count++;
                if ((e.name.find("Xbow") != std::string::npos || e.name.find("Mortar") != std::string::npos) && y >= 12000.0) {
                    bs.own_siege_lane = lane;
                    bs.own_siege_x = x;
                    bs.own_siege_y = y;
                }
            }
            if (!prof.is_building) {
                bs.own_push_val[lane] += prof.elixir_value * std::clamp(info.hp / info.max_hp, 0.25, 1.0);
                if (y > bs.own_front_y[lane]) {
                    bs.own_front_y[lane] = y;
                    bs.own_front_x[lane] = x;
                }
                if (info.hp >= 1600.0 && y >= 7000.0 && y > bs.own_tank_y[lane]) {
                    bs.has_own_tank[lane] = true;
                    bs.own_tank_x[lane] = x;
                    bs.own_tank_y[lane] = y;
                }
                if (info.hp >= 900.0 && y >= 13500.0 && !info.flying) {
                    bs.has_own_gy_tank[lane] = true;
                }
                if (e.name.find("LavaHound") != std::string::npos && y >= 6000.0) {
                    bs.has_own_lava[lane] = true;
                }
            }
        }
    }

    // Account for burrowed / invisible enemy ghosts
    for (const auto& g : tracker.ghosts) {
        const int lane = lane_of_x(g.x);
        if (g.own_y < 18000.0) {
            bs.enemy_threat[lane] += 2.2;
            bs.enemy_ground_threat[lane] += 2.2;
            if (g.own_y < bs.front_enemy_y[lane]) {
                bs.front_enemy_y[lane] = g.own_y;
                bs.front_enemy_x[lane] = g.x;
                bs.has_enemy_in_lane[lane] = true;
            }
        }
    }
    return bs;
}

struct CandidatePlay {
    int slot = -1;
    int col = 0;
    int abs_row = 0;
    int own_row = 0;
    cr::Id card_id = 0;
    int form_code = 0;
    double cost = 0.0;
    double prior_bonus = 0.0; // tactical/macro tiebreaker & shaping
    int tag = 0;              // 0:defend, 1:offense, 2:back_invest, 3:spell, 4:cycle, 5:siege, 6:pump
};

inline bool snap_legal(const cr::Observation& obs, int slot, int col, int own_r, int& out_col, int& out_abs_r, int max_rad = 2) {
    col = std::clamp(col, 0, cr::columns - 1);
    own_r = std::clamp(own_r, 0, cr::rows - 1);
    const int base_abs = obs.own_row(own_r);
    if (obs.is_legal_cell(slot, col, base_abs)) {
        out_col = col;
        out_abs_r = base_abs;
        return true;
    }
    int best_d2 = 9999;
    bool found = false;
    for (int dr = -max_rad; dr <= max_rad; ++dr) {
        for (int dc = -max_rad; dc <= max_rad; ++dc) {
            const int c = col + dc;
            const int r = own_r + dr;
            if (c < 0 || c >= cr::columns || r < 0 || r >= cr::rows) continue;
            const int ar = obs.own_row(r);
            if (!obs.is_legal_cell(slot, c, ar)) continue;
            const int d2 = dc * dc + dr * dr;
            if (d2 < best_d2) {
                best_d2 = d2;
                out_col = c;
                out_abs_r = ar;
                found = true;
            }
        }
    }
    return found;
}

inline std::vector<CandidatePlay> generate_candidates(
    const cr::Observation& obs,
    const std::array<HandCard, cr::hand_size>& hand,
    const TowerState& ts,
    const BoardSummary& bs,
    const OpponentTracker& tracker,
    DeckArchetype arch,
    int primary_lane,
    double eff_elixir,
    bool spell_cycle_mode,
    bool defensive_lock_mode) {

    std::vector<CandidatePlay> out;
    out.reserve(96);

    const double mult = obs.elixir_multiplier.value_or(1.0);
    const bool is_double = mult >= 1.9;
    const bool near_full = eff_elixir >= 9.3;
    const double total_threat = bs.enemy_threat[0] + bs.enemy_threat[1];
    const int threat_lane = bs.enemy_threat[0] >= bs.enemy_threat[1] ? 0 : 1;
    const int other_lane = 1 - primary_lane;
    const bool recent_heavy_commit = (obs.tick - tracker.heavy_commit_tick <= 70 && tracker.heavy_commit_lane >= 0);
    const int punish_lane = recent_heavy_commit ? (1 - tracker.heavy_commit_lane) : primary_lane;

    auto add_cand = [&](const HandCard& hc, int col, int own_r, double bonus, int tag, int snap_rad = 2) {
        int lc = 0, lar = 0;
        if (!snap_legal(obs, hc.slot, col, own_r, lc, lar, snap_rad)) return;
        // Deduplicate per (slot, col, abs_row) keeping highest prior_bonus
        for (auto& existing : out) {
            if (existing.slot == hc.slot && existing.col == lc && existing.abs_row == lar) {
                if (bonus > existing.prior_bonus) {
                    existing.prior_bonus = bonus;
                    existing.tag = tag;
                }
                return;
            }
        }
        CandidatePlay cp;
        cp.slot = hc.slot;
        cp.col = lc;
        cp.abs_row = lar;
        cp.own_row = obs.own_row(lar);
        cp.card_id = hc.card_id;
        cp.form_code = hc.form_code;
        cp.cost = hc.cost;
        cp.prior_bonus = bonus;
        cp.tag = tag;
        out.push_back(cp);
    };

    for (const auto& hc : hand) {
        if (!hc.playable || hc.card_id == 0) continue;
        const CardRole& r = hc.role;

        // 1. SPELLS
        if (r.is_spell) {
            // Direct-tower spell win-cons: Goblin Barrel & Graveyard
            if (hc.card_id == cid::GoblinBarrel) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    const int tc = (lane == 0 ? 3 : 14);
                    double bon = (lane == primary_lane ? 75.0 : 25.0);
                    if (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 13000.0) bon += 140.0;
                    if (recent_heavy_commit && lane == punish_lane) bon += 110.0;
                    if (!tracker.enemy_has_small_spell_ready()) bon += 85.0;
                    if (hc.form_code == 1) bon += 90.0;
                    add_cand(hc, tc, 25, bon, 1, 1);
                    if (tracker.enemy_has_small_spell_ready()) {
                        add_cand(hc, tc, 27, bon - 15.0, 1, 1);
                    }
                }
                if (!ts.enemy_left_alive || !ts.enemy_right_alive) {
                    add_cand(hc, 9, 28, 40.0, 1, 1);
                }
                continue;
            }

            if (hc.card_id == cid::Graveyard) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    const bool has_tank = (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 13000.0) ||
                                          bs.has_own_gy_tank[lane];
                    const bool opp_low = (tracker.enemy_elixir <= 5.0 && recent_heavy_commit && lane == punish_lane);
                    if (!has_tank && !opp_low && !(is_double && near_full && total_threat < 1.5)) continue;
                    const int gc = (lane == 0 ? 2 : 15);
                    double bon = has_tank ? 210.0 : 20.0;
                    if (lane == primary_lane) bon += 50.0;
                    if (is_double) bon += 40.0;
                    add_cand(hc, gc, 25, bon, 1, 1);
                }
                continue;
            }

            if (hc.card_id == cid::Freeze) {
                // Offensive Freeze when our troops are near enemy tower!
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    if (bs.own_front_y[lane] >= 19500.0 && bs.own_push_val[lane] >= 3.0) {
                        const int tc = (lane == 0 ? 3 : 14);
                        add_cand(hc, tc, 24, 200.0, 3, 1);
                    }
                }
                // Emergency defensive Freeze if huge push right on our tower
                for (int lane = 0; lane < 2; ++lane) {
                    if (bs.enemy_threat[lane] >= 6.5 && bs.front_enemy_y[lane] <= 10500.0) {
                        add_cand(hc, static_cast<int>(bs.front_enemy_x[lane] / 1000.0),
                                 static_cast<int>(bs.front_enemy_y[lane] / 1000.0), 80.0, 3, 1);
                    }
                }
                continue;
            }

            if (hc.card_id == cid::Rage) {
                // Cast on our offensive push crossing river / hitting tower
                for (int lane = 0; lane < 2; ++lane) {
                    if (bs.own_push_val[lane] >= 4.0 && bs.own_front_y[lane] >= 16500.0) {
                        const int rc = static_cast<int>(bs.own_front_x[lane] / 1000.0);
                        const int rr = std::clamp(static_cast<int>(bs.own_front_y[lane] / 1000.0) + 1, 15, 25);
                        add_cand(hc, rc, rr, 140.0, 3, 1);
                    }
                }
                // Or kill enemy swarms (Bats/Skarmy/Goblins) with Rage splash!
                for (const auto& e : bs.enemies) {
                    if (e.hp <= 300.0 && e.y <= 17000.0) {
                        add_cand(hc, static_cast<int>(e.x / 1000.0), static_cast<int>(e.y / 1000.0), 40.0, 3, 1);
                        break;
                    }
                }
                continue;
            }

            if (hc.card_id == cid::Tornado) {
                // 1. King Tower Activation when enemy win-con/Miner/Barrel/Hog hits our Princess Tower!
                if (!ts.own_king_awake) {
                    bool added_kt = false;
                    for (const auto& e : bs.enemies) {
                        if (e.y <= 11000.0 && !e.is_building &&
                            (e.buildings_only || e.name.find("Miner") != std::string::npos ||
                             e.name.find("Goblin") != std::string::npos || e.name.find("Bandit") != std::string::npos ||
                             e.name.find("Balloon") != std::string::npos)) {
                            const int kc = (lane_of_x(e.x) == 0 ? 7 : 10);
                            add_cand(hc, kc, 4, 420.0, 3, 1);
                            added_kt = true;
                            break;
                        }
                    }
                    if (!added_kt) {
                        for (const auto& g : tracker.ghosts) {
                            if (g.own_y <= 9500.0 && (g.card_id == cid::GoblinBarrel || g.card_id == cid::Miner)) {
                                const int kc = (lane_of_x(g.x) == 0 ? 7 : 10);
                                add_cand(hc, kc, 4, 450.0, 3, 1);
                                break;
                            }
                        }
                    }
                }
                // 2. Pull enemy defenders into our Electro-Giant or Giant Skeleton or Splasher!
                for (const auto& o : bs.own_units) {
                    if ((o.name.find("ElectroGiant") != std::string::npos ||
                         o.name.find("GiantSkeleton") != std::string::npos) && o.y >= 14500.0) {
                        add_cand(hc, static_cast<int>(o.x / 1000.0), static_cast<int>(o.y / 1000.0), 220.0, 3, 1);
                    }
                }
                // 3. Defensive clump / stall on big enemy push
                for (int lane = 0; lane < 2; ++lane) {
                    if (bs.enemy_threat[lane] >= 3.5 && bs.front_enemy_y[lane] <= 14000.0) {
                        const int nc = (lane == 0 ? 5 : 12);
                        const int nr = std::clamp(static_cast<int>(bs.front_enemy_y[lane] / 1000.0) + 2, 7, 15);
                        add_cand(hc, nc, nr, 60.0, 3, 1);
                    }
                }
                continue;
            }

            // Damage spells (Fireball, Rocket, Lightning, Poison, EQ, Arrows, Zap, Snowball, Log, BarbLog, RoyalDelivery)
            // A0) Pre-emptive small spell on incoming GoblinBarrel / Miner / Drill ghost!
            if (r.is_small_spell) {
                for (const auto& g : tracker.ghosts) {
                    if (g.own_y <= 11000.0 && (g.card_id == cid::GoblinBarrel || g.card_id == cid::GoblinDrill)) {
                        const int gc = static_cast<int>(g.x / 1000.0);
                        const int gr = (hc.card_id == cid::Log || hc.card_id == cid::BarbLog)
                                           ? std::max(3, static_cast<int>(g.own_y / 1000.0) - 2)
                                           : static_cast<int>(g.own_y / 1000.0);
                        add_cand(hc, gc, gr, 220.0, 3, 1);
                    }
                }
            }

            // A) Enemy cluster targeting (individual + pairwise midpoints + enemy+tower clip midpoints!)
            const double lead_s = std::min(1.6, r.spell_delay_s);
            struct SpellSpot { double x, y, val, cluster_val; bool clips_tower; };
            std::vector<SpellSpot> spots;

            struct PredE { double x, y, hp, val; bool is_reset; const BoardSummary::EnemyInfo* ref; };
            std::vector<PredE> pe;
            pe.reserve(bs.enemies.size());
            for (const auto& e : bs.enemies) {
                if (e.flying && (hc.card_id == cid::Log || hc.card_id == cid::BarbLog || hc.card_id == cid::Earthquake)) {
                    continue;
                }
                const double py = std::clamp(e.y - e.speed_ups * lead_s * 0.75, 5000.0, 30500.0);
                const bool is_reset =
                    (e.name.find("Inferno") != std::string::npos || e.name.find("Sparky") != std::string::npos ||
                     e.name.find("ZapMachine") != std::string::npos || e.name.find("MightyMiner") != std::string::npos ||
                     e.name.find("Prince") != std::string::npos || e.name.find("BattleRam") != std::string::npos ||
                     e.name.find("RamRider") != std::string::npos);
                pe.push_back({e.x, py, e.hp, e.elixir_val, is_reset, &e});
            }

            auto eval_spell_pt = [&](double px, double py) {
                double cval = 0.0;
                int kills = 0;
                bool high_prio = false;
                bool hits_reset = false;
                for (const auto& e2 : pe) {
                    if (dist(px, py, e2.x, e2.y) <= r.spell_radius + 400.0) {
                        cval += e2.val;
                        if (e2.hp <= r.spell_troop_dmg * 1.05) ++kills;
                        if (e2.is_reset) hits_reset = true;
                        if (e2.ref->name.find("Sparky") != std::string::npos ||
                            e2.ref->name.find("ZapMachine") != std::string::npos ||
                            e2.ref->name.find("ElixirCollector") != std::string::npos ||
                            e2.ref->name.find("Xbow") != std::string::npos ||
                            e2.ref->name.find("Mortar") != std::string::npos) {
                            high_prio = true;
                        }
                    }
                }
                if (cval <= 0.1) return;
                const int elane = lane_of_x(px);
                const bool clips_t = ts.enemy_lane_alive(elane) &&
                                     dist(px, py, lane_x(elane), kEnemyPrincessY) <= r.spell_radius + 1300.0;

                if (hc.card_id == cid::Rocket && py >= 16500.0) {
                    if (!high_prio && (kills == 0 || (clips_t ? cval < 3.4 : cval < 6.0))) return;
                }
                if (hc.card_id == cid::Lightning && py >= 16500.0) {
                    if (!clips_t && !high_prio && cval < 6.0) return;
                    if (clips_t && cval < 3.4 && !high_prio) return;
                }
                if ((hc.card_id == cid::Fireball || hc.card_id == cid::Poison) && py >= 17500.0) {
                    if (!high_prio && kills == 0 && cval < 4.0 && !(clips_t && cval >= 3.0)) return;
                }
                // Only filter Zap when it neither kills anything nor resets an inferno/sparky/charger!
                if (hc.card_id == cid::Zap && kills == 0 && !hits_reset) return;
                // Don't waste Snowball on a random healthy enemy on enemy half with no push & no tower clip!
                if (hc.card_id == cid::Snowball && py >= 16500.0 && kills == 0 && !clips_t &&
                    bs.own_push_val[elane] < 2.0) return;

                double cast_y = py;
                if (hc.card_id == cid::Log) cast_y = std::clamp(py - 3200.0, 4500.0, 15500.0);
                else if (hc.card_id == cid::BarbLog) cast_y = std::clamp(py - 2800.0, 4500.0, 15500.0);
                else if (hc.card_id == cid::RoyalDelivery) {
                    if (py > 15500.0) return;
                    cast_y = std::clamp(py - 1200.0, 4500.0, 15500.0);
                }
                spots.push_back({px, cast_y, cval, cval + kills * 1.1, clips_t});
                // Log bridge-chip spot: casting at row 15 hits bridge troops AND rolls straight into enemy Princess Tower!
                if (hc.card_id == cid::Log && py >= 14500.0 && ts.enemy_lane_alive(elane) &&
                    std::abs(px - lane_x(elane)) <= 2400.0) {
                    spots.push_back({lane_x(elane), 15500.0, cval, cval + kills * 1.1 + 1.2, true});
                }
            };

            const int npe = std::min(10, static_cast<int>(pe.size()));
            for (int i = 0; i < npe; ++i) {
                eval_spell_pt(pe[i].x, pe[i].y);
                for (int j = i + 1; j < npe; ++j) {
                    if (dist(pe[i].x, pe[i].y, pe[j].x, pe[j].y) <= r.spell_radius * 1.95) {
                        eval_spell_pt(0.5 * (pe[i].x + pe[j].x), 0.5 * (pe[i].y + pe[j].y));
                    }
                }
                if (r.spell_crown_dmg > 0.0 && hc.card_id != cid::Log && hc.card_id != cid::BarbLog) {
                    const int elane = lane_of_x(pe[i].x);
                    if (ts.enemy_lane_alive(elane)) {
                        const double tx = lane_x(elane), ty = kEnemyPrincessY;
                        if (dist(pe[i].x, pe[i].y, tx, ty) <= r.spell_radius * 1.95 + 1100.0) {
                            eval_spell_pt(0.55 * pe[i].x + 0.45 * tx, 0.55 * pe[i].y + 0.45 * ty);
                        }
                    }
                }
            }
            std::sort(spots.begin(), spots.end(), [](const SpellSpot& a, const SpellSpot& b) {
                return (a.cluster_val + (a.clips_tower ? 2.5 : 0.0)) > (b.cluster_val + (b.clips_tower ? 2.5 : 0.0));
            });
            int added = 0;
            for (const auto& sp : spots) {
                if (added >= 7) break;
                const int sc = static_cast<int>(sp.x / 1000.0);
                const int sr = static_cast<int>(sp.y / 1000.0);
                if (!ts.enemy_king_awake && ts.enemy_left_alive && ts.enemy_right_alive) {
                    if (dist(cell_x(sc), cell_own_y(sr), kCenterX, kEnemyKingY) < r.spell_radius + 1400.0) {
                        continue;
                    }
                }
                add_cand(hc, sc, sr, sp.clips_tower ? 50.0 : 10.0, 3, 1);
                ++added;
            }

            // B) Enemy Elixir Collector / Building + Tower clip!
            if (bs.enemy_has_pump && (hc.card_id == cid::Fireball || hc.card_id == cid::Rocket ||
                                      hc.card_id == cid::Lightning || hc.card_id == cid::Poison ||
                                      hc.card_id == cid::Earthquake)) {
                add_cand(hc, static_cast<int>(bs.enemy_pump_x / 1000.0),
                         static_cast<int>(bs.enemy_pump_y / 1000.0), 180.0, 3, 1);
            }
            if (hc.card_id == cid::Earthquake || hc.card_id == cid::Fireball ||
                hc.card_id == cid::Lightning || hc.card_id == cid::Poison) {
                for (const auto& eb : bs.enemy_buildings) {
                    // Aim slightly toward enemy Princess Tower to clip both!
                    const int blane = lane_of_x(eb.x);
                    const double tx = lane_x(blane);
                    const double ty = kEnemyPrincessY;
                    double ax = eb.x, ay = eb.y;
                    if (dist(eb.x, eb.y, tx, ty) <= r.spell_radius * 1.8) {
                        ax = 0.55 * eb.x + 0.45 * tx;
                        ay = 0.55 * eb.y + 0.45 * ty;
                    }
                    double bon = (hc.card_id == cid::Earthquake ? 180.0 : 90.0);
                    if (bs.own_push_val[blane] >= 3.0) bon += 140.0;
                    add_cand(hc, static_cast<int>(ax / 1000.0), static_cast<int>(ay / 1000.0), bon, 3, 1);
                }
            }

            // B2) Offensive Lightning / Fireball / Poison support for our active bridge push!
            if (hc.card_id == cid::Lightning || hc.card_id == cid::Fireball || hc.card_id == cid::Poison) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    if (bs.own_push_val[lane] < 3.5 || bs.own_front_y[lane] < 13500.0) continue;
                    // Count enemy defenders near enemy tower in this lane
                    double def_val = 0.0;
                    double sx = lane_x(lane), sy = kEnemyPrincessY - 1500.0;
                    int def_cnt = 0;
                    for (const auto& e : bs.enemies) {
                        if (dist(e.x, e.y, lane_x(lane), kEnemyPrincessY - 1500.0) <= r.spell_radius + 1200.0) {
                            def_val += e.elixir_val;
                            sx += e.x; sy += e.y;
                            ++def_cnt;
                        }
                    }
                    if (def_cnt >= 1 && def_val >= (hc.card_id == cid::Lightning ? 4.0 : 3.0)) {
                        const double ax = sx / (def_cnt + 1);
                        const double ay = sy / (def_cnt + 1);
                        add_cand(hc, static_cast<int>(ax / 1000.0), static_cast<int>(ay / 1000.0), 190.0, 3, 1);
                    }
                }
            }

            // C) Direct Tower Lethal / Spell Cycle / Tiebreaker Crunch / Tower+Troop Clip
            if (r.spell_crown_dmg > 0.0) {
                const bool is_ot = (obs.phase == "overtime" || obs.phase == "tiebreaker");
                const int rem_ms_now = obs.remaining_ms.value_or(120000);
                const bool tb_crunch = is_ot && rem_ms_now <= 55000 &&
                                       (ts.own_lowest_hp() <= ts.enemy_lowest_hp() + 500.0);
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    const double thp = ts.enemy_lane_hp(lane);
                    const int tc = (lane == 0 ? 3 : 14);
                    const int tr = (hc.card_id == cid::Log) ? 15 : 25;
                    const bool lethal = (thp <= r.spell_crown_dmg * 1.02);
                    const bool rocket_cycle = (hc.card_id == cid::Rocket && is_double && eff_elixir >= 8.5 &&
                                               total_threat < 1.6 && (is_ot || thp <= 1850.0 || arch == DeckArchetype::LogBait));
                    const bool tb_spell = tb_crunch && total_threat < 1.6 && eff_elixir >= hc.cost + 2.4 &&
                                          lane == ts.enemy_lowest_lane() &&
                                          (hc.card_id == cid::Rocket || hc.card_id == cid::Fireball ||
                                           hc.card_id == cid::Poison || hc.card_id == cid::Earthquake ||
                                           hc.card_id == cid::Lightning || hc.card_id == cid::Log);
                    const bool want_cycle = lethal || spell_cycle_mode || rocket_cycle || tb_spell ||
                                            (is_double && eff_elixir >= 8.8 && r.is_big_spell && total_threat < 2.0 &&
                                             (hc.card_id == cid::Rocket || hc.card_id == cid::Fireball ||
                                              hc.card_id == cid::Poison || hc.card_id == cid::Earthquake));
                    bool troop_at_tower = false;
                    for (const auto& e : bs.enemies) {
                        if (dist(e.x, e.y, lane_x(lane), kEnemyPrincessY) <= r.spell_radius + 1400.0 &&
                            e.elixir_val >= 2.5) {
                            troop_at_tower = true;
                            break;
                        }
                    }
                    if (lethal || want_cycle || troop_at_tower) {
                        double bon = 40.0;
                        if (lethal) bon = 2500.0;
                        else if (rocket_cycle && lane == ts.enemy_lowest_lane()) bon = 1050.0;
                        else if (tb_spell) bon = hc.cost * 195.0;
                        else if (spell_cycle_mode && lane == ts.enemy_lowest_lane()) bon = hc.cost * 155.0;
                        else if (troop_at_tower) bon = 175.0;
                        add_cand(hc, tc, tr, bon, 3, 1);
                    }
                }
            }
            continue;
        }

        // 2. ELIXIR COLLECTOR
        if (r.is_pump) {
            if (total_threat < 2.5 && !defensive_lock_mode &&
                (obs.remaining_ms.value_or(100000) > 45000 || obs.phase == "normal")) {
                const double bon = (eff_elixir >= 8.5 ? 260.0 : 120.0) + (is_double ? 60.0 : 0.0);
                // Center in front of King if safe, or corner behind healthier Princess Tower
                const int safe_lane = ts.own_left_hp >= ts.own_right_hp ? 0 : 1;
                add_cand(hc, 8, 7, bon, 6, 2);
                add_cand(hc, safe_lane == 0 ? 2 : 15, 2, bon - 15.0, 6, 2);
            }
            continue;
        }

        // 3. SIEGE BUILDINGS (X-Bow & Mortar)
        if (r.is_siege_building) {
            if (bs.enemy_has_siege) {
                const int slane = lane_of_x(bs.enemy_siege_x);
                const int dc = (slane == 0 ? 5 : 12);
                add_cand(hc, dc, 11, 140.0, 0, 2);
            }
            // Offensive bridge siege ONLY when board threat is low!
            if (!defensive_lock_mode && !bs.enemy_has_siege && total_threat < 2.8) {
                const int oc = (primary_lane == 0 ? 4 : 13);
                double bon = 160.0;
                if (eff_elixir >= 7.5) bon += 70.0;
                if (recent_heavy_commit && primary_lane == punish_lane) bon += 120.0;
                if (bs.own_push_val[primary_lane] >= 2.0) bon += 65.0;
                if (hc.form_code == 1) bon += 70.0;
                add_cand(hc, oc, 14, bon, 5, 1);
                add_cand(hc, primary_lane == 0 ? 3 : 14, 14, bon - 10.0, 5, 1);
            }
            if (!defensive_lock_mode && !bs.enemy_has_siege && total_threat < 2.2 &&
                ts.enemy_lane_alive(other_lane) && bs.enemy_threat[other_lane] < 2.0) {
                const int oc = (other_lane == 0 ? 4 : 13);
                double bon = 110.0;
                if (recent_heavy_commit && other_lane == punish_lane) bon += 140.0;
                add_cand(hc, oc, 14, bon, 5, 1);
            }
            // Defensive center siege (great for pulling Hog/Giant and sniping pushes!)
            if (total_threat >= 1.5 || defensive_lock_mode) {
                const int dc = (threat_lane == 0 ? 9 : 8);
                add_cand(hc, dc, 10, 120.0, 0, 2);
                if (!ts.own_lane_alive(threat_lane)) {
                    add_cand(hc, threat_lane == 0 ? 7 : 10, 6, 130.0, 0, 2); // pocket King guard!
                }
            }
            continue;
        }

        // 4. GOBLIN DRILL (Direct-on-tower building win-con!)
        if (hc.card_id == cid::GoblinDrill) {
            for (int lane = 0; lane < 2; ++lane) {
                if (!ts.enemy_lane_alive(lane)) continue;
                const int dc = (lane == 0 ? 2 : 15);
                double bon = (lane == primary_lane ? 160.0 : 50.0);
                if (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 12000.0) bon += 180.0;
                if (recent_heavy_commit && lane == punish_lane) bon += 200.0;
                add_cand(hc, dc, 25, bon, 1, 1);
                add_cand(hc, lane == 0 ? 3 : 14, 24, bon - 15.0, 1, 1);
            }
            // Emergency defensive pull against Hog/Ram/Giant
            if (bs.enemy_has_wincon[threat_lane] && bs.enemy_threat[threat_lane] >= 3.5) {
                add_cand(hc, threat_lane == 0 ? 8 : 9, 10, 40.0, 0, 2);
            }
            continue;
        }

        // 5. DEFENSIVE BUILDINGS (Cannon, Tesla, BombTower, InfernoTower, GoblinHut, GoblinCage, Tombstone)
        if (r.is_defensive_building) {
            // Optimal anti-Hog / anti-Giant / anti-Balloon pull spots (avoid wasting building on a lone Princess!)
            const bool real_bldg_threat = bs.enemy_has_wincon[threat_lane] || bs.enemy_tank_hp[threat_lane] >= 1200.0 ||
                                          bs.enemy_threat[threat_lane] >= 2.0;
            if (real_bldg_threat) {
                const int c_high = (threat_lane == 0 ? 9 : 8);
                const int c_same = (threat_lane == 0 ? 7 : 10);
                double bon = bs.enemy_has_wincon[threat_lane] ? 260.0 : 115.0;
                if (hc.card_id == cid::InfernoTower && (bs.enemy_tank_hp[threat_lane] >= 3400.0 || bs.enemy_has_wincon[threat_lane])) {
                    bon += 260.0;
                }
                if (hc.card_id == cid::BombTower && bs.enemy_swarm_threat[threat_lane] >= 1.2) bon += 160.0;
                if (hc.form_code == 1) bon += 90.0;
                add_cand(hc, c_high, 10, bon, 0, 2);
                add_cand(hc, c_same, 11, bon + 15.0, 0, 2);
                if (!ts.own_lane_alive(threat_lane)) {
                    // Pocket defense building guarding King Tower!
                    add_cand(hc, threat_lane == 0 ? 7 : 10, 7, bon + 30.0, 0, 2);
                }
                // High anti-RG / anti-Siege placement
                if (bs.enemy_has_siege || bs.front_enemy_y[threat_lane] >= 13000.0) {
                    add_cand(hc, threat_lane == 0 ? 5 : 12, 13, bon, 0, 2);
                }
            } else if (near_full || hc.card_id == cid::GoblinHut || hc.card_id == cid::Tombstone || hc.card_id == cid::GoblinCage || hc.card_id == cid::Tesla) {
                const bool passive_ok = (hc.card_id == cid::GoblinHut || hc.card_id == cid::Tombstone ||
                                         hc.card_id == cid::GoblinCage || hc.card_id == cid::Tesla);
                if (passive_ok && eff_elixir >= 8.2) {
                    add_cand(hc, 8, 10, 110.0, 4, 2);
                } else if (eff_elixir >= 9.5) {
                    add_cand(hc, 8, 9, 20.0, 4, 2);
                }
            }
            // Protect offensive X-Bow / Mortar with Tesla!
            if (hc.card_id == cid::Tesla && arch == DeckArchetype::Siege) {
                for (const auto& o : bs.own_units) {
                    if (o.is_building && o.y >= 12000.0) {
                        const int sc = static_cast<int>(o.x / 1000.0) + (lane_of_x(o.x) == 0 ? 2 : -2);
                        add_cand(hc, sc, 13, 250.0, 5, 2);
                    }
                }
            }
            continue;
        }

        // 6. MINER (Direct-on-tower + Snipe enemy backline / pump / siege)
        if (hc.card_id == cid::Miner) {
            // Snipe Elixir Collector or Siege building
            if (bs.enemy_has_pump) {
                add_cand(hc, static_cast<int>(bs.enemy_pump_x / 1000.0),
                         static_cast<int>(bs.enemy_pump_y / 1000.0) - 1, 240.0, 1, 1);
            }
            // Snipe fragile high-value enemy ranged (Princess, DartGoblin, Firecracker, MagicArcher, Wizard, Musketeer)
            for (const auto& e : bs.enemies) {
                if (e.is_ranged && !e.is_building && !e.flying && e.y >= 15000.0 && e.y <= 25000.0 && e.elixir_val >= 3.0) {
                    add_cand(hc, static_cast<int>(e.x / 1000.0), static_cast<int>(e.y / 1000.0), 140.0, 0, 1);
                    break;
                }
            }
            // Chip enemy Princess Tower (safe outer corner so dormant King isn't woken!)
            if (!defensive_lock_mode) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    const int mc = (lane == 0 ? 2 : 15);
                    double bon = (lane == primary_lane ? 120.0 : 30.0);
                    if (bs.own_push_val[lane] >= 2.0) bon += 140.0; // tank for Bats / Wall Breakers / Minions!
                    if (recent_heavy_commit && lane == punish_lane) bon += 120.0;
                    add_cand(hc, mc, 26, bon, 1, 1);
                }
            }
            // Defensive Miner if urgent
            if (bs.enemy_threat[threat_lane] >= 4.0) {
                add_cand(hc, static_cast<int>(bs.front_enemy_x[threat_lane] / 1000.0),
                         std::clamp(static_cast<int>(bs.front_enemy_y[threat_lane] / 1000.0) - 1, 5, 14), 10.0, 0, 2);
            }
            continue;
        }

        // 7. TROOPS: HEAVY BEATDOWN TANKS (Golem, LavaHound, E-Giant, GoblinGiant, Giant, PEKKA, MK, GiantSkeleton)
        if (r.is_heavy_tank) {
            const bool is_pure_beatdown_tank = (hc.card_id == cid::Golem || hc.card_id == cid::LavaHound ||
                                                hc.card_id == cid::ElectroGiant || hc.card_id == cid::GoblinGiant ||
                                                hc.card_id == cid::Giant);
            const bool is_defensive_tank = (hc.card_id == cid::Pekka || hc.card_id == cid::MegaKnight ||
                                            hc.card_id == cid::GiantSkeleton);

            // Back-corner investment behind King Tower
            if (!defensive_lock_mode && total_threat < (is_double ? 4.5 : 2.2) &&
                (eff_elixir >= hc.cost + 0.1 || eff_elixir >= 9.0)) {
                const bool ok_1x = (hc.cost <= 6.0) || (eff_elixir >= hc.cost + 0.3 && total_threat < 1.8);
                if (is_double || ok_1x) {
                    const int bc = (primary_lane == 0 ? 3 : 14);
                    double bon = is_pure_beatdown_tank ? (is_double ? 250.0 : 155.0) : 85.0;
                    if (arch == DeckArchetype::HeavyBeatdown || arch == DeckArchetype::AirBeatdown) bon += 95.0;
                    if (tracker.enemy_elixir <= eff_elixir - 1.0) bon += 60.0;
                    add_cand(hc, bc, 1, bon, 2, 2);
                }
            }

            // Bridge tank in front of our existing counterpush (or E-Giant / GoblinGiant bridge punish!)
            for (int lane = 0; lane < 2; ++lane) {
                if (!ts.enemy_lane_alive(lane) && ts.enemy_king_alive) continue;
                const bool has_counterpush = (bs.own_push_val[lane] >= 2.2 && bs.own_front_y[lane] >= 8000.0 && bs.own_front_y[lane] <= 18500.0);
                const bool bridge_punish = (hc.card_id == cid::ElectroGiant || hc.card_id == cid::GoblinGiant) &&
                                           !defensive_lock_mode && total_threat < 2.2 &&
                                           ((recent_heavy_commit && lane == punish_lane) || (is_double && eff_elixir >= 8.5 && lane == primary_lane));
                if (has_counterpush || bridge_punish) {
                    const int fc = (lane == 0 ? 3 : 14);
                    double bbon = is_pure_beatdown_tank ? (is_double ? 220.0 : 145.0) : 80.0;
                    if (hc.form_code == 1) bbon += 60.0;
                    add_cand(hc, fc, 14, bbon, 1, 2);
                }
            }

            // Defensive tank kite/block that immediately converts into counterpush (e.g. GoblinGiant/Giant/E-Giant in OT!)
            if (is_pure_beatdown_tank && bs.enemy_ground_threat[threat_lane] >= 2.5 && eff_elixir >= hc.cost + 0.5) {
                const int kc = (threat_lane == 0 ? 9 : 8);
                const int kr = std::clamp(static_cast<int>(bs.front_enemy_y[threat_lane] / 1000.0) - 2, 7, 13);
                add_cand(hc, kc, kr, 40.0, 0, 2);
            }

            // Pocket drop when 1 enemy Princess Tower is down!
            if (!ts.enemy_left_alive || !ts.enemy_right_alive) {
                const int pc = !ts.enemy_left_alive ? 7 : 10;
                if (!defensive_lock_mode && total_threat < 3.5) {
                    add_cand(hc, pc, 19, 220.0, 1, 2);
                }
            }

            // Defensive drop for PEKKA / Mega Knight / Giant Skeleton
            if (is_defensive_tank && bs.enemy_threat[threat_lane] >= 2.0) {
                const int ec = static_cast<int>(bs.front_enemy_x[threat_lane] / 1000.0);
                const double py = std::clamp(bs.front_enemy_y[threat_lane] - bs.front_enemy_speed[threat_lane] * 1.1, 6000.0, 15000.0);
                const int er = std::clamp(static_cast<int>(py / 1000.0), 6, 14);
                double bon = (hc.card_id == cid::MegaKnight && bs.enemy_ground_threat[threat_lane] >= 2.8) ? 300.0 : 150.0;
                if (hc.card_id == cid::Pekka && bs.enemy_tank_hp[threat_lane] >= 2200.0) bon += 260.0;
                if (hc.form_code == 1) bon += 110.0;
                add_cand(hc, ec, er, bon, 0, 2);
                // Mega Knight / Giant Skeleton stomp onto enemy backline clump behind tank!
                for (const auto& e : bs.enemies) {
                    if (!e.flying && !e.is_building && e.is_ranged && e.y <= 16500.0 && e.y >= 7000.0 && lane_of_x(e.x) == threat_lane) {
                        add_cand(hc, static_cast<int>(e.x / 1000.0), static_cast<int>(e.y / 1000.0), bon + 90.0, 0, 2);
                        break;
                    }
                }
            }

            // Royal Giant is ALSO a fast bridge win-con! (NEVER drop RG straight into a live PEKKA/InfernoTower!)
            if (hc.card_id == cid::RoyalGiant && !defensive_lock_mode) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    if (bs.enemy_threat[lane] < 4.0) {
                        double bon = (lane == primary_lane ? 170.0 : 50.0);
                        if (bs.enemy_has_hard_counter[lane]) bon -= 420.0;
                        if (bs.enemy_has_hard_counter[1 - lane]) bon += 220.0; // punish opposite lane!
                        if (bs.own_push_val[lane] >= 2.5) bon += 130.0;
                        if (recent_heavy_commit && lane == punish_lane) bon += 200.0;
                        if (hc.form_code == 1) bon += 140.0;
                        add_cand(hc, lane == 0 ? 3 : 14, 14, bon, 1, 1);
                    }
                }
            }
            continue;
        }

        // 8. FAST / BRIDGE WIN-CONS (Hog, RamRider, BattleRam, RoyalHogs, Balloon, MinionGiant, WallBreakers, SkelBarrel, E-Golem)
        if (r.is_fast_wincon) {
            if (!defensive_lock_mode) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    // Don't feed naked win-con into massive enemy counterpush in same lane unless punishing opposite!
                    if (bs.enemy_threat[lane] >= 5.5 && hc.card_id != cid::RamRider) continue;

                    double bon = (lane == primary_lane ? 80.0 : 30.0);
                    if (!r.is_flying && bs.enemy_has_hard_counter[lane]) bon -= 320.0;
                    if (!r.is_flying && bs.enemy_has_hard_counter[1 - lane]) bon += 150.0;
                    if (recent_heavy_commit && lane == punish_lane) bon += 150.0;
                    if (bs.own_push_val[lane] >= 2.5) bon += 100.0;
                    if (!tracker.enemy_has_building_ready() &&
                        (hc.card_id == cid::HogRider || hc.card_id == cid::RoyalHogs ||
                         hc.card_id == cid::Balloon || hc.card_id == cid::RamRider)) {
                        bon += 75.0;
                    }
                    if (hc.form_code == 1) bon += 75.0;

                    if (hc.card_id == cid::ElixirGolem) {
                        if (bs.own_push_val[lane] < 3.0 && eff_elixir < 9.0) bon -= 220.0;
                        else bon += 110.0;
                    }
                    if (hc.card_id == cid::Balloon) {
                        if (bs.has_own_lava[lane]) bon += 260.0;
                        else if (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 10000.0) bon += 170.0;
                    }

                    // Pig-push outer bridge tile bypasses far buildings!
                    const int outer_c = (lane == 0 ? 1 : 16);
                    const int std_c = (lane == 0 ? 3 : 14);
                    if (hc.card_id == cid::HogRider || hc.card_id == cid::Balloon || hc.card_id == cid::MinionGiant) {
                        add_cand(hc, outer_c, 14, bon + 15.0, 1, 1);
                    }
                    add_cand(hc, std_c, 14, bon, 1, 1);
                }

                // Split-lane Royal Hogs / Wall Breakers at river center!
                if (hc.card_id == cid::RoyalHogs || hc.card_id == cid::WallBreakers) {
                    if (ts.enemy_left_alive && ts.enemy_right_alive) {
                        double sbon = 130.0;
                        if (arch == DeckArchetype::SplitLane) sbon += 90.0;
                        if (tracker.enemy_has_big_spell_ready()) sbon += 70.0;
                        add_cand(hc, 8, 14, sbon, 1, 1);
                    }
                }

                // Pocket drop when 1 enemy Princess Tower is down!
                if (!ts.enemy_left_alive || !ts.enemy_right_alive) {
                    const int pc = !ts.enemy_left_alive ? 7 : 10;
                    add_cand(hc, pc, 19, 185.0, 1, 2);
                }

                // Back-play E-Golem / MinionGiant / Balloon in double elixir if building push
                if ((hc.card_id == cid::ElixirGolem || hc.card_id == cid::MinionGiant) && near_full && total_threat < 1.5) {
                    add_cand(hc, primary_lane == 0 ? 3 : 14, 2, 70.0, 2, 2);
                }
            }
            // Defensive Ram Rider / Battle Ram kite in emergency!
            if ((hc.card_id == cid::RamRider || hc.card_id == cid::BattleRam) && bs.enemy_threat[threat_lane] >= 4.5) {
                add_cand(hc, threat_lane == 0 ? 9 : 8, 11, 50.0, 0, 2);
            }
            continue;
        }

        // 9. ROYAL RECRUITS (Split-lane powerhouse!)
        if (hc.card_id == cid::RoyalRecruits) {
            if (total_threat >= 2.0) {
                add_cand(hc, 8, 10, 160.0, 0, 2);
                add_cand(hc, 8, 12, 140.0, 0, 2);
            } else if (eff_elixir >= 7.5) {
                add_cand(hc, 8, 4, 190.0 + (hc.form_code == 1 ? 80.0 : 0.0), 2, 2);
            }
            continue;
        }

        // 10. GENERAL TROOPS (Defense, Kite, Anti-Air, Support, Counterpush, Bridge Spam, Cycle)
        // A) Defensive placements against threats in BOTH lanes (WITH LEAD PREDICTION!)
        for (int lane = 0; lane < 2; ++lane) {
            if (bs.enemy_threat[lane] < 0.7) continue;
            const bool only_air = (bs.enemy_air_threat[lane] > 0.5 && bs.enemy_ground_threat[lane] < 0.4);
            if (only_air && !r.is_anti_air && !r.is_mini_tank) continue; // don't play ground-only into pure air!

            const int fc = std::clamp(static_cast<int>(bs.front_enemy_x[lane] / 1000.0), 1, 16);
            // Predict where the front enemy will be 1.35s from now when our unit finishes deploying!
            const double pred_y = std::clamp(bs.front_enemy_y[lane] - bs.front_enemy_speed[lane] * 1.35, 6500.0, 15000.0);
            const int pred_r = std::clamp(static_cast<int>(pred_y / 1000.0), 6, 14);
            const int fr = std::clamp(static_cast<int>(bs.front_enemy_y[lane] / 1000.0), 5, 15);

            // Spot 1: Center kite (pulls melee/ground troops into BOTH Princess Towers!)
            if (!r.is_ranged && !r.is_flying) {
                const int kite_c = (lane == 0 ? 9 : 8);
                const int kite_r = std::clamp(pred_r, 8, 13);
                double kbon = (r.is_mini_tank || r.is_cycle) ? 95.0 : 40.0;
                if (hc.card_id == cid::IceGolem) kbon += 90.0;
                if (hc.card_id == cid::Fisherman && !ts.own_king_awake && bs.enemy_has_wincon[lane]) {
                    // Fisherman King Tower activation spot!
                    add_cand(hc, lane == 0 ? 7 : 10, 6, 280.0, 0, 2);
                }
                add_cand(hc, kite_c, kite_r, kbon, 0, 2);
            }

            // Spot 2: Lead-predicted direct intercept & Tower-guard / Pocket-King-guard spot!
            if (!r.is_ranged) {
                double dbon = 75.0;
                if (r.is_tank_killer && bs.enemy_tank_hp[lane] >= 1800.0) dbon += 170.0;
                if (r.is_splash && bs.enemy_swarm_threat[lane] >= 1.0) dbon += 160.0;
                if (r.is_swarm && bs.enemy_has_wincon[lane] && !tracker.enemy_has_small_spell_ready() && !bs.enemy_has_egiant[lane]) {
                    dbon += 120.0;
                }
                if (r.is_swarm && bs.enemy_has_egiant[lane]) dbon -= 220.0;
                add_cand(hc, fc, pred_r, dbon, 0, 2);
                if (!ts.own_lane_alive(lane)) {
                    // CRITICAL POCKET DEFENSE: intercept diagonally between pocket enemy and OUR KING TOWER!
                    const int px = std::clamp(static_cast<int>((0.55 * bs.front_enemy_x[lane] + 0.45 * kCenterX) / 1000.0), 4, 13);
                    const int py = std::clamp(static_cast<int>((0.55 * bs.front_enemy_y[lane] + 0.45 * kOwnKingY) / 1000.0), 4, 10);
                    add_cand(hc, px, py, dbon + 45.0, 0, 2);
                    add_cand(hc, lane == 0 ? 7 : 10, 5, dbon + 30.0, 0, 2);
                } else if (bs.front_enemy_y[lane] <= 15500.0) {
                    add_cand(hc, lane == 0 ? 3 : 14, 8, dbon - 5.0, 0, 2);
                }
            }

            // Spot 2b: BACKLINE SNIPE! Drop Valkyrie/Knight/MiniPekka/DarkPrince/Bandit/Ghost/Barbs/Lumberjack/Prince
            // directly onto enemy ranged support (Wizard/Witch/Musketeer/Sparky/Bowler/E-Wiz) behind an enemy tank!
            if (!r.is_ranged && !r.is_flying && (r.is_mini_tank || r.is_tank_killer || r.is_splash) &&
                bs.enemy_tank_hp[lane] >= 2000.0) {
                for (const auto& e : bs.enemies) {
                    if (!e.flying && !e.is_building && e.is_ranged && e.elixir_val >= 2.5 &&
                        lane_of_x(e.x) == lane && e.y >= 7500.0 && e.y <= 16000.0) {
                        add_cand(hc, static_cast<int>(e.x / 1000.0), static_cast<int>(e.y / 1000.0), 190.0, 0, 2);
                        break;
                    }
                }
            }

            // Spot 2c: Direct counter to enemy offensive X-Bow / Mortar at the river!
            if (bs.enemy_has_siege && lane_of_x(bs.enemy_siege_x) == lane && !r.is_cycle) {
                const int sc = std::clamp(static_cast<int>(bs.enemy_siege_x / 1000.0), 2, 15);
                add_cand(hc, sc, 14, r.is_mini_tank || r.is_tank_killer ? 210.0 : 120.0, 0, 2);
            }

            // Spot 3: Safe ranged / anti-air defense (NEVER drop in dead corner if own lane Princess Tower is down!)
            if (r.is_ranged || r.is_anti_air || r.is_flying) {
                double rbon = 85.0;
                if (r.is_anti_air && bs.enemy_air_threat[lane] >= 0.8) rbon += 230.0;
                if (r.is_splash && bs.enemy_swarm_threat[lane] >= 0.9) rbon += 130.0;
                if (hc.card_id == cid::Sparky && bs.enemy_ground_threat[lane] >= 2.0) rbon += 140.0;
                if (hc.card_id == cid::Hunter) {
                    add_cand(hc, fc, pred_r, rbon + 210.0, 0, 2);
                    add_cand(hc, fc, std::clamp(pred_r - 1, 6, 13), rbon + 170.0, 0, 2);
                } else if (!ts.own_lane_alive(lane)) {
                    // CRITICAL: Own Princess Tower is DEAD -> defend from SAFE side of King Tower, NEVER the empty dead corner!
                    const int kc = (lane == 0 ? 11 : 6);
                    add_cand(hc, kc, 5, rbon + 40.0, 0, 2);
                    add_cand(hc, 9, 1, rbon + 15.0, 0, 2);
                } else {
                    const int rc = (lane == 0 ? 6 : 11);
                    const int rr = std::clamp(pred_r - 3, 4, 11);
                    add_cand(hc, rc, rr, rbon, 0, 2);
                    add_cand(hc, lane == 0 ? 1 : 16, std::clamp(pred_r - 2, 5, 10), rbon - 10.0, 0, 2);
                }
            }

            // Spot 4: Anti-Barrel / Anti-Miner / Anti-Drill drop right on our Princess Tower!
            for (const auto& g : tracker.ghosts) {
                if (g.own_y <= 10000.0 && lane_of_x(g.x) == lane && !r.is_ranged) {
                    add_cand(hc, static_cast<int>(g.x / 1000.0), static_cast<int>(g.own_y / 1000.0), 230.0, 0, 2);
                }
            }
        }

        // A2) Protect our active offensive X-Bow / Mortar!
        if (bs.own_siege_lane >= 0 && bs.enemy_threat[bs.own_siege_lane] >= 0.8) {
            const int sc = std::clamp(static_cast<int>(bs.own_siege_x / 1000.0), 2, 15);
            if (!r.is_ranged) {
                add_cand(hc, sc, 15, r.is_mini_tank ? 240.0 : 140.0, 0, 2);
            } else {
                add_cand(hc, sc + (bs.own_siege_lane == 0 ? 2 : -2), 11, 210.0, 0, 2);
            }
        }

        // B) Offensive Support behind our own Tank / Push!
        for (int lane = 0; lane < 2; ++lane) {
            if (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 6500.0 && bs.own_tank_y[lane] <= 20000.0) {
                const int sc = std::clamp(static_cast<int>(bs.own_tank_x[lane] / 1000.0), 2, 15);
                const int sr = std::clamp(static_cast<int>((bs.own_tank_y[lane] - 2800.0) / 1000.0), 3, 14);
                double bon = (r.is_ranged || r.is_splash || r.is_anti_air || r.is_flying ||
                              hc.card_id == cid::BattleHealer || hc.card_id == cid::NightWitch ||
                              hc.card_id == cid::Sparky || hc.card_id == cid::Lumberjack ||
                              hc.card_id == cid::Prince || hc.card_id == cid::MiniPekka) ? 140.0 : 40.0;
                if (hc.card_id == cid::BattleHealer || hc.card_id == cid::NightWitch ||
                    hc.card_id == cid::ElectroDragon || hc.card_id == cid::BabyDragon ||
                    hc.card_id == cid::Sparky || hc.card_id == cid::Furnace) {
                    bon += 90.0;
                }
                add_cand(hc, sc, sr, bon, 1, 2);
            }
        }

        // C) Bridge Spam / Bridge Chip & Pocket Offense!
        if (!defensive_lock_mode) {
            if (r.is_bridge_spam || hc.card_id == cid::MagicArcher || hc.card_id == cid::FlyingMachine ||
                hc.card_id == cid::Firecracker || hc.card_id == cid::CannonCart) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (!ts.enemy_lane_alive(lane)) continue;
                    if (bs.enemy_threat[lane] >= 4.0) continue;
                    double bon = 35.0;
                    if (hc.card_id == cid::Princess) {
                        bon = (total_threat < 2.2 ? 155.0 : 95.0) + (!tracker.enemy_has_small_spell_ready() ? 60.0 : 0.0);
                    } else if (hc.card_id == cid::DartGoblin) {
                        bon = 105.0;
                    }
                    if (recent_heavy_commit && lane == punish_lane) bon += 140.0;
                    if (bs.own_push_val[lane] >= 2.5) bon += 60.0;
                    if (eff_elixir >= 8.5 && lane == primary_lane) bon += 45.0;
                    const int bc = (hc.card_id == cid::FlyingMachine && bs.enemy_buildings.size() > 0)
                                       ? 8
                                       : (lane == 0 ? 3 : 14);
                    add_cand(hc, bc, 14, bon, 1, 1);
                }
            }
            // MASTER-STYLE POCKET OFFENSE: when 1 enemy Princess Tower is down and other is alive,
            // drop mini-tanks / bridge-spam / fast swarms right in the pocket to shred the 2nd tower!
            if ((!ts.enemy_left_alive) != (!ts.enemy_right_alive) && total_threat < 2.8) {
                const int pc = !ts.enemy_left_alive ? 7 : 10;
                if (r.is_mini_tank || r.is_bridge_spam || hc.card_id == cid::Bats || hc.card_id == cid::Minions ||
                    hc.card_id == cid::GoblinGang || hc.card_id == cid::DartGoblin || hc.card_id == cid::Princess ||
                    hc.card_id == cid::IceWizard) {
                    add_cand(hc, pc, 19, 105.0, 1, 2);
                }
            }
        }

        // D) Proactive Back-of-King Investment / Split Cycle (Sparky loves starting in back!)
        if (total_threat < (hc.card_id == cid::Sparky && is_double ? 3.5 : 2.2) &&
            (near_full || (hc.card_id == cid::Sparky && eff_elixir >= 6.8) ||
             (eff_elixir >= 8.4 && (r.is_cycle || hc.card_id == cid::NightWitch || hc.card_id == cid::Witch ||
                                    hc.card_id == cid::BattleHealer || hc.card_id == cid::ArcherQueen ||
                                    hc.card_id == cid::Bowler || hc.card_id == cid::Furnace ||
                                    hc.card_id == cid::Musketeer || hc.card_id == cid::Princess ||
                                    hc.card_id == cid::Knight || hc.card_id == cid::Valkyrie ||
                                    hc.card_id == cid::Rascals ||
                                    hc.card_id == cid::BabyDragon || hc.card_id == cid::ElectroDragon)))) {
            if (r.is_split_card) {
                add_cand(hc, 8, 2, near_full ? 110.0 : 40.0, 4, 2);
            }
            const int back_lane = (bs.enemy_back_tank_lane >= 0) ? bs.enemy_back_tank_lane : primary_lane;
            const int bc = (back_lane == 0 ? 3 : 14);
            double bon = near_full ? 110.0 : 35.0;
            if (bs.enemy_back_tank_lane >= 0 && (r.is_ranged || r.is_tank_killer || r.is_anti_air)) {
                bon += 130.0;
            }
            if (hc.card_id == cid::Sparky) bon += 145.0;
            else if (hc.card_id == cid::BattleHealer || hc.card_id == cid::NightWitch ||
                     hc.card_id == cid::Witch || hc.card_id == cid::Furnace || hc.card_id == cid::ArcherQueen ||
                     hc.card_id == cid::Rascals) {
                bon += 65.0;
            }
            if (r.is_cycle && bs.enemy_back_tank_lane < 0) bon += 35.0;
            add_cand(hc, bc, 1, bon, 2, 2);
        }
    }

    return out;
}

struct FutureSpot {
    cr::Id card_id = 0;
    int form_code = 0;
    double cost = 0.0;
    double x = kCenterX;
    double own_y = 10500.0;
    double wait_s = 1.0;
    double bonus = 0.0;
    bool is_offense = false;
};

// Generate top future spots for unaffordable cards in hand (Wait-and-Play Future-Elixir Lookahead!)
inline std::vector<FutureSpot> generate_future_spots(
    const std::array<HandCard, cr::hand_size>& hand,
    const TowerState& ts,
    const BoardSummary& bs,
    int primary_lane,
    double eff_elixir,
    double mult,
    bool defensive_lock_mode) {

    std::vector<FutureSpot> out;
    const double total_threat = bs.enemy_threat[0] + bs.enemy_threat[1];
    const int threat_lane = bs.enemy_threat[0] >= bs.enemy_threat[1] ? 0 : 1;

    for (const auto& hc : hand) {
        if (hc.card_id == 0 || hc.playable) continue;
        const double deficit = hc.cost - eff_elixir;
        const bool is_heavy_centerpiece =
            (hc.card_id == cid::Golem || hc.card_id == cid::LavaHound || hc.card_id == cid::ElectroGiant ||
             hc.card_id == cid::GoblinGiant || hc.card_id == cid::RoyalRecruits || hc.card_id == cid::Xbow ||
             hc.card_id == cid::ElixirCollector);
        const double max_def = is_heavy_centerpiece ? 4.0 : 3.0;
        const double max_wait = is_heavy_centerpiece ? 5.2 : 4.2;
        if (deficit <= 0.01 || deficit > max_def) continue;
        const double wait_s = deficit * 2.8 / std::max(1.0, mult);
        if (wait_s > max_wait) continue;

        const CardRole& r = hc.role;

        // A) Defensive Wait-and-Play (e.g., waiting 1.8s for InfernoTower / Valkyrie / MegaKnight / Rascals / Hunter / Tesla / Fireball!)
        if (total_threat >= 1.4 && hc.cost >= 3.0) {
            const double pred_y = std::clamp(
                bs.front_enemy_y[threat_lane] - bs.front_enemy_speed[threat_lane] * (wait_s + 1.1),
                5000.0, 14500.0);
            double fx = bs.front_enemy_x[threat_lane];
            double fy = pred_y;

            if (r.is_defensive_building && !r.is_pump) {
                if (!ts.own_lane_alive(threat_lane)) {
                    fx = (threat_lane == 0 ? 7500.0 : 10500.0);
                    fy = 7500.0;
                } else {
                    fx = (threat_lane == 0 ? 8500.0 : 9500.0);
                    fy = 10500.0;
                }
                out.push_back({hc.card_id, hc.form_code, hc.cost, fx, fy, wait_s, 90.0, false});
            } else if (!r.is_spell && !r.is_wincon && !r.is_pump) {
                if (r.is_ranged && hc.card_id != cid::Hunter) {
                    fx = (threat_lane == 0 ? 6500.0 : 11500.0);
                    fy = std::clamp(pred_y - 3000.0, 4500.0, 10500.0);
                } else if (!ts.own_lane_alive(threat_lane)) {
                    fx = 0.55 * bs.front_enemy_x[threat_lane] + 0.45 * kCenterX;
                    fy = 0.55 * bs.front_enemy_y[threat_lane] + 0.45 * kOwnKingY;
                }
                out.push_back({hc.card_id, hc.form_code, hc.cost, fx, fy, wait_s, 60.0, false});
            } else if (hc.card_id == cid::MegaKnight || hc.card_id == cid::Pekka || hc.card_id == cid::GiantSkeleton ||
                       hc.card_id == cid::RoyalRecruits) {
                if (hc.card_id == cid::RoyalRecruits) { fx = 8500.0; fy = 10500.0; }
                out.push_back({hc.card_id, hc.form_code, hc.cost, fx, fy, wait_s, 90.0, false});
            } else if (r.is_damage_spell && hc.card_id != cid::Earthquake && hc.card_id != cid::Rocket) {
                out.push_back({hc.card_id, hc.form_code, hc.cost, fx, fy, wait_s, 30.0, false});
            }
        }

        // B) Offensive / Macro Wait-and-Play (e.g., waiting 2s for Golem/LavaHound/E-Giant/Pump/X-Bow/Balloon/Graveyard!)
        if (!defensive_lock_mode && total_threat < 2.4) {
            if (r.is_pump) {
                out.push_back({hc.card_id, hc.form_code, hc.cost, 8500.0, 7500.0, wait_s, 140.0, true});
            } else if (hc.card_id == cid::Golem || hc.card_id == cid::LavaHound || hc.card_id == cid::ElectroGiant ||
                       hc.card_id == cid::GoblinGiant || hc.card_id == cid::Giant || hc.card_id == cid::RoyalRecruits ||
                       hc.card_id == cid::Sparky) {
                const double bx = (hc.card_id == cid::RoyalRecruits) ? 8500.0 : lane_x(primary_lane);
                const double by = (hc.card_id == cid::RoyalRecruits) ? 4500.0 : 1500.0;
                out.push_back({hc.card_id, hc.form_code, hc.cost, bx, by, wait_s, 150.0, true});
            } else if (hc.card_id == cid::Xbow || hc.card_id == cid::Mortar) {
                const double bx = (primary_lane == 0 ? 4500.0 : 13500.0);
                out.push_back({hc.card_id, hc.form_code, hc.cost, bx, 14500.0, wait_s, 140.0, true});
            } else if (hc.card_id == cid::Balloon) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (ts.enemy_lane_alive(lane) && (bs.has_own_lava[lane] || (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 9000.0))) {
                        out.push_back({hc.card_id, hc.form_code, hc.cost, lane_x(lane), 14500.0, wait_s, 220.0, true});
                    }
                }
            } else if (hc.card_id == cid::Graveyard) {
                for (int lane = 0; lane < 2; ++lane) {
                    if (ts.enemy_lane_alive(lane) && (bs.has_own_gy_tank[lane] || (bs.has_own_tank[lane] && bs.own_tank_y[lane] >= 11500.0))) {
                        out.push_back({hc.card_id, hc.form_code, hc.cost, lane == 0 ? 2500.0 : 15500.0, 25500.0, wait_s, 200.0, true});
                    }
                }
            }
        }
    }
    return out;
}

struct AbilityDecision {
    bool activate = false;
    cr::Id source_entity = 0;
    std::string ability_id;
    double score_gain = 0.0;
    double cost = 0.0;
};

inline AbilityDecision evaluate_abilities(const cr::Observation& obs,
                                          const TowerState& ts,
                                          const BoardSummary& bs,
                                          double eff_elixir) {
    AbilityDecision best;
    if (obs.ability_sources.empty()) return best;

    const auto& own = obs.own_player();
    for (const auto& ab : own.abilities) {
        if (!ab.available.value_or(false)) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ab.source_entity) ==
            obs.ability_sources.end()) {
            continue;
        }
        const double cost = ab.elixir_cost.value_or(OpponentTracker::ability_cost_by_id(ab.ability_id));
        if (eff_elixir + 0.02 < cost) continue;

        // Locate source entity on board
        const BoardSummary::OwnInfo* src = nullptr;
        for (const auto& u : bs.own_units) {
            if (u.entity_id == ab.source_entity) { src = &u; break; }
        }
        if (!src) continue;

        const double hp_frac = src->hp / std::max(1.0, src->max_hp);
        const int lane = lane_of_x(src->x);
        const double et_y = ts.enemy_lane_alive(lane) ? kEnemyPrincessY : kEnemyKingY;
        const double et_x = ts.enemy_lane_alive(lane) ? lane_x(lane) : kCenterX;
        const double d_etower = dist(src->x, src->y, et_x, et_y);

        int enemies_near_3 = 0, enemies_near_6 = 0;
        double enemy_hp_near_6 = 0.0;
        int enemy_ranged_near_7 = 0;
        for (const auto& e : bs.enemies) {
            const double d = dist(src->x, src->y, e.x, e.y);
            if (d <= 3500.0) ++enemies_near_3;
            if (d <= 6200.0) { ++enemies_near_6; enemy_hp_near_6 += e.hp; }
            if (d <= 7500.0 && e.is_ranged) ++enemy_ranged_near_7;
        }

        const std::string& aid = ab.ability_id;
        // Return NET value above elixir cost (properly calibrated for 1/2/3 elixir abilities!)
        double net_gain = -1e9;

        if (aid == "ArcherQueenRapid") {
            if (d_etower <= 6400.0 && hp_frac >= 0.20) net_gain = 680.0;
            else if (enemies_near_6 >= 1 && (enemy_hp_near_6 >= 550.0 || hp_frac <= 0.85)) net_gain = 520.0;
        } else if (aid == "GoldenKnightChain") {
            if ((enemies_near_6 >= 1 && src->y >= 13000.0) || (d_etower <= 6800.0 && enemies_near_6 >= 1)) net_gain = 490.0;
            else if (enemies_near_6 >= 2) net_gain = 420.0;
        } else if (aid == "MightyMinerLaneSwitch") {
            if (hp_frac <= 0.45 && (enemies_near_3 >= 1 || d_etower <= 3200.0)) net_gain = 440.0;
            else if (enemies_near_3 >= 2 && src->y >= 14000.0 && bs.enemy_threat[1 - lane] < 2.0) net_gain = 420.0;
        } else if (aid == "Deflect") {
            if ((d_etower <= 7500.0 && src->y >= 16500.0) || enemy_ranged_near_7 >= 1 || enemies_near_3 >= 2) {
                net_gain = 480.0;
            }
        } else if (aid == "ChampGuardianAbility") {
            // 3-elixir Guardian: HUGE tank + knockback charge!
            if (eff_elixir >= 3.2 && ((src->y >= 13500.0 && d_etower <= 9500.0) || enemies_near_6 >= 2 || enemy_hp_near_6 >= 1600.0)) {
                net_gain = 470.0;
            }
        } else if (aid == "MiniPekkHeroAbility") {
            // 1-elixir pancake level up!
            if (hp_frac >= 0.45 && (enemies_near_6 >= 1 || src->y >= 11000.0)) net_gain = 560.0;
        } else if (aid == "Knight_hero_Ability") {
            // 2-elixir shield + taunt: huge value protecting X-Bow, tanking pushes, or absorbing enemies!
            if (hp_frac >= 0.25 &&
                ((d_etower <= 7800.0 && src->y >= 15500.0) ||
                 (bs.own_siege_lane == lane && enemies_near_6 >= 1) ||
                 (src->y >= 13500.0 && bs.own_push_val[lane] >= 3.5 && enemies_near_6 >= 1) ||
                 (enemies_near_6 >= 2 || (enemies_near_6 >= 1 && enemy_hp_near_6 >= 1400.0)))) {
                net_gain = 490.0;
            }
        } else if (aid == "Musketeer_hero_Ability") {
            // 3-elixir turret!
            if (eff_elixir >= 3.4 && (enemies_near_6 >= 1 || d_etower <= 8500.0)) {
                net_gain = 460.0;
            }
        } else if (aid == "ValkyrieHero_Ability") {
            // 3-elixir charge + spin!
            if (eff_elixir >= 3.4 && (enemies_near_6 >= 2 || (enemies_near_6 >= 1 && (enemy_hp_near_6 >= 1500.0 || d_etower <= 7000.0)))) {
                net_gain = 440.0;
            }
        } else if (aid == "IceWizardHero_ability" || aid == "ElectroWizardHero_Ability" ||
                   aid == "BowlerHeroAbility" || aid == "EliteArcherHero_Ability") {
            // 2-elixir burst!
            if ((enemies_near_6 >= 2 || enemy_hp_near_6 >= 1100.0 || d_etower <= 8000.0) && hp_frac >= 0.30) {
                net_gain = 430.0;
            }
        } else if (aid == "MegaMinion_Teleport_Ability") {
            if (enemies_near_6 >= 1 && hp_frac >= 0.50 && src->y >= 8500.0) net_gain = 400.0;
        } else if (aid == "BalloonHero_Ability") {
            if (d_etower <= 6500.0 || enemies_near_6 >= 1) net_gain = 480.0;
        } else if (aid == "DarkPrinceHero_Ability") {
            // 3-elixir dismount leaves horse fighting + spawns dismounted DP!
            if (eff_elixir >= 3.3 && (enemies_near_6 >= 1 || d_etower <= 6000.0) && src->y >= 11000.0) {
                net_gain = 430.0;
            }
        } else if (aid == "BarbLogHeroAbility") {
            if (enemies_near_6 >= 1 || d_etower <= 6000.0) net_gain = 440.0;
        } else if (aid == "BerserkerHeroAbility") {
            if (eff_elixir >= 3.4 && (enemies_near_3 >= 1 || d_etower <= 5500.0) && hp_frac >= 0.40) net_gain = 420.0;
        } else {
            if ((enemies_near_6 >= 2 || d_etower <= 6500.0) && hp_frac >= 0.40 && eff_elixir >= cost + 0.5) {
                net_gain = 360.0;
            }
        }

        if (net_gain > best.score_gain && net_gain > 120.0) {
            best.activate = true;
            best.source_entity = ab.source_entity;
            best.ability_id = aid;
            best.score_gain = net_gain;
            best.cost = cost;
        }
    }
    return best;
}

}  // namespace bot
