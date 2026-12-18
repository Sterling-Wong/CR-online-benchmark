#include "cards.hpp"
#include "cards_info.hpp"
#include "cr_arena.hpp"
#include "sim.hpp"
#include "state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bot {

static MatchState G;

struct Candidate {
    double score = -1e9;
    cr::Action action = cr::wait();
    int kind = 0; // 0=wait, 1=ability, 2=play
};

inline std::optional<cr::Cell> snap_legal(const cr::Observation& obs, int slot, int col, int orow, int max_r = 2) {
    col = clamp_col(col);
    orow = clamp_row(orow);
    int best_d = 9999;
    std::optional<cr::Cell> best;
    for (int dr = -max_r; dr <= max_r; ++dr) {
        int r_own = orow + dr;
        if (r_own < 0 || r_own >= cr::rows) continue;
        int r_abs = obs.own_row(r_own);
        for (int dc = -max_r; dc <= max_r; ++dc) {
            int c = col + dc;
            if (c < 0 || c >= cr::columns) continue;
            int d = dr * dr + dc * dc;
            if (d >= best_d) continue;
            if (obs.is_legal_cell(slot, c, r_abs)) {
                best_d = d;
                best = cr::Cell{c, r_abs};
                if (d == 0) return best;
            }
        }
    }
    return best;
}

inline void consider(Candidate& best, double score, cr::Action action, int kind) {
    if (score > best.score) {
        best.score = score;
        best.action = std::move(action);
        best.kind = kind;
    }
}

inline bool is_pending_ability(const cr::Observation& obs, cr::Id src) {
    for (const auto& pa : obs.pending_actions) {
        if (pa.owner == obs.owner && pa.kind == "activate_ability" && pa.source_entity == src) return true;
    }
    return false;
}

inline bool is_card_playable(const cr::Observation& obs, int slot, cr::Id& out_id, int& out_form, double& out_cost) {
    if (slot < 0 || slot >= cr::hand_size || !obs.hand_slots[slot] || !obs.placements[slot]) return false;
    const auto& pl = *obs.placements[slot];
    out_id = pl.effective_card_id.value_or(pl.visible_card_id.value_or(0));
    if (out_id == 0) return false;
    out_form = pl.form_code.value_or(0);
    auto cm = get_card_meta(out_id, out_form);
    out_cost = pl.effective_cost.value_or(static_cast<double>(cm.cost));
    return (G.own_elixir + 1e-6 >= out_cost);
}

inline bool card_in_hand_waitable(const cr::Observation& obs, int slot, cr::Id& out_id, int& out_form, double& out_cost) {
    if (slot < 0 || slot >= cr::hand_size || !obs.placements[slot]) return false;
    const auto& pl = *obs.placements[slot];
    out_id = pl.effective_card_id.value_or(pl.visible_card_id.value_or(0));
    if (out_id == 0) return false;
    out_form = pl.form_code.value_or(0);
    auto cm = get_card_meta(out_id, out_form);
    out_cost = pl.effective_cost.value_or(static_cast<double>(cm.cost));
    return true;
}

inline double elixir_unit_cost() {
    if (G.is_triple) return 260.0;
    if (G.is_double) return 310.0;
    if (G.own_elixir >= 9.35) return 255.0;
    if (G.own_elixir <= 3.0) return 450.0;
    if (G.own_elixir <= 5.0) return 395.0;
    return 355.0;
}

inline double cap_threshold() {
    if (G.is_triple) return 8.35;
    if (G.is_double) return 8.95;
    return 9.45;
}

inline double wait_baseline_score() {
    const double cap = cap_threshold();
    if (G.own_elixir >= 9.80) return -1800.0;
    if (G.own_elixir >= 9.55) return -900.0;
    if (G.own_elixir >= cap) return -240.0 - (G.own_elixir - cap) * 520.0;
    const double max_threat = std::max(G.lanes[0].remaining_threat, G.lanes[1].remaining_threat);
    if (max_threat < 150.0 && G.own_elixir < 7.0) return 180.0;
    return 65.0;
}

inline bool is_enemy_monk_near(int x, int oy, int radius) {
    for (const auto& eu : G.enemy_units) {
        if (eu.info.is_monk && dist2d(x, oy, eu.x, eu.oy) <= radius + 1200) return true;
    }
    return false;
}

inline double tiebreaker_hp_edge() {
    // CRITICAL: compare crowns FIRST! Otherwise losing 1 tower leaves remaining tower at 4858 HP -> false "ahead"!
    if (G.own_crowns > G.enemy_crowns) return 5000.0;
    if (G.own_crowns < G.enemy_crowns) return -5000.0;
    return static_cast<double>(G.lowest_own_tower_hp - G.lowest_enemy_tower_hp);
}

inline bool is_endgame_window() {
    return G.is_overtime || (!G.is_overtime && G.remaining_ms <= 35000);
}

inline bool enemy_small_spell_out_of_cycle() {
    if (G.enemy.deck.size() < 6) return false;
    bool knows_any = G.enemy.knows_card(28000011) || G.enemy.knows_card(28000001) || G.enemy.knows_card(28000015);
    if (!knows_any) return false;
    bool in_hand = (G.enemy.knows_card(28000011) && G.enemy.is_card_in_hand_likely(28000011)) ||
                   (G.enemy.knows_card(28000001) && G.enemy.is_card_in_hand_likely(28000001)) ||
                   (G.enemy.knows_card(28000015) && G.enemy.is_card_in_hand_likely(28000015));
    return !in_hand;
}

inline bool enemy_building_out_of_cycle() {
    if (G.enemy.deck.size() < 6) return false;
    static constexpr cr::Id bldgs[] = {27000000, 27000001, 27000002, 27000003, 27000004, 27000006, 27000009, 27000012};
    bool knows_any = false, in_hand = false;
    for (cr::Id bid : bldgs) {
        if (G.enemy.knows_card(bid)) {
            knows_any = true;
            if (G.enemy.is_card_in_hand_likely(bid)) in_hand = true;
        }
    }
    return knows_any && !in_hand;
}

inline bool has_high_value_core_in_hand(const cr::Observation& obs) {
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!card_in_hand_waitable(obs, slot, cid, form, cost)) continue;
        if (cid == 27000008 || cid == 26000009 || cid == 26000029 || cid == 26000085 ||
            cid == 26000047 || cid == 26000055 || cid == 26000024 || cid == 27000007 ||
            cid == 26000060 || cid == 26000033 || cid == 26000004 || cid == 28000010) {
            return true;
        }
    }
    return false;
}

inline bool worth_waiting_for_better_counter(const cr::Observation& obs, int ln) {
    const auto& ls = G.lanes[ln];
    if (G.own_elixir >= 7.2 || ls.remaining_threat < 320.0) return false;
    if (G.own_tower(ln).alive && ls.nearest_enemy_oy < 8200 && G.own_tower(ln).hp < 1200) return false;
    if (ls.nearest_enemy_oy < 7800 && ls.remaining_threat > 1200.0) return false;

    const double max_wait_cost = G.own_elixir + (G.is_triple ? 2.8 : (G.is_double ? 2.4 : 1.95));
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!card_in_hand_waitable(obs, slot, cid, form, cost)) continue;
        if (cost <= G.own_elixir + 0.05 || cost > max_wait_cost) continue;
        auto cm = get_card_meta(cid, form);
        if (cm.is_building && !has_role(cm.roles, Role::Siege) && cid != 27000007 && cid != 27000013 &&
            (ls.enemy_building_targeter_hp > 800 || ls.enemy_threat_hp > 1800)) {
            if (cm.targets_air || ls.enemy_ground_hp > 600 || ls.enemy_building_targeter_hp > 800) return true;
        }
        if ((cid == 26000055 || cid == 26000004 || cid == 26000047) &&
            ls.enemy_ground_hp >= 1650 && G.own_elixir >= 4.7) {
            return true;
        }
        if ((cid == 26000011 || cid == 26000034 || cid == 26000014 || cid == 26000018 ||
             cid == 26000044 || cid == 26000053 || cid == 26000054 || cid == 26000043 ||
             cid == 26000008 || cid == 26000037 || cid == 26000087) &&
            ls.enemy_threat_hp >= 1500) {
            return true;
        }
        if ((cid == 28000000 || cid == 28000009 || cid == 28000001 || cid == 28000011) &&
            (ls.enemy_swarm_count >= 3 || ls.enemy_backline_count >= 1.5)) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// 1. Active Abilities (Balanced ROI — strong Hero value without blind spam!)
// ---------------------------------------------------------------------------
inline void score_abilities(const cr::Observation& obs, Candidate& best) {
    const auto& own = obs.own_player();
    const double eu_cost = elixir_unit_cost();

    for (const auto& ab : own.abilities) {
        if (!ab.available.value_or(false)) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ab.source_entity) == obs.ability_sources.end()) continue;
        if (is_pending_ability(obs, ab.source_entity)) continue;
        const double cost = ab.elixir_cost.value_or(2.0);
        if (G.own_elixir + 1e-6 < cost) continue;

        const TrackedUnit* src = nullptr;
        for (const auto& ou : G.own_units) {
            if (ou.entity_id == ab.source_entity) { src = &ou; break; }
        }
        if (!src && ab.ability_id != "BarbLogHeroAbility") continue;

        const int sx = src ? src->x : KING_X;
        const int soy = src ? src->oy : 12000;
        const double hp_frac = src ? (static_cast<double>(src->hp) / std::max(1, src->max_hp)) : 1.0;

        int enemies_close = 0, enemies_med = 0, ground_enemies_med = 0;
        int enemy_ranged_threat = 0, enemy_swarm_close = 0;
        double enemy_hp_close = 0.0, enemy_hp_med = 0.0, enemy_dps_close = 0.0;
        int enemy_tower_dist = 99999;
        for (const auto& t : {G.enemy_left, G.enemy_right, G.enemy_king}) {
            if (t.alive) enemy_tower_dist = std::min(enemy_tower_dist, static_cast<int>(dist2d(sx, soy, t.x, t.oy)));
        }
        for (const auto& eu : G.enemy_units) {
            const int rem = std::max(0, eu.eff_hp - eu.pending_spell_dmg);
            if (rem <= 60) continue;
            double d = dist2d(sx, soy, eu.x, eu.oy);
            if (d <= 3800) {
                ++enemies_close;
                enemy_hp_close += rem;
                enemy_dps_close += eu.info.dps;
                if (eu.info.is_swarm_member) ++enemy_swarm_close;
            }
            if (d <= 6500) {
                ++enemies_med;
                enemy_hp_med += rem;
                if (!eu.info.flying) ++ground_enemies_med;
                if (eu.info.is_backline_dps || eu.info.is_sparky) ++enemy_ranged_threat;
            }
        }

        double sc = -1e9;
        const std::string_view aid = ab.ability_id;

        if (aid == "ArcherQueenRapid") {
            // Only cloak when enemy is ACTUALLY inside Queen's shooting range (or close to tower)!
            bool in_range = false;
            for (const auto& eu : G.enemy_units) {
                if (std::max(0, eu.eff_hp - eu.pending_spell_dmg) > 60 && dist2d(sx, soy, eu.x, eu.oy) <= 5600) {
                    in_range = true; break;
                }
            }
            if (in_range || enemy_tower_dist <= 5600) {
                sc = 1200.0 + (enemy_tower_dist <= 5400 ? 750.0 : 0.0) + (hp_frac < 0.72 ? 420.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "MiniPekkHeroAbility") {
            if (hp_frac >= 0.25 && (enemies_med > 0 || soy >= 10500 || G.own_elixir >= 4.0)) {
                sc = 1000.0 + hp_frac * 520.0 - cost * eu_cost;
            }
        } else if (aid == "GoldenKnightChain") {
            // EXP/MAS use 3.8x more! Fire aggressively when any ground targets or tower approach!
            if ((ground_enemies_med >= 1 && (enemy_hp_med >= 850 || enemy_tower_dist <= 7500)) || enemy_swarm_close >= 2) {
                sc = 880.0 + ground_enemies_med * 240.0 + (enemy_tower_dist <= 7200 ? 440.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "Deflect") {
            bool projectiles_incoming = false;
            for (const auto& pr : G.enemy_projectiles) {
                if (dist2d(sx, soy, pr.x, pr.oy) <= 5500) { projectiles_incoming = true; break; }
            }
            if (enemy_ranged_threat > 0 || enemy_tower_dist <= 6500 || projectiles_incoming) {
                sc = 680.0 + enemy_ranged_threat * 420.0 + (enemy_tower_dist <= 6500 ? 520.0 : 0.0) +
                     (projectiles_incoming ? 420.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "MightyMinerLaneSwitch") {
            // EXP/MAS use 3.3x more! Bomb clears swarms or escapes dying lane!
            if (enemy_swarm_close >= 2 || (hp_frac < 0.55 && enemies_close >= 1) || (hp_frac < 0.35 && enemy_tower_dist <= 5000)) {
                sc = 820.0 + enemy_swarm_close * 180.0 + (hp_frac < 0.45 ? 240.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "ChampGuardianAbility") {
            if (G.own_elixir >= 3.0 && ((enemies_close >= 1 && (enemy_hp_close >= 900 || hp_frac < 0.80)) ||
                                         (soy >= 14500 && enemy_tower_dist <= 7800 && G.own_elixir >= 3.8))) {
                sc = 1180.0 + enemies_close * 220.0 + (hp_frac < 0.60 ? 480.0 : 0.0) +
                     (enemy_tower_dist <= 7200 ? 420.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "Knight_hero_Ability") {
            // EXP/MAS use 1.4x more! Shield+taunt wins skirmishes cleanly!
            bool real_fight = (enemy_hp_close >= 550 && (enemy_dps_close >= 130.0 || enemies_close >= 1)) ||
                              (enemies_close >= 1 && hp_frac < 0.82) ||
                              (enemy_tower_dist <= 3800 && hp_frac < 0.82 && soy >= 17500);
            if (real_fight && G.own_elixir >= 2.1) {
                sc = 960.0 + std::min(580.0, enemy_dps_close * 0.90) + (hp_frac < 0.60 ? 280.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "Musketeer_hero_Ability") {
            // Tightened: 3 elixir turret only on real multi-unit push or high threat!
            if (G.own_elixir >= 4.0 && (G.lanes[src->lane].remaining_threat > 850 ||
                                         (enemies_med >= 2 && enemy_hp_med >= 2400) ||
                                         (enemy_tower_dist <= 7000 && hp_frac >= 0.50))) {
                sc = 1120.0 + std::min(480.0, enemy_hp_med * 0.14) - cost * eu_cost;
            }
        } else if (aid == "ValkyrieHero_Ability") {
            // Slightly loosened: EXP/MAS use 1.5x more!
            if (G.own_elixir >= 3.2 && ((ground_enemies_med >= 2 && enemy_hp_med >= 1000) ||
                                         enemy_swarm_close >= 2 ||
                                         (enemies_close >= 1 && enemy_hp_close >= 1350))) {
                sc = 1180.0 + ground_enemies_med * 220.0 - cost * eu_cost;
            }
        } else if (aid == "IceWizardHero_ability") {
            // Balanced middle ground between v4 overuse and v6 underuse.
            if (G.own_elixir >= 2.8 && src->deploy_ms == 0 &&
                ((enemies_med >= 2 && enemy_hp_med >= 1900) ||
                 (enemy_hp_med >= 3000 && G.lanes[src->lane].enemy_threat_hp >= 1800) ||
                 G.lanes[src->lane].remaining_threat > 950)) {
                sc = 900.0 + std::min(600.0, enemy_hp_med * 0.17) - cost * eu_cost;
            }
        } else if (aid == "DarkPrinceHero_Ability") {
            if (G.own_elixir >= 3.5 && hp_frac < 0.62 && (enemy_hp_close >= 1000 || enemy_tower_dist <= 3800)) {
                sc = 1140.0 + (hp_frac < 0.45 ? 400.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "BowlerHeroAbility") {
            if (G.own_elixir >= 3.0 && ((ground_enemies_med >= 2 && enemy_hp_med >= 1700) ||
                                         (enemy_tower_dist <= 7500 && hp_frac >= 0.50))) {
                sc = 860.0 + ground_enemies_med * 200.0 + (enemy_tower_dist <= 7500 ? 300.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "MegaMinion_Teleport_Ability") {
            if (G.own_elixir >= 2.4 && (enemy_ranged_threat >= 1 || (enemies_med >= 1 && enemy_hp_med >= 1300 && hp_frac >= 0.50))) {
                sc = 880.0 + enemy_ranged_threat * 380.0 - cost * eu_cost;
            }
        } else if (aid == "ElectroWizardHero_Ability") {
            if (G.own_elixir >= 2.4 && (enemy_hp_med >= 1300 || enemies_close >= 1 ||
                                         G.lanes[src->lane].has_enemy_sparky || G.lanes[src->lane].has_enemy_charge)) {
                sc = 930.0 + std::min(550.0, enemy_hp_med * 0.17) - cost * eu_cost;
            }
        } else if (aid == "EliteArcherHero_Ability") {
            if (G.own_elixir >= 2.2 && hp_frac >= 0.25 &&
                ((enemies_med >= 1 && enemy_hp_med >= 600) || enemy_tower_dist <= 7500)) {
                sc = 1020.0 + enemies_med * 240.0 + (enemy_tower_dist <= 7500 ? 520.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "BalloonHero_Ability") {
            // Restored closer to v4 so Balloon decks keep pressure!
            if (G.own_elixir >= 2.3 && (enemy_tower_dist <= 6500 || (ground_enemies_med >= 1 && hp_frac >= 0.40))) {
                sc = 920.0 + (enemy_tower_dist <= 6200 ? 460.0 : 0.0) + ground_enemies_med * 150.0 - cost * eu_cost;
            }
        } else if (aid == "BerserkerHeroAbility") {
            if (G.own_elixir >= 3.4 && hp_frac >= 0.38 && (enemy_hp_close >= 1400 || enemy_tower_dist <= 4500)) {
                sc = 1180.0 + (enemy_tower_dist <= 4200 ? 450.0 : 0.0) - cost * eu_cost;
            }
        } else if (aid == "BarbLogHeroAbility") {
            // EXP/MAS use 2.1x more! 1 elixir extra barb roll is insane value!
            int gcnt = 0;
            for (const auto& eu : G.enemy_units) {
                if (!eu.info.flying && eu.oy >= 4500 && eu.oy <= 24000 && eu.eff_hp > 80) ++gcnt;
            }
            if (gcnt >= 1 && G.own_elixir >= 1.2) sc = 690.0 + gcnt * 130.0 - cost * eu_cost;
        }

        if (sc > 0.0) {
            consider(best, sc, cr::activate_ability(ab.source_entity, ab.ability_id), 1);
        }
    }
}

// ---------------------------------------------------------------------------
// 2. Lethal Spell Finish Check (1-Spell AND 2-Spell Combo Lethal!)
// ---------------------------------------------------------------------------
inline void score_lethal_spells(const cr::Observation& obs, Candidate& best) {
    struct SpellOpt { int slot; cr::Id cid; int dmg; double cost; };
    std::vector<SpellOpt> spells;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!is_card_playable(obs, slot, cid, form, cost)) continue;
        auto cm = get_card_meta(cid, form);
        if (!cm.is_spell || cm.crown_dmg <= 0 || cid == 28000015 || cid == 28000018) continue;
        spells.push_back({slot, cid, cm.crown_dmg, cost});
    }

    auto try_cast = [&](const SpellOpt& sp, const TowerState& t, double bonus) {
        if (is_enemy_monk_near(t.x, t.oy, 2800) && sp.cid != 28000007 && sp.cid != 28000009 &&
            sp.cid != 28000014 && sp.cid != 28000012 && sp.cid != 28000008 && sp.cid != 28000005) return;
        int ln = (t.kind == "king") ? G.target_lane : (t.kind == "princess_left" ? 0 : 1);
        if (t.kind != "king" && G.pending_spell_near_enemy_tower[ln]) return;
        int tc = t.x / 1000, torow = t.oy / 1000;
        if (sp.cid == 28000011) torow = std::max(14, torow - 6);
        if (auto cell = snap_legal(obs, sp.slot, tc, torow, 2)) {
            consider(best, bonus - sp.cost * 100.0 + sp.dmg * 0.5, cr::play(sp.slot, (*cell)[0], (*cell)[1]), 2);
        }
    };

    for (const auto& t : {G.enemy_left, G.enemy_right, G.enemy_king}) {
        if (!t.alive) continue;
        bool finish_wins = (t.kind == "king") || G.is_overtime || (!G.is_overtime && G.remaining_ms <= 25000) ||
                           (G.own_crowns >= G.enemy_crowns);
        if (!finish_wins) continue;
        // 1-spell lethal!
        for (const auto& sp : spells) {
            if (t.hp <= sp.dmg) try_cast(sp, t, 90000.0);
        }
        // 2-spell combo lethal (only when safe or OT/late!).
        if (best.score < 50000.0 && (G.is_overtime || (!G.is_overtime && G.remaining_ms <= 25000)) &&
            std::max(G.lanes[0].remaining_threat, G.lanes[1].remaining_threat) < 1400.0) {
            for (std::size_t i = 0; i < spells.size(); ++i) {
                for (std::size_t j = i + 1; j < spells.size(); ++j) {
                    if (spells[i].cost + spells[j].cost <= G.own_elixir + 0.05 &&
                        t.hp <= spells[i].dmg + spells[j].dmg) {
                        // Fire higher-damage spell first!
                        const auto& first = (spells[i].dmg >= spells[j].dmg) ? spells[i] : spells[j];
                        try_cast(first, t, 85000.0);
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 3. Incoming Hidden / Projectile Threats (Barrel, Miner, Drill, Graveyard)
// ---------------------------------------------------------------------------
inline void score_incoming_counters(const cr::Observation& obs, Candidate& best) {
    const double eu_cost = elixir_unit_cost();

    if (G.has_predicted_barrel) {
        int ln = lane_of_x(G.predicted_barrel_x);
        int ticks_left = G.predicted_barrel_tick - obs.tick;
        if (!G.pending_barrel_response && !G.barrel_recently_answered(ln, obs.tick)) {
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                cr::Id cid = 0; int form = 0; double cost = 0;
                if (!is_card_playable(obs, slot, cid, form, cost)) continue;
                int tc = clamp_col(G.predicted_barrel_x / 1000);
                int torow = clamp_row(G.predicted_barrel_oy / 1000);
                double sc = -1e9;
                if (cid == 28000011 && ticks_left <= 16) { torow = std::max(0, torow - 2); sc = 2250.0 - cost * eu_cost; }
                else if (cid == 28000015 && ticks_left <= 14) { torow = std::max(0, torow - 2); sc = 2200.0 - cost * eu_cost; }
                else if (cid == 28000001 && ticks_left <= 18) { sc = 1950.0 - cost * eu_cost; }
                else if (cid == 28000017 && ticks_left <= 15) { sc = 2050.0 - cost * eu_cost; }
                else if (cid == 28000008 && ticks_left <= 4) { sc = 1200.0 - cost * eu_cost; }
                if (sc > 0.0) {
                    if (auto cell = snap_legal(obs, slot, tc, torow, 2)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
        }
    }

    for (const auto& ie : G.enemy.incoming) {
        if (!ie.has_pos || ie.answered) continue;
        const int age = obs.tick - ie.tick;
        const int ix = ie.x, ioy = ie.oy, ln = lane_of_x(ix);

        if (ie.card_id == 28000004 && ioy < 12000) {
            if (G.pending_barrel_response || G.barrel_recently_answered(ln, obs.tick)) continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                cr::Id cid = 0; int form = 0; double cost = 0;
                if (!is_card_playable(obs, slot, cid, form, cost)) continue;
                double sc = -1e9;
                int tc = clamp_col(ix / 1000), torow = clamp_row(ioy / 1000);
                if (cid == 28000011) { torow = std::max(0, torow - 2); sc = 2300.0 - cost * eu_cost; }
                else if (cid == 28000015) { torow = std::max(0, torow - 2); sc = 2240.0 - cost * eu_cost; }
                else if (cid == 28000001) { sc = 1950.0 - cost * eu_cost; }
                else if (cid == 28000017) { sc = 2050.0 - cost * eu_cost; }
                else if (cid == 28000012 && !G.own_king_awake && G.own_tower(ln).alive) { tc = (ln == 0 ? 5 : 12); torow = 4; sc = 2250.0 - cost * eu_cost; }
                else if (cid == 28000008) { sc = 1180.0 - cost * eu_cost; }
                else if (cid == 26000011 || cid == 26000034 || cid == 26000027 || cid == 26000050) { torow = std::max(0, torow - 1); sc = 1750.0 - cost * eu_cost; }
                else if (cid == 26000002 || cid == 26000012 || cid == 26000041 || cid == 26000025 || cid == 26000010) { sc = 1380.0 - cost * eu_cost; }
                if (sc > 0.0) {
                    if (auto cell = snap_legal(obs, slot, tc, torow, 2)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
        } else if (ie.card_id == 26000032 && ioy < 14000 && age <= 34) {
            if (G.pending_def_lane[ln] || G.lanes[ln].recent_def_count > 0) continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                cr::Id cid = 0; int form = 0; double cost = 0;
                if (!is_card_playable(obs, slot, cid, form, cost)) continue;
                auto cm = get_card_meta(cid, form);
                double sc = -1e9;
                if (cid == 28000012 && !G.own_king_awake && age >= 12) {
                    if (auto cell = snap_legal(obs, slot, (ln == 0 ? 7 : 10), 4, 2)) consider(best, 1750.0 - cost * eu_cost, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                    continue;
                }
                if (cm.is_spell || cm.is_building || has_role(cm.roles, Role::Spirit)) continue;
                if (cost <= 3 && !has_role(cm.roles, Role::BuildingsOnly) && !has_role(cm.roles, Role::GlassCannon)) sc = 1480.0 - cost * eu_cost;
                else if (cid == 26000019 || cid == 26000049) sc = 1320.0 - cost * eu_cost;
                else if (cid == 26000011 || cid == 26000018 || cid == 26000027 || cid == 26000035 || cid == 26000025) sc = 1520.0 - cost * eu_cost;
                if (sc > 0.0) {
                    if (auto cell = snap_legal(obs, slot, clamp_col(ix / 1000), clamp_row(ioy / 1000), 1)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
        } else if (ie.card_id == 27000013 && ioy < 14000 && age <= 50) {
            if (G.pending_def_lane[ln] || G.lanes[ln].recent_def_count > 0) continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                cr::Id cid = 0; int form = 0; double cost = 0;
                if (!is_card_playable(obs, slot, cid, form, cost)) continue;
                double sc = -1e9;
                if (cid == 26000011 || cid == 26000034 || cid == 26000027 || cid == 26000050 || cid == 26000013) sc = 1900.0 - cost * eu_cost;
                else if (cid == 26000000 || cid == 26000018 || cid == 26000035 || cid == 26000041 || cid == 26000025 || cid == 26000102) sc = 1550.0 - cost * eu_cost;
                else if (cid == 28000015 || cid == 28000018) sc = 1360.0 - cost * eu_cost;
                if (sc > 0.0) {
                    if (auto cell = snap_legal(obs, slot, clamp_col(ix / 1000), clamp_row(ioy / 1000), 2)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
        } else if (ie.card_id == 28000010 && ioy < 14000 && age <= 130) {
            if (G.lanes[ln].own_def_dps > 320.0 && G.lanes[ln].own_def_hp > 850.0) continue;
            if (G.lanes[ln].recent_def_count >= 2) continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                cr::Id cid = 0; int form = 0; double cost = 0;
                if (!is_card_playable(obs, slot, cid, form, cost)) continue;
                double sc = -1e9;
                int tc = clamp_col(G.own_target_x(ln) / 1000), torow = clamp_row(G.own_target_oy(ln) / 1000);
                if (cid == 28000009 && age <= 85) {
                    bool poison_active = false;
                    for (const auto& rp : G.own_recent) if (rp.card_id == 28000009 && rp.lane == ln) poison_active = true;
                    if (!poison_active) sc = 2350.0 - cost * eu_cost;
                } else if (cid == 26000011 || cid == 26000034 || cid == 26000083 || cid == 26000023 ||
                           cid == 26000013 || cid == 26000026 || cid == 26000040 || cid == 26000001) {
                    torow = std::max(0, torow - 1);
                    tc = (ln == 0 ? std::min(17, tc + 1) : std::max(0, tc - 1));
                    sc = 1720.0 - cost * eu_cost;
                } else if (cid == 26000041 || cid == 26000025 || cid == 26000049 || cid == 26000005 ||
                           cid == 26000002 || cid == 26000019 || cid == 26000007 || cid == 26000017) {
                    sc = 1480.0 - cost * eu_cost;
                }
                if (sc > 0.0) {
                    if (auto cell = snap_legal(obs, slot, tc, torow, 2)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 4. Spell Evaluator (Cluster Prediction, In-Flight Dedup, Poison+GY, Support)
// ---------------------------------------------------------------------------
inline bool spell_hits_unit(cr::Id cid, const CardMeta& cm, int cx, int coy, const TrackedUnit& eu, int px, int poy) {
    if (eu.info.flying && !cm.targets_air) return false;
    if (eu.info.is_building && !cm.hits_buildings) return false;
    if (cid == 28000011) return std::abs(px - cx) <= 2000 && poy >= coy - 1000 && poy <= coy + 10100;
    if (cid == 28000015) return std::abs(px - cx) <= 1450 && poy >= coy - 800 && poy <= coy + 4500;
    return dist2d(cx, coy, px, poy) <= cm.spell_radius;
}

inline void predict_unit_pos(const TrackedUnit& eu, int ms, int& out_x, int& out_oy) {
    if (eu.is_building || eu.deploy_ms >= ms) { out_x = eu.x; out_oy = eu.oy; return; }
    double move_s = (ms - eu.deploy_ms) / 1000.0;
    if (eu.has_velocity && std::abs(eu.est_vx) + std::abs(eu.est_vy) < 4000) {
        out_x = std::clamp(eu.x + static_cast<int>(eu.est_vx * move_s * 0.72), 500, 17500);
        out_oy = std::clamp(eu.oy + static_cast<int>(eu.est_vy * move_s * 0.72), 500, 31500);
    } else {
        int tx = (eu.oy > 17000 && !eu.info.flying) ? lane_x(eu.lane) : G.own_target_x(eu.lane);
        int toy = (eu.oy > 17000 && !eu.info.flying) ? RIVER_Y : G.own_target_oy(eu.lane);
        double d = dist2d(eu.x, eu.oy, tx, toy), speed_ups = eu.info.move_speed * 20.0;
        if (d > std::max(800, eu.info.range) && speed_ups > 1.0) {
            double step = std::min(d - 600.0, speed_ups * move_s);
            out_x = eu.x + static_cast<int>((tx - eu.x) * step / d);
            out_oy = eu.oy + static_cast<int>((toy - eu.oy) * step / d);
        } else { out_x = eu.x; out_oy = eu.oy; }
    }
}

inline bool own_wincon_in_lane(int ln) {
    for (const auto& ou : G.own_units) {
        if (ou.lane == ln && (ou.info.is_wincon || ou.info.is_siege) && ou.oy >= 12000) return true;
    }
    return false;
}

inline bool own_chip_active_in_lane(int ln, int tick) {
    for (const auto& rp : G.own_recent) {
        if (rp.lane != ln) continue;
        if (rp.card_id == 28000010 && tick - rp.tick <= 130) return true; // Graveyard
        if (rp.card_id == 26000032 && tick - rp.tick <= 85) return true;  // Miner
        if (rp.card_id == 27000013 && tick - rp.tick <= 115) return true; // GoblinDrill
    }
    for (const auto& ou : G.own_units) {
        if (ou.lane == ln && ou.oy >= 20000 &&
            (ou.name == "Miner" || ou.name == "GoblinDrillDig" || ou.name == "GoblinDrill_EV1_Dig" || ou.name == "GoblinDrill")) {
            return true;
        }
    }
    return false;
}

inline void score_spells(const cr::Observation& obs, Candidate& best) {
    const double eu_cost = elixir_unit_cost();

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!is_card_playable(obs, slot, cid, form, cost)) continue;
        auto cm = get_card_meta(cid, form);
        if (!cm.is_spell || cid == 28000004 || cid == 28000010) continue;
        if (obs.tick - G.last_spell_tick < 10 && G.own_elixir < 8.5) continue;

        if (cid == 28000012) { // Tornado
            if (!G.own_king_awake) {
                for (const auto& eu : G.enemy_units) {
                    if (eu.is_building || eu.oy > 13500) continue;
                    bool good_pull = (eu.name == "HogRider" || eu.name == "Miner" || eu.name == "BarrelGoblin" ||
                                      eu.name == "Goblin_Stab" || eu.name == "Balloon" || eu.name == "BalloonHero" ||
                                      eu.name == "RoyalHog" || eu.name == "Wallbreaker" ||
                                      eu.name == "ElectroGiant" || eu.name == "ElectroGiant_EV1");
                    if (!good_pull) continue;
                    double d_princess = dist2d(eu.x, eu.oy, G.own_target_x(eu.lane), G.own_target_oy(eu.lane));
                    if (d_princess <= 4200 && eu.oy <= 9500) {
                        int tc = (eu.lane == 0 ? 6 : 11);
                        int torow = (eu.name == "Miner" || eu.name == "BarrelGoblin" || eu.name == "Goblin_Stab") ? 4 : 6;
                        if (auto cell = snap_legal(obs, slot, tc, torow, 1)) consider(best, 2400.0 - cost * eu_cost, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                    }
                }
            }
            for (int ln = 0; ln < 2; ++ln) {
                const auto& ot = G.own_tower(ln);
                if (ot.alive && ot.hp < 1800 && G.lanes[ln].enemy_threat_hp > 1000 && G.lanes[ln].nearest_enemy_oy < 11000) {
                    if (auto cell = snap_legal(obs, slot, (ln == 0 ? 8 : 9), 10, 1)) consider(best, 1280.0 - cost * eu_cost, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
            continue;
        }

        if (cid == 28000005) { // Freeze
            for (int ln = 0; ln < 2; ++ln) {
                int tx = G.enemy_target_x(ln), toy = G.enemy_target_oy(ln);
                double own_dps_at_tower = 0.0;
                for (const auto& ou : G.own_units) {
                    if (dist2d(ou.x, ou.oy, tx, toy) <= 6000) own_dps_at_tower += ou.info.dps;
                }
                int def_count = 0;
                for (const auto& eu : G.enemy_units) {
                    if (dist2d(eu.x, eu.oy, tx, toy) <= 4600 && !eu.info.is_building) ++def_count;
                }
                if (own_dps_at_tower >= 360.0 && (def_count >= 1 || G.is_overtime)) {
                    double bonus = std::min(1980.0, own_dps_at_tower * 2.3) + def_count * 260.0 + 280.0;
                    if (auto cell = snap_legal(obs, slot, tx / 1000, toy / 1000, 1)) consider(best, bonus - cost * eu_cost, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
                if (G.lanes[ln].remaining_threat > 1100.0 && G.lanes[ln].nearest_enemy_oy < 10500) {
                    double val = 0.0;
                    int fx = G.own_target_x(ln), foy = G.own_target_oy(ln);
                    for (const auto& eu : G.enemy_units) {
                        if (dist2d(eu.x, eu.oy, fx, foy) <= 3800) val += eu.info.dps * 2.8 + (eu.info.is_wincon ? 350.0 : 0.0);
                    }
                    if (val > 1450.0) {
                        if (auto cell = snap_legal(obs, slot, fx / 1000, std::min(12, foy / 1000 + 2), 1)) consider(best, val - cost * eu_cost, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                    }
                }
            }
            continue;
        }

        if (cid == 28000002) { // Rage
            for (const auto& ou : G.own_units) {
                if (!ou.info.is_wincon && !ou.info.is_tank && ou.info.dps < 300) continue;
                if (ou.oy < 14500) continue;
                int allies = 0, swarm_hits = 0;
                for (const auto& a : G.own_units) if (dist2d(ou.x, ou.oy, a.x, a.oy) <= 3500) ++allies;
                for (const auto& eu : G.enemy_units) {
                    if (std::max(0, eu.eff_hp - eu.pending_spell_dmg) > 0 && dist2d(ou.x, ou.oy, eu.x, eu.oy) <= 3200 && eu.eff_hp <= 320) ++swarm_hits;
                }
                if ((allies >= 2 && ou.oy >= 17000) || swarm_hits >= 3 ||
                    (dist2d(ou.x, ou.oy, G.enemy_target_x(ou.lane), G.enemy_target_oy(ou.lane)) <= 4500 && ou.eff_hp >= 1200)) {
                    double sc = 480.0 + allies * 175.0 + swarm_hits * 165.0 + (ou.info.is_wincon ? 280.0 : 0.0) - cost * eu_cost;
                    if (auto cell = snap_legal(obs, slot, ou.x / 1000, std::min(31, (ou.oy + 1000) / 1000), 1)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                }
            }
            continue;
        }

        struct Probe { int cx; int coy; };
        std::vector<Probe> probes;
        probes.reserve(G.enemy_units.size() + 4);
        for (const auto& eu : G.enemy_units) {
            if (std::max(0, eu.eff_hp - eu.pending_spell_dmg) <= 0) continue;
            int px = 0, poy = 0;
            predict_unit_pos(eu, cm.spell_travel_ms, px, poy);
            if (cid == 28000018 && poy > 15500) continue;
            if (cid == 28000011) {
                probes.push_back({clamp_col(px / 1000) * 1000 + 500, std::max(500, std::min(15500, poy - 1000))});
                if (poy > 19000) probes.push_back({G.enemy_target_x(lane_of_x(px)), 15500});
            } else if (cid == 28000015) {
                probes.push_back({clamp_col(px / 1000) * 1000 + 500, std::max(500, std::min(15500, poy - 1500))});
            } else {
                probes.push_back({px, poy});
            }
        }
        for (const auto& t : {G.enemy_left, G.enemy_right}) {
            if (!t.alive) continue;
            if (cid == 28000011) probes.push_back({t.x, 15500});
            else if (cid != 28000015 && cid != 28000018) probes.push_back({t.x, t.oy});
        }

        for (std::size_t i = 0; i < probes.size(); ++i) {
            const int cx = probes[i].cx, coy = probes[i].coy;
            bool dup = false;
            for (std::size_t j = 0; j < i; ++j) {
                if (std::abs(probes[j].cx - cx) < 900 && std::abs(probes[j].coy - coy) < 900) { dup = true; break; }
            }
            if (dup) continue;
            auto cell = snap_legal(obs, slot, clamp_col(cx / 1000), clamp_row(coy / 1000), 1);
            if (!cell) continue;
            const int actual_cx = cell_cx((*cell)[0]);
            const int actual_coy = cell_cy(obs.own_row((*cell)[1]));
            const int ln = lane_of_x(actual_cx);
            const bool support_wincon = own_wincon_in_lane(ln);

            if ((cid == 28000000 || cid == 28000001 || cid == 28000003 || cid == 28000011 || cid == 28000017) &&
                is_enemy_monk_near(actual_cx, actual_coy, cm.spell_radius)) continue;

            double val = 0.0;
            int targets_hit = 0;
            bool hit_high_value = false, hit_pump = false, hit_building = false, hit_tower = false, hit_siege = false;

            if (cid == 28000007) {
                struct LTarget { int hp; double worth; bool is_tower; bool is_bldg; };
                std::vector<LTarget> lts;
                for (const auto& eu : G.enemy_units) {
                    const int rem = std::max(0, eu.eff_hp - eu.pending_spell_dmg);
                    if (rem <= 0) continue;
                    int px = 0, poy = 0;
                    predict_unit_pos(eu, cm.spell_travel_ms, px, poy);
                    if (dist2d(actual_cx, actual_coy, px, poy) <= cm.spell_radius) {
                        double dmg = std::min(rem, cm.burst_dmg);
                        double w = eu.info.elixir_value_est * 360.0 * std::min(1.0, (dmg / std::max(1, eu.max_hp)) * 1.15);
                        if (rem <= cm.burst_dmg) w += eu.info.elixir_value_est * 100.0;
                        if (eu.info.is_pump) { w += 560.0; hit_pump = true; }
                        if (eu.info.is_siege) { w += 440.0; hit_siege = true; }
                        if (eu.info.is_backline_dps || eu.info.is_sparky) w += 220.0;
                        if (eu.info.is_resettable) w += 260.0;
                        if (support_wincon && eu.info.is_building) w += 320.0;
                        lts.push_back({rem, w, false, eu.info.is_building});
                    }
                }
                for (const auto& t : {G.enemy_left, G.enemy_right, G.enemy_king}) {
                    if (t.alive && dist2d(actual_cx, actual_coy, t.x, t.oy) <= cm.spell_radius + 800) {
                        lts.push_back({t.hp, cm.crown_dmg * (G.is_overtime || G.is_late_normal ? 1.65 : 1.05), true, false});
                    }
                }
                std::sort(lts.begin(), lts.end(), [](const LTarget& a, const LTarget& b) { return a.hp > b.hp; });
                for (std::size_t k = 0; k < std::min<std::size_t>(3, lts.size()); ++k) {
                    val += lts[k].worth;
                    if (!lts[k].is_tower) ++targets_hit; else hit_tower = true;
                    if (lts[k].is_bldg) hit_building = true;
                    if (lts[k].worth >= 1200.0) hit_high_value = true;
                }
                if (actual_coy > 25500 && G.enemy_left.alive && G.enemy_right.alive && !G.enemy_king_awake) continue;
            } else {
                for (const auto& eu : G.enemy_units) {
                    const int rem = std::max(0, eu.eff_hp - eu.pending_spell_dmg);
                    if (rem <= 0) continue;
                    int px = 0, poy = 0;
                    predict_unit_pos(eu, cm.spell_travel_ms, px, poy);
                    if (!spell_hits_unit(cid, cm, actual_cx, actual_coy, eu, px, poy)) continue;
                    ++targets_hit;
                    double eff_dmg = cm.burst_dmg;
                    if (cid == 28000014 && eu.info.is_building) eff_dmg = 1150.0;
                    double dealt = std::min(static_cast<double>(rem), eff_dmg);
                    double unit_w = std::max(0.5, static_cast<double>(eu.info.elixir_value_est)) * 340.0 * (dealt / std::max(1, eu.max_hp));
                    if (eu.info.is_swarm_member) {
                        unit_w = std::min(300.0, rem * 0.6) * (rem <= eff_dmg ? 1.25 : 0.7);
                        if (eu.name == "Goblin_Stab" || eu.name == "Goblin" || eu.name == "BarrelGoblin") unit_w = 320.0;
                        else if (eu.name == "SpearGoblin") unit_w = 230.0;
                        else if (eu.name == "Minion") unit_w = 330.0;
                        else if (eu.name == "Bat" || eu.name == "Bat_EV1") unit_w = 175.0;
                        else if (eu.name == "Skeleton" || eu.name == "Graveyard_rework_Skeleton" || eu.name == "SkeletonArmy_EV1_Soldier") unit_w = 75.0;
                    }
                    if (rem <= eff_dmg && (eu.info.is_backline_dps || eu.info.is_sparky || eu.info.is_wincon)) {
                        unit_w += 270.0; hit_high_value = true;
                    }
                    if ((cid == 28000000 || cid == 28000009) && rem <= eff_dmg + 160 && eu.info.is_backline_dps &&
                        (poy <= 16500 || dist2d(actual_cx, actual_coy, G.enemy_target_x(ln), G.enemy_target_oy(ln)) <= cm.spell_radius + 900 ||
                         G.lanes[ln].remaining_threat > 450.0)) {
                        unit_w += 310.0; hit_high_value = true;
                    }
                    if (eu.info.is_pump) { hit_pump = true; unit_w += 560.0; }
                    if (eu.info.is_siege) { hit_siege = true; unit_w += 400.0; }
                    if (eu.info.is_building) {
                        hit_building = true;
                        if (cid == 28000014) unit_w += 480.0;
                        if (support_wincon && cid == 28000014) unit_w += 280.0;
                    }
                    if ((cid == 28000008 || cid == 28000017) && (eu.info.is_resettable || eu.info.is_charge)) unit_w += 380.0;
                    if (cid == 28000011 && eu.info.is_charge) unit_w += 280.0;
                    if (support_wincon && (eu.info.is_swarm_member || eu.info.is_building) && poy > 15500) unit_w *= 1.25;
                    if (poy < 15000 && G.lanes[lane_of_x(px)].remaining_threat > 300.0) unit_w *= 1.15;
                    val += unit_w;
                }
                if (cid == 28000018 && targets_hit > 0) val += 580.0;
                if (cid == 28000015 && targets_hit > 0) val += 460.0;

                if (cm.crown_dmg > 0) {
                    for (const auto& t : {G.enemy_left, G.enemy_right}) {
                        if (!t.alive) continue;
                        bool hits_t = (cid == 28000011)
                            ? (std::abs(t.x - actual_cx) <= 2200 && t.oy >= actual_coy && t.oy <= actual_coy + 10100)
                            : (cid != 28000015 && cid != 28000018 && dist2d(actual_cx, actual_coy, t.x, t.oy) <= cm.spell_radius + 900);
                        if (hits_t) {
                            hit_tower = true;
                            double tower_mult = (G.is_overtime || G.is_late_normal) ? 1.80 : (G.own_elixir >= 8.5 ? 1.30 : 1.00);
                            if (t.hp <= cm.crown_dmg * 3) tower_mult += 0.55;
                            val += cm.crown_dmg * tower_mult;
                            // Offensive Poison + Graveyard / Miner / GoblinDrill synergy!
                            if (cid == 28000009 && own_chip_active_in_lane(ln, obs.tick)) val += 640.0;
                        }
                    }
                }
            }

            if (!G.enemy_king_awake && G.enemy_left.alive && G.enemy_right.alive && cid != 28000011 && cid != 28000015 && cid != 28000018) {
                if (dist2d(actual_cx, actual_coy, G.enemy_king.x, G.enemy_king.oy) <= cm.spell_radius + 1400) continue;
            }

            double min_required = cost * eu_cost + 160.0;
            if (targets_hit == 0) {
                if (!hit_tower) continue;
                const double edge = tiebreaker_hp_edge();
                const bool finish_low = (G.enemy_tower(ln).alive && G.enemy_tower(ln).hp <= 650 &&
                                         (G.is_overtime || (!G.is_overtime && G.remaining_ms <= 35000)));
                const double min_elix = (G.is_overtime && edge <= -350) ? 5.8 :
                                        ((cid == 28000003) ? 7.2 : ((cid == 28000011 || cid == 28000008 || cid == 28000017) ? 7.8 : 6.6));
                const bool is_cycle_spell = (cid == 28000000 || cid == 28000003 || cid == 28000009 || cid == 28000014 ||
                                             cid == 28000007 || cid == 28000001 || finish_low ||
                                             ((cid == 28000011 || cid == 28000017 || cid == 28000008) && (G.own_elixir >= 8.2 || finish_low)));
                bool allow_cycle = (G.is_overtime || G.is_late_normal || finish_low) &&
                                   (G.own_elixir >= min_elix || (finish_low && G.own_elixir >= cost + 1.0)) &&
                                   std::max(G.lanes[0].remaining_threat, G.lanes[1].remaining_threat) < (finish_low ? 850.0 : 550.0) &&
                                   is_cycle_spell;
                if (!allow_cycle) continue;
                double cycle_bonus = 260.0;
                if (cid == 28000003) cycle_bonus += 240.0; // Log bait Rocket closer!
                if (finish_low) cycle_bonus += 480.0;
                if (edge >= 350.0 && is_endgame_window()) cycle_bonus += 200.0;
                const double cycle_sc = val - cost * eu_cost + cycle_bonus;
                if (cycle_sc > 80.0) consider(best, cycle_sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
                continue;
            }
            if (cid == 28000003 && !hit_pump && !hit_siege && !(hit_tower && hit_high_value) && targets_hit < 3 &&
                !(targets_hit >= 2 && val >= cost * eu_cost + 500.0)) min_required += 560.0;
            if (G.enemy.has_barrel && (cid == 28000011 || cid == 28000001 || cid == 28000015 || cid == 28000017) && !hit_pump && val < cost * eu_cost + 480.0) min_required += 260.0;
            if (cid == 28000014 && !hit_building && !hit_tower && targets_hit < 3) min_required += 350.0;
            if (targets_hit == 1 && !hit_tower && !hit_pump && !hit_siege && !hit_high_value && actual_coy > 15500) min_required += 320.0;
            // Don't waste small spell on a lone tanky troop that won't die to it (e.g. Arrows on RoyalHogs!).
            if ((cid == 28000001 || cid == 28000008 || cid == 28000017 || cid == 28000011) &&
                !hit_tower && !hit_pump && !hit_high_value && val < cost * eu_cost + 200.0 && G.own_elixir < 8.5) {
                min_required += 280.0;
            }

            double net = val - cost * eu_cost;
            if (val >= min_required || (hit_tower && (hit_high_value || hit_building || hit_pump || hit_siege))) {
                consider(best, net, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 5. Simulation-Driven Defensive Placement Optimizer (sim.hpp!)
// ---------------------------------------------------------------------------
inline void score_defense_lane(const cr::Observation& obs, int ln, Candidate& best) {
    const auto& ls = G.lanes[ln];
    if (ls.remaining_threat < 120.0 && ls.enemy_threat_hp < 280.0 && !ls.has_enemy_siege) return;

    // Anti-pile-on pacing! Allow a building pull even after a 1-elixir cycle card if a big wincon is coming.
    const bool need_building_after_cycle = (ls.enemy_building_targeter_hp >= 1000.0 && !ls.has_own_building && ls.recent_def_elixir <= 1.1);
    if ((obs.tick - G.last_def_tick[ln] < 24 || ls.recent_def_count >= 1) &&
        !need_building_after_cycle &&
        ls.remaining_threat < 1350.0 && !(ls.enemy_air_hp > 350 && ls.own_anti_air_dps < 80)) {
        return;
    }

    const bool wait_counter = worth_waiting_for_better_counter(obs, ln);
    const double eu_cost = elixir_unit_cost();
    const bool has_air_threat = (ls.enemy_air_hp > 180.0);
    const bool has_ground_threat = (ls.enemy_ground_hp > 120.0 || ls.enemy_building_targeter_hp > 120.0);
    const bool pure_air = has_air_threat && !has_ground_threat;

    const TrackedUnit* front_enemy = nullptr;
    const TrackedUnit* backline_enemy = nullptr;
    const TrackedUnit* siege_enemy = nullptr;
    double front_oy = 32000.0;
    for (const auto& eu : G.enemy_units) {
        if (eu.lane != ln) continue;
        const int rem = std::max(0, eu.eff_hp - eu.pending_spell_dmg);
        if (rem <= 0) continue;
        if (eu.info.is_siege && eu.oy >= 14000 && eu.oy <= 22000) siege_enemy = &eu;
        if (eu.is_building) continue;
        if (eu.oy <= 20500 && eu.oy < front_oy) { front_oy = eu.oy; front_enemy = &eu; }
        if (eu.info.is_backline_dps && eu.oy <= 15800) {
            if (!backline_enemy || eu.info.elixir_value_est > backline_enemy->info.elixir_value_est) backline_enemy = &eu;
        }
    }

    // Run baseline skirmish simulation ONCE (do nothing!).
    const SimResult base = run_skirmish_sim(G, ln, nullptr, 0, 0, 0, 7.2);

    double urgency = 1.0;
    if (ls.nearest_enemy_oy < 10500) urgency += 0.28;
    if (ls.nearest_enemy_oy < 8000) urgency += 0.35;
    if (G.own_tower(ln).alive && base.own_tower_dmg >= G.own_tower(ln).hp * 0.65) urgency += 0.70;
    if (G.is_overtime) urgency += 0.15;
    if (is_endgame_window() && tiebreaker_hp_edge() >= 350.0) urgency += 0.22; // Lock down when ahead!
    if (ls.has_own_siege) urgency += 0.35;

    // Candidate cells per role (canonical col, orow)
    const int fx_c = front_enemy ? clamp_col(front_enemy->x / 1000) : (lane_x(ln) / 1000);
    const int foy_r = front_enemy ? clamp_row(front_enemy->oy / 1000) : 11;
    const int bx_c = backline_enemy ? clamp_col(backline_enemy->x / 1000) : fx_c;
    const int boy_r = backline_enemy ? clamp_row(backline_enemy->oy / 1000) : foy_r;
    const int mid_pull_c = (ln == 0 ? 8 : 9);
    const int opp_kite_c = (ln == 0 ? 9 : 8);
    const int edge_c = (ln == 0 ? 3 : 14);
    const int safe_c = (ln == 0 ? 6 : 11);

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!is_card_playable(obs, slot, cid, form, cost)) continue;
        auto cm = get_card_meta(cid, form);
        if (cm.is_spell && cid != 28000018 && cid != 28000015) continue;
        if (has_role(cm.roles, Role::Pump)) continue;
        if (cid == 28000004 || cid == 28000010 || cid == 26000058) continue;
        if (cid == 27000013 && !siege_enemy) continue;
        if (cid == 27000008 && !siege_enemy) continue;
        if (cid == 26000032 && !backline_enemy && !siege_enemy) continue;
        if (has_role(cm.roles, Role::BuildingsOnly) && cid != 26000038 && !siege_enemy) continue;
        if (pure_air && !cm.targets_air && !cm.is_building && cid != 26000038) continue;

        if (wait_counter && cost <= 2.0 && !ls.has_enemy_charge && !ls.has_enemy_sparky &&
            cid != 28000015 && !has_role(cm.roles, Role::Reset)) {
            continue;
        }
        if (cost >= 6 && ls.enemy_elixir_on_own_side <= 2.5 && ls.enemy_ground_hp < 1400 &&
            ls.remaining_threat < 700 && base.own_tower_dmg < 700) {
            continue;
        }

        // Build compact smart cell list for this card!
        std::array<cr::Cell, 12> cands{};
        int nc = 0;
        auto add_cand = [&](int c, int r) {
            if (nc >= 12) return;
            c = clamp_col(c); r = clamp_row(r);
            for (int k = 0; k < nc; ++k) if (cands[k][0] == c && cands[k][1] == r) return;
            cands[nc++] = {c, r};
        };

        if (siege_enemy && !cm.is_building) {
            add_cand(siege_enemy->x / 1000, std::min(15, siege_enemy->oy / 1000 - 1));
            add_cand(siege_enemy->x / 1000 + (ln == 0 ? 1 : -1), std::min(15, siege_enemy->oy / 1000 - 2));
        } else if (cm.is_building) {
            if (ls.has_own_building && !siege_enemy) continue;
            // Don't drop short-lived buildings (Cannon/Tesla/BombTower/Inferno) prematurely while enemy tank is still deep in their back!
            if ((cid == 27000000 || cid == 27000006 || cid == 27000004 || cid == 27000003) &&
                ls.nearest_enemy_oy > 18500 && !siege_enemy) {
                continue;
            }
            add_cand(mid_pull_c, 10);       // Classic 4-3 anti-Hog/Balloon/Giant/Pekka pull
            add_cand(mid_pull_c, 9);        // Lower pull
            add_cand(mid_pull_c, 12);       // High pull
            if (ls.has_enemy_air_wincon || ls.enemy_ranged_hp > 1800) {
                add_cand(edge_c + (ln == 0 ? 2 : -2), 12); // Anti-RG / Anti-MinionGiant
            }
            if (siege_enemy) add_cand(edge_c, 11);
        } else if (cid == 26000038) {
            if (!has_ground_threat || pure_air) continue;
            add_cand(opp_kite_c, 12);
            add_cand(opp_kite_c, 13);
            add_cand(mid_pull_c, 10);
        } else if (cid == 26000061) {
            add_cand(mid_pull_c, G.own_king_awake ? 9 : 5);
            add_cand(mid_pull_c, 7);
            add_cand(opp_kite_c, 10);
        } else if (cid == 26000047) {
            add_cand(mid_pull_c, 10);
            add_cand(mid_pull_c, 6);
        } else if (cid == 26000026) {
            add_cand(safe_c, 5);
            add_cand(edge_c, 4);
        } else if (cid == 26000044) {
            add_cand(fx_c, std::max(6, foy_r - 1));
            add_cand(fx_c, std::max(6, foy_r - 2));
            add_cand(safe_c, std::max(6, foy_r - 2));
        } else if (front_enemy && front_enemy->name == "Miner" && front_oy < 9500 && !has_role(cm.roles, Role::GlassCannon)) {
            // Catch Miner directly instead of letting ranged SpearGoblins drift 5 tiles away!
            add_cand(fx_c, foy_r);
            add_cand(fx_c, std::max(3, foy_r - 1));
            add_cand(fx_c + (ln == 0 ? 1 : -1), foy_r);
        } else if (has_role(cm.roles, Role::RangedSupport) || has_role(cm.roles, Role::GlassCannon)) {
            add_cand(safe_c, std::clamp(foy_r - 4, 6, 11));
            add_cand(safe_c, std::clamp(foy_r - 5, 5, 10));
            add_cand(edge_c, std::clamp(foy_r - 5, 4, 10));
            add_cand(mid_pull_c, std::clamp(foy_r - 4, 6, 11));
        } else {
            // Melee / Swarm / Mini-tank / Tank-killer / MK / BarbLog / Delivery
            add_cand(fx_c, std::max(5, std::min(14, foy_r - 1)));
            add_cand(fx_c, std::max(5, std::min(14, foy_r - 2)));
            add_cand(mid_pull_c, std::clamp(foy_r - 2, 7, 12));
            add_cand(mid_pull_c, 10);
            add_cand(opp_kite_c, 11);
            if (backline_enemy && has_role(cm.roles, Role::BacklineSnipe)) {
                add_cand(bx_c, std::min(15, boy_r));
                add_cand(bx_c, std::min(15, boy_r - 1));
            }
            if (ls.has_own_siege) add_cand(edge_c, 14);
        }

        double best_card_sc = -1e9;
        cr::Cell best_cell{0, 0};
        bool found = false;

        for (int i = 0; i < nc; ++i) {
            auto snapped = snap_legal(obs, slot, cands[i][0], cands[i][1], 1);
            if (!snapped) continue;
            const int cx = cell_cx((*snapped)[0]);
            const int coy = cell_cy(obs.own_row((*snapped)[1]));

            const SimResult sr = run_skirmish_sim(G, ln, &cm, cx, coy, form, 7.2);
            double tower_saved = std::max(0.0, base.own_tower_dmg - sr.own_tower_dmg);
            double kill_gain = std::max(0.0, sr.enemy_value_killed - base.enemy_value_killed);

            // Credit special tactical mechanics not fully captured in 7s HP math!
            double mech_bonus = 0.0;
            if (has_role(cm.roles, Role::Spirit)) {
                if (cid == 26000030 || cid == 26000084) {
                    if (ls.has_enemy_sparky || ls.has_enemy_charge) mech_bonus += 380.0;
                    if (ls.enemy_swarm_count >= 3) mech_bonus += 250.0;
                } else if (cid == 26000031 && ls.enemy_swarm_count >= 2) mech_bonus += 300.0;
                else if (cid == 28000016 && ls.own_def_hp < 600) continue;
            }
            if (has_role(cm.roles, Role::Reset) && (ls.has_enemy_sparky || ls.has_enemy_charge)) mech_bonus += 420.0;
            if (cid == 26000061 && !G.own_king_awake && ls.enemy_building_targeter_hp > 1200) mech_bonus += 650.0;
            if (cid == 26000038 && !pure_air && ls.enemy_building_targeter_hp < ls.enemy_threat_hp * 0.6) mech_bonus += 460.0;
            if (cid == 27000003 && (ls.enemy_threat_hp >= 2600 || ls.enemy_building_targeter_hp >= 2200 || ls.has_enemy_egiant)) mech_bonus += 520.0;
            if (cid == 26000047 && G.lanes[0].remaining_threat > 350 && G.lanes[1].remaining_threat > 350) mech_bonus += 550.0;
            if (sr.pulled_to_center && (tower_saved > 120.0 || !sr.enemy_locked_tower)) mech_bonus += 135.0;
            if (ls.has_own_siege && coy >= 12000 && std::abs(cx - lane_x(ln)) <= 2500) mech_bonus += 360.0;
            if (cm.is_building && !siege_enemy && (cm.targets_air || ls.enemy_ground_hp > 400 || ls.enemy_building_targeter_hp > 600)) {
                mech_bonus += (ls.enemy_building_targeter_hp > 600 ? 310.0 : 120.0);
            }
            // Don't waste ground-only buildings (Cannon/BombTower) onto non-building-targeting air/Miner swarms!
            if (cm.is_building && !cm.targets_air && ls.enemy_building_targeter_hp < 300 && ls.enemy_ground_hp < 700) {
                mech_bonus -= 380.0;
            }
            if ((cid == 26000055 || cid == 26000004 || cid == 26000047) && ls.enemy_ground_hp >= 1800) {
                mech_bonus += 320.0;
            }
            // Ranged standoff penalty: avoid dropping fragile ranged right next to enemy melee OR clipping tower vs big spells!
            if (has_role(cm.roles, Role::GlassCannon) && cid != 26000044) {
                for (const auto& eu : G.enemy_units) {
                    if (!eu.is_building && !eu.info.buildings_only && dist2d(cx, coy, eu.x, eu.oy) < 2700.0) {
                        mech_bonus -= 340.0;
                        break;
                    }
                }
                if (G.enemy.has_big_spell && G.enemy.est_elixir >= 3.8 && G.own_tower(ln).alive &&
                    dist2d(cx, coy, G.own_tower(ln).x, G.own_tower(ln).oy) <= 2500.0) {
                    mech_bonus -= 180.0;
                }
            }
            if (form == 1) mech_bonus += 210.0;
            if (sr.splash_deaths >= 1.5 && has_role(cm.roles, Role::Swarm)) mech_bonus -= 320.0 * sr.splash_deaths;

            // Counterpush value for surviving defenders (give MK/Pekka/tanks fair value so they beat blind back-plant!).
            double counterpush = 0.0;
            if ((!cm.is_building || cid == 27000012) && !has_role(cm.roles, Role::Spirit) &&
                !has_role(cm.roles, Role::Cycle) && cid != 26000012 && cid != 26000010 && cid != 28000018) {
                double cp_mult = (cid == 26000055 || cid == 26000004 || cid == 26000047) ? 330.0 : 270.0;
                counterpush = cost * cp_mult * sr.candidate_survive_frac;
            }
            if (cid == 27000012) counterpush = 320.0;

            double total = (tower_saved * 1.10 + kill_gain * 0.85 + sr.backline_killed * 0.60 + mech_bonus) * urgency
                           + counterpush - cost * eu_cost;
            // Small floor bonus when defending an incoming threat that sim capped out at 7s (e.g. Golem/Lava approaching).
            if (base.own_tower_dmg < 100.0 && ls.remaining_threat > 400.0) {
                total += std::min(ls.remaining_threat, sr.candidate_dmg_dealt * 0.9 + (cm.is_building ? 600.0 : 0.0));
            }
            if (total > best_card_sc) {
                best_card_sc = total;
                best_cell = *snapped;
                found = true;
            }
        }

        if (found && best_card_sc > 35.0) {
            consider(best, best_card_sc, cr::play(slot, best_cell[0], best_cell[1]), 2);
        }
    }
}

// ---------------------------------------------------------------------------
// 6. Offense (Graveyard Tank Fix, Xbow Discipline, Beatdown 1x Safety, Support)
// ---------------------------------------------------------------------------
inline void score_offense(const cr::Observation& obs, Candidate& best) {
    const double eu_cost = elixir_unit_cost();
    const double max_threat = std::max(G.lanes[0].remaining_threat, G.lanes[1].remaining_threat);
    const double elix_adv = G.own_elixir - G.enemy.est_elixir;
    // Distinguish active bridge fights from harmless slow units walking deep in enemy territory!
    const bool enemy_active_near = (G.lanes[0].enemy_active_threat_hp >= 580.0 || G.lanes[1].enemy_active_threat_hp >= 580.0);
    const bool enemy_heavy_push = (max_threat >= 480.0) || (G.lanes[0].enemy_elixir_on_own_side >= 4.0 || G.lanes[1].enemy_elixir_on_own_side >= 4.0);
    const bool safe_to_invest = (max_threat < 400.0) && !enemy_active_near;
    const double cap = cap_threshold();
    const bool near_cap = (G.own_elixir >= cap);
    const bool punish_window = (G.enemy.est_elixir <= 3.3 && (obs.tick - G.enemy.last_heavy_play_tick) <= 60);
    const bool core_in_hand = has_high_value_core_in_hand(obs);
    const bool spell_oob = enemy_small_spell_out_of_cycle();
    const bool bldg_oob = enemy_building_out_of_cycle();
    const double tb_edge = tiebreaker_hp_edge();
    const bool protect_lead = is_endgame_window() && (tb_edge >= 400.0) && (G.own_crowns == G.enemy_crowns);
    const bool chase_lead = is_endgame_window() && (tb_edge <= -350.0);

    bool wb_in_hand = false;
    for (int s = 0; s < cr::hand_size; ++s) {
        cr::Id hid = 0; int hf = 0; double hc = 0;
        if (card_in_hand_waitable(obs, s, hid, hf, hc) && hid == 26000058) wb_in_hand = true;
    }

    // Disciplined opposite-lane punish only when enemy committed >= 5 elixir far/back & our lane is covered!
    int opp_punish_lane = -1;
    for (int ln = 0; ln < 2; ++ln) {
        if ((G.lanes[ln].enemy_threat_hp >= 1800.0 || G.lanes[ln].enemy_push_elixir >= 5.5) &&
            G.lanes[ln].remaining_threat < 350.0 && G.enemy_tower(1 - ln).alive) {
            opp_punish_lane = 1 - ln;
        }
    }
    const bool allow_offense_with_threat = (max_threat < 550.0) && punish_window;

    int atk_lane = G.target_lane;
    if (opp_punish_lane >= 0 && G.own_elixir >= 8.0) {
        atk_lane = opp_punish_lane;
    } else if ((punish_window || (obs.tick - G.enemy.last_heavy_play_tick) <= 75) && G.enemy.last_heavy_play_cost >= 5 && safe_to_invest) {
        int opp = 1 - G.enemy.last_heavy_play_lane;
        if (G.enemy_tower(opp).alive || !G.enemy_tower(G.enemy.last_heavy_play_lane).alive) atk_lane = opp;
    }

    int push_lane = -1;
    double best_push_tank = 0.0;
    const TrackedUnit* push_tank = nullptr;
    int gy_lane = -1;
    const TrackedUnit* gy_tank = nullptr;
    int balloon_lane = -1;
    const TrackedUnit* own_balloon = nullptr;
    for (const auto& ou : G.own_units) {
        if (ou.info.is_building || ou.info.is_spirit) continue;
        if ((ou.name == "Balloon" || ou.name == "BalloonHero") && ou.oy >= 10000) {
            own_balloon = &ou; balloon_lane = ou.lane;
        }
        if (ou.oy >= 11500 && ou.eff_hp >= 1300) {
            double pscore = ou.eff_hp + (ou.info.buildings_only ? 1500.0 : 0.0) + (ou.oy >= 15000 ? 600.0 : 0.0);
            if (pscore > best_push_tank) { best_push_tank = pscore; push_lane = ou.lane; push_tank = &ou; }
        }
        // Graveyard needs a REAL tank/mini-tank (>= 1450 HP or tank flag), NOT a fragile IceWizard!
        if (ou.oy >= 12000 && (ou.eff_hp >= 1450 || ou.info.is_tank) && !ou.info.is_swarm_member) {
            if (!gy_tank || ou.eff_hp > gy_tank->eff_hp) { gy_tank = &ou; gy_lane = ou.lane; }
        }
    }

    const bool opening_hold = G.is_early_opening && G.own_elixir < 9.5 && max_threat < 100.0;
    const double enemy_committed_push = G.lanes[0].enemy_push_elixir + G.lanes[1].enemy_push_elixir;
    const bool enemy_bridge_active = enemy_active_near;
    const bool enemy_big_invest = enemy_bridge_active || (enemy_committed_push >= 5.0);
    bool pocket_left_open = !G.enemy_left.alive && G.enemy_king.alive;
    bool pocket_right_open = !G.enemy_right.alive && G.enemy_king.alive;

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!is_card_playable(obs, slot, cid, form, cost)) continue;
        auto cm = get_card_meta(cid, form);
        if (cm.is_spell && cid != 28000004 && cid != 28000010) continue;

        double sc = -1e9;
        int tc = (atk_lane == 0 ? 3 : 14), torow = 14;

        // A. Elixir Collector
        if (cid == 27000007) {
            if (safe_to_invest && !enemy_bridge_active && !G.is_tiebreaker_soon &&
                G.own_elixir >= (near_cap ? 6.0 : 7.8) && (!G.is_overtime || G.remaining_ms > 55000)) {
                tc = G.enemy_left.alive && G.enemy_right.alive ? 9 : (G.own_left.hp >= G.own_right.hp ? 7 : 10);
                torow = 3;
                sc = 1280.0 + (G.is_double ? 180.0 : 0.0) + (near_cap ? 850.0 : 0.0) - cost * 150.0;
            }
        }
        // B. Graveyard (triggers cleanly with ANY mini-tank/tank crossing oy >= 12000!)
        else if (cid == 28000010 && safe_to_invest && !G.is_early_opening) {
            if (gy_tank && (G.own_elixir >= 5.2 || near_cap)) {
                tc = (gy_lane == 0 ? 1 : 16); torow = 25;
                sc = 1750.0 + (gy_tank->oy >= 15000 ? 400.0 : 0.0) + (G.enemy.has_log_arrows ? 0.0 : 180.0) +
                     (elix_adv >= 1.5 ? 240.0 : 0.0) - cost * eu_cost * 0.62;
            } else if (near_cap && elix_adv >= 2.0 && (G.is_double || G.is_triple)) {
                tc = (atk_lane == 0 ? 1 : 16); torow = 25;
                sc = 1250.0 - cost * eu_cost * 0.62;
            }
        }
        // C0. LumberLoon explicit synergy: support alive Balloon with Lumberjack right underneath!
        if (cid == 26000035 && own_balloon && !enemy_heavy_push && G.own_elixir >= cost + 0.5 && sc < 0) {
            tc = clamp_col(own_balloon->x / 1000);
            torow = clamp_row(std::min(14, std::max(10, own_balloon->oy / 1000 - 1)));
            sc = 1150.0 + (elix_adv >= 1.0 ? 220.0 : 0.0) - cost * eu_cost * 0.55;
            (void)balloon_lane;
        }
        // C. Support active tank push (don't blindly overcommit at 0 elixir if opponent pushes!)
        else if (push_tank && safe_to_invest && !enemy_bridge_active && G.own_elixir >= cost + (G.is_double ? 0.8 : 1.5)) {
            if ((has_role(cm.roles, Role::RangedSupport) || cid == 26000048 || cid == 26000068 ||
                 cid == 26000015 || cid == 26000080 || cid == 26000063 || cid == 26000037 ||
                 cid == 26000033 || cid == 26000039 || cid == 26000087 || cid == 26000057 ||
                 cid == 26000006 || cid == 26000049 || cid == 26000005 || cid == 26000018 ||
                 cid == 26000035 || cid == 26000027 || cid == 26000077 || cid == 26000093 ||
                 cid == 26000072 || cid == 26000042 || cid == 26000014 || cid == 26000017 ||
                 cid == 26000007 || cid == 26000023 || cid == 26000034 || cid == 26000052 ||
                 cid == 26000064 || cid == 26000062 || cid == 26000083 || cid == 26000095 ||
                 cid == 27000010 || cid == 26000054 || cid == 26000053) &&
                G.own_units.size() < 14 && !has_role(cm.roles, Role::Spirit)) {
                int p_ln = push_lane;
                tc = clamp_col(push_tank->x / 1000);
                torow = clamp_row(std::min(14, std::max(6, push_tank->oy / 1000 - 3)));
                if (cid == 26000006) { tc = (p_ln == 0 ? 1 : 16); torow = 14; }
                else if (cid == 26000068 || cid == 26000077 || cid == 26000035 || cid == 26000027) {
                    torow = clamp_row(std::min(14, push_tank->oy / 1000 - 2));
                }
                double synergy = 680.0 + (push_tank->info.is_tank ? 420.0 : 0.0) +
                                 (push_tank->oy >= 14500 ? 220.0 : 0.0) + (near_cap ? 650.0 : 0.0) +
                                 (elix_adv >= 2.0 ? 250.0 : 0.0);
                if (cid == 26000033 && push_tank->info.buildings_only) synergy += 500.0;
                if (cid == 26000048 && push_tank->name == "Golem") synergy += 460.0;
                if (cid == 26000068 && push_tank->name.find("ElixirGolem") != std::string::npos) synergy += 540.0;
                if (cid == 26000006 && push_tank->name == "LavaHound") synergy += 580.0;
                if (cid == 26000063 && (push_tank->name == "ElixirGolem" || push_tank->name == "Golem")) synergy += 380.0;
                if (cid == 26000061 && push_tank->name == "RoyalGiant") synergy += 420.0;
                double cand_sc = synergy - cost * eu_cost * 0.62;
                if (cand_sc > sc && !opening_hold) sc = cand_sc;
            }
        }

        // D. Heavy Beatdown Tank / MK / Pekka from back (avoid dropping into enemy 1x investment or early opening!)
        if ((has_role(cm.roles, Role::BeatdownTank) || cid == 26000055 || cid == 26000004) &&
            cid != 26000024 && cid != 26000107 && sc < 0) {
            const bool early_1x = (!G.is_double && !G.is_triple && !G.is_overtime && G.elapsed_ms < 45000);
            bool can_backplant = safe_to_invest && !enemy_big_invest &&
                                 (G.own_elixir >= (G.is_double || G.is_triple ? 7.8 : 9.30)) &&
                                 (elix_adv >= 0.0 || near_cap);
            if (cid == 26000009 || cid == 26000029 || cid == 26000085) {
                can_backplant = safe_to_invest && !enemy_big_invest && !early_1x &&
                                ((G.is_double || G.is_triple) ? (G.own_elixir >= 8.0 && elix_adv >= -0.5)
                                                              : (G.own_elixir >= 9.55 && elix_adv >= 1.2));
            }
            if (cid == 26000055 || cid == 26000004) {
                can_backplant = safe_to_invest && !enemy_bridge_active && !early_1x &&
                                ((G.is_double || G.is_triple) ? (G.own_elixir >= 8.0) : (G.own_elixir >= 9.30));
            }
            if (can_backplant) {
                tc = (atk_lane == 0 ? 5 : 12); torow = 1;
                double cand_sc = 1120.0 + (G.is_double ? 260.0 : 0.0) + (G.is_triple ? 420.0 : 0.0) +
                                 (near_cap ? 680.0 : 0.0) + (elix_adv >= 2.0 ? 280.0 : 0.0) - cost * eu_cost * 0.48;
                if (cand_sc > sc) sc = cand_sc;
            }
        }
        // E. Royal Giant / MinionGiant (support RG rather than feeding lone bridge RG into Hunter/Fisherman!)
        else if ((cid == 26000024 || cid == 26000107) && safe_to_invest && sc < 0) {
            const bool rg_needs_support = (cid == 26000024 && (G.enemy.has_tank_killer || G.enemy.has_building) &&
                                           !punish_window && !bldg_oob && !push_tank && !chase_lead);
            const double rg_min_elix = rg_needs_support ? (G.is_double ? 7.4 : 8.5) : (chase_lead ? 6.2 : 6.7);
            if (G.own_elixir >= rg_min_elix || punish_window || near_cap || push_tank) {
                bool pocket = (atk_lane == 0 && pocket_left_open) || (atk_lane == 1 && pocket_right_open);
                if (pocket) { tc = (atk_lane == 0 ? 6 : 11); torow = 19; }
                else {
                    tc = (atk_lane == 0 ? 3 : 14);
                    torow = (G.own_elixir >= 9.0 && !G.is_double && !punish_window && cid == 26000024) ? 2 : 14;
                }
                double cand_sc = 1120.0 + (punish_window ? 440.0 : 0.0) + (near_cap ? 760.0 : 0.0) +
                                 (bldg_oob ? 320.0 : 0.0) + (chase_lead ? 220.0 : 0.0) +
                                 (form == 1 ? 260.0 : 0.0) - cost * eu_cost * 0.48;
                if (cand_sc > sc && !opening_hold) sc = cand_sc;
            }
        }
        // F. Siege (Xbow / Mortar) — disciplined lock windows!
        else if (has_role(cm.roles, Role::Siege) && safe_to_invest && !enemy_bridge_active && sc < 0) {
            double xbow_elix = (G.enemy.has_beatdown || G.enemy.has_egiant) ? 8.8 : 8.2;
            bool enough = (cid == 27000008)
                ? (obs.tick - G.last_xbow_tick >= 200 && !protect_lead && ((G.own_elixir >= xbow_elix && elix_adv >= 0.3) || (near_cap && elix_adv >= 0.0)))
                : (G.own_elixir >= 5.5 || near_cap);
            if (enough && !G.lanes[atk_lane].has_enemy_egiant) {
                if ((G.is_tiebreaker_soon && tb_edge > 200.0) || (protect_lead && cid == 27000002)) {
                    tc = (atk_lane == 0 ? 6 : 11); torow = 10;
                } else {
                    tc = (atk_lane == 0 ? 3 : 14); torow = 13;
                }
                double cand_sc = 1050.0 + (elix_adv >= 1.5 ? 360.0 : 0.0) + (bldg_oob ? 260.0 : 0.0) +
                                 (near_cap ? 680.0 : 0.0) + (form == 1 ? 260.0 : 0.0) - cost * eu_cost * 0.52;
                if (cand_sc > sc && (!opening_hold || G.own_elixir >= 9.4)) sc = cand_sc;
            }
        }
        // G. Fast Win-Cons (Hog, RoyalHogs, BattleRam, RamRider, Balloon, Wallbreakers, SkelBarrel)
        else if (has_role(cm.roles, Role::FastWinCon) && (safe_to_invest || allow_offense_with_threat || (near_cap && max_threat < 520.0)) && sc < 0) {
            bool wb_combo = (cid == 26000058) && (own_chip_active_in_lane(atk_lane, obs.tick) || (push_tank != nullptr));
            bool lumberloon_ready = (cid == 26000006) && G.own_deck.has_rage && !enemy_heavy_push &&
                                    (G.own_elixir >= (G.is_double ? 7.2 : 8.2));
            bool opp_punish_ok = (opp_punish_lane >= 0) && (G.own_elixir >= cost + 3.2 || near_cap);
            bool good_time = (!enemy_bridge_active && G.own_elixir >= cost + (chase_lead ? 1.2 : 2.2)) || punish_window || opp_punish_ok || near_cap || (push_tank != nullptr) || wb_combo || lumberloon_ready;
            if (cid == 26000058 || cid == 26000056) good_time = wb_combo || (!enemy_bridge_active && G.own_elixir >= cost + 1.8) || near_cap || punish_window || opp_punish_ok;
            if (good_time) {
                bool pocket = (atk_lane == 0 && pocket_left_open) || (atk_lane == 1 && pocket_right_open);
                if (cid == 26000059 && !pocket && G.enemy.has_mk) { tc = 8; torow = 14; }
                else if (cid == 26000058 && !pocket && !wb_combo && (G.own_elixir < 6.5 || G.is_early_opening)) { tc = 8; torow = 14; }
                else if (pocket) { tc = (atk_lane == 0 ? 7 : 10); torow = 19; }
                else if (cid == 26000006) { tc = (atk_lane == 0 ? 0 : 17); torow = 14; }
                else if (cid == 26000021) { tc = (atk_lane == 0 ? 1 : 16); torow = 14; }
                else { tc = (atk_lane == 0 ? 2 : 15); torow = 14; }
                double cand_sc = 860.0 + (punish_window ? 540.0 : 0.0) + (opp_punish_ok ? 300.0 : 0.0) + (near_cap ? 700.0 : 0.0) +
                                 (elix_adv >= 2.0 ? 280.0 : 0.0) + (form == 1 ? 260.0 : 0.0) +
                                 (bldg_oob ? 320.0 : 0.0) + (chase_lead ? 220.0 : 0.0) +
                                 ((cid == 26000058 || cid == 26000056) && spell_oob ? 260.0 : 0.0) +
                                 (push_tank ? 360.0 : 0.0) + (wb_combo ? 460.0 : 0.0) +
                                 (lumberloon_ready ? 220.0 : 0.0) - cost * eu_cost * 0.58;
                if (protect_lead) cand_sc -= 260.0;
                if (cid == 26000006 && !push_tank && !lumberloon_ready && G.own_elixir < 8.5 && !punish_window) cand_sc -= 400.0;
                if (cand_sc > sc && (!opening_hold || wb_combo || opp_punish_ok)) sc = cand_sc;
            }
        }
        // H. Direct Tower Chip (GoblinBarrel, Miner, Drill) — safe outer/back placement + out-of-cycle punish!
        else if ((cid == 28000004 || cid == 26000032 || cid == 27000013) && safe_to_invest && sc < 0) {
            const double chip_buf = (G.own_deck.avg_cost <= 3.5) ? 1.8 : 2.6;
            const bool allow_chip = (!enemy_bridge_active || cid == 26000032 || cid == 27000013) &&
                                    (G.own_elixir >= (near_cap ? cost : cost + chip_buf) || punish_window || push_tank);
            if (allow_chip) {
                int ln = atk_lane;
                if (cid == 28000004) {
                    tc = (ln == 0 ? 3 : 14); torow = 25;
                    if (!spell_oob && (G.enemy.is_card_in_hand_likely(28000011) || G.enemy.is_card_in_hand_likely(28000001))) {
                        int mod = G.play_count % 3;
                        if (mod == 1) torow = 27;
                        else if (mod == 2) tc = (ln == 0 ? 1 : 16);
                    }
                    if (!G.enemy_tower(ln).alive) { tc = 9; torow = 29; }
                } else if (cid == 26000032) {
                    bool sniped = false;
                    for (const auto& eu : G.enemy_units) {
                        if (eu.oy >= 17000 && (eu.info.is_pump || eu.name == "Princess" || eu.name == "Firecracker" ||
                                                eu.name == "BlowdartGoblin" || eu.name == "WitchMother")) {
                            tc = clamp_col(eu.x / 1000); torow = clamp_row(eu.oy / 1000);
                            sniped = true; break;
                        }
                    }
                    if (!sniped) {
                        // Safe outer-side or back tile around Princess Tower (NEVER row 23 front!)
                        int k = (G.play_count + G.last_miner_spot) % 3;
                        if (k == 0) { tc = (ln == 0 ? 1 : 16); torow = 25; }
                        else if (k == 1) { tc = (ln == 0 ? 1 : 16); torow = 26; }
                        else { tc = (ln == 0 ? 3 : 14); torow = 27; }
                        if (!G.enemy_tower(ln).alive) { tc = (ln == 0 ? 7 : 10); torow = 29; }
                    }
                } else {
                    // GoblinDrill: safe side/back corner around Princess Tower (NEVER row 23 front!)
                    int k = G.play_count % 3;
                    if (k == 0) { tc = (ln == 0 ? 1 : 16); torow = 25; }
                    else if (k == 1) { tc = (ln == 0 ? 1 : 16); torow = 26; }
                    else { tc = (ln == 0 ? 3 : 14); torow = 27; }
                    if (!G.enemy_tower(ln).alive) { tc = (ln == 0 ? 7 : 10); torow = 27; }
                }
                double cand_sc = 800.0 + (punish_window ? 380.0 : 0.0) + (near_cap ? 620.0 : 0.0) +
                                 (push_tank ? 360.0 : 0.0) + (form == 1 ? 260.0 : 0.0) +
                                 (spell_oob && (cid == 28000004 || cid == 27000013) ? 360.0 : 0.0) +
                                 (cid == 26000032 && wb_in_hand && G.own_elixir >= 5.0 ? 280.0 : 0.0) +
                                 (chase_lead ? 220.0 : 0.0) - cost * eu_cost * 0.60;
                if (cid == 26000032 && G.enemy.has_pump) cand_sc += 260.0;
                if (cand_sc > sc && !opening_hold) sc = cand_sc;
            }
        }
        // I. Royal Recruits split in back (core of recruits decks!)
        else if (cid == 26000047 && safe_to_invest && (G.own_elixir >= (G.is_double ? 7.1 : 7.6) || near_cap) && sc < 0) {
            tc = 9; torow = 3;
            sc = 1220.0 + (near_cap ? 620.0 : 0.0) + (form == 1 ? 260.0 : 0.0) - cost * eu_cost * 0.46;
        }
        // I2. Mid-weight anchors in back (Rascals, MovingCannon, Bowler, Valk) when high elixir & safe!
        else if ((cid == 26000053 || cid == 26000054 || cid == 26000034) &&
                 safe_to_invest && !enemy_bridge_active && (G.own_elixir >= (G.is_double ? 7.8 : 8.9) || near_cap) && sc < 0) {
            tc = (atk_lane == 0 ? 5 : 12); torow = 2;
            sc = 860.0 + (near_cap ? 720.0 : 0.0) - cost * eu_cost * 0.48;
        }
        // J. Bridge spam pressure
        else if (has_role(cm.roles, Role::BridgeThreat) && safe_to_invest && !enemy_bridge_active && !has_role(cm.roles, Role::FastWinCon) && sc < 0) {
            if (punish_window || (elix_adv >= 2.8 && G.own_elixir >= cost + 2.2)) {
                tc = (atk_lane == 0 ? 3 : 14); torow = 14;
                double cand_sc = 690.0 + (punish_window ? 500.0 : 0.0) - cost * eu_cost * 0.62;
                if (cand_sc > sc && !opening_hold) sc = cand_sc;
            }
        }
        // K. Safe cycle near cap (avoid starving core cards; allow behind tower even with slow distant enemy!)
        else if (sc < 0 && max_threat < 450.0 && !cm.is_spell && !cm.is_building && near_cap && (!core_in_hand || G.own_elixir >= 9.6)) {
            const int cyc_lane = (G.lanes[0].enemy_threat_hp > G.lanes[1].enemy_threat_hp + 300.0) ? 0 :
                                 ((G.lanes[1].enemy_threat_hp > G.lanes[0].enemy_threat_hp + 300.0) ? 1 : atk_lane);
            if (cid == 26000026) { tc = (cyc_lane == 0 ? 3 : 14); torow = (enemy_active_near ? 4 : 14); sc = 560.0 + 700.0 - cost * eu_cost * 0.55; }
            else if (cost <= 3 && !has_role(cm.roles, Role::Swarm) && cid != 26000049) { tc = (cyc_lane == 0 ? 5 : 12); torow = 1; sc = 480.0 + 700.0 - cost * eu_cost * 0.55; }
            else if (cid == 26000010 || cid == 26000030 || cid == 26000031 || cid == 26000084 ||
                     cid == 26000019 || cid == 26000001 || cid == 26000049 || cid == 26000005 ||
                     cid == 26000052 || cid == 26000080 || cid == 26000002 || cid == 26000041) {
                tc = 8; torow = 1; sc = 450.0 + 720.0 - cost * eu_cost * 0.55;
            } else { tc = (cyc_lane == 0 ? 5 : 12); torow = 2; sc = 420.0 + 700.0 - cost * eu_cost * 0.50; }
        }
        // L. Passive defensive building cycle near cap
        else if (sc < 0 && max_threat < 450.0 && near_cap && cm.is_building && !has_role(cm.roles, Role::Siege) && (!core_in_hand || G.own_elixir >= 9.6)) {
            tc = (atk_lane == 0 ? 8 : 9);
            torow = (cid == 27000009 || cid == 27000001 || cid == 27000012) ? 7 : 10;
            sc = 520.0 + 700.0 - cost * eu_cost * 0.50;
        }

        if (sc > 0.0) {
            if (auto cell = snap_legal(obs, slot, tc, torow, 2)) consider(best, sc, cr::play(slot, (*cell)[0], (*cell)[1]), 2);
        }
    }
}

inline void score_anti_leak(const cr::Observation& obs, Candidate& best) {
    if (best.kind != 0 || G.own_elixir < 9.65) return;
    // NEVER freeze at 10.0 elixir! If enemy has a threat, stage our card IN THE THREATENED LANE (behind tower / center pull).
    const double t0 = G.lanes[0].enemy_threat_hp + G.lanes[0].remaining_threat;
    const double t1 = G.lanes[1].enemy_threat_hp + G.lanes[1].remaining_threat;
    const bool threat_present = (std::max(t0, t1) >= 450.0);
    const int stage_lane = threat_present ? (t0 >= t1 ? 0 : 1) : G.target_lane;

    double best_sc = -1e9;
    cr::Action act = cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        cr::Id cid = 0; int form = 0; double cost = 0;
        if (!is_card_playable(obs, slot, cid, form, cost)) continue;
        auto cm = get_card_meta(cid, form);
        if (cm.is_spell && cid != 28000004 && cid != 28000010 && cid != 28000018 && cid != 28000015) {
            if (cid == 28000012 || cid == 28000005 || cid == 28000002) continue;
            int ln = G.target_lane;
            int tc = G.enemy_target_x(ln) / 1000;
            int torow = (cid == 28000011) ? 15 : G.enemy_target_oy(ln) / 1000;
            if (auto cell = snap_legal(obs, slot, tc, torow, 2)) {
                // ALWAYS strongly prefer playing ANY troop/building over burning a spell on an empty tower!
                double sc = -900.0 + cm.crown_dmg * 0.25;
                if (sc > best_sc) { best_sc = sc; act = cr::play(slot, (*cell)[0], (*cell)[1]); }
            }
            continue;
        }
        int tc = (stage_lane == 0 ? 5 : 12), torow = threat_present ? 3 : 2;
        if (cid == 28000004 || cid == 28000010) {
            tc = (G.target_lane == 0 ? 3 : 14); torow = 25;
        } else if (has_role(cm.roles, Role::FastWinCon) || has_role(cm.roles, Role::Siege)) {
            int pln = threat_present ? (1 - stage_lane) : G.target_lane;
            if (!G.enemy_tower(pln).alive) pln = stage_lane;
            tc = (pln == 0 ? 3 : 14); torow = 14;
        } else if (cm.is_building && cid != 27000007) {
            tc = (stage_lane == 0 ? 8 : 9); torow = threat_present ? 10 : 9;
        } else if (has_role(cm.roles, Role::RangedSupport) || has_role(cm.roles, Role::GlassCannon)) {
            tc = (stage_lane == 0 ? 5 : 12); torow = 4;
        }
        if (auto cell = snap_legal(obs, slot, tc, torow, 3)) {
            const bool short_def_bldg = (cid == 27000000 || cid == 27000006 || cid == 27000004 || cid == 27000003);
            const bool passive_spawner = (cid == 27000009 || cid == 27000001 || cid == 27000012 || cid == 27000007);
            const bool early_1x = (!G.is_double && !G.is_triple && !G.is_overtime && G.elapsed_ms < 45000);
            const bool heavy_reactive = (cid == 26000055 || cid == 26000004 || cid == 26000009 || cid == 26000029 || cid == 26000085);
            double sc = 600.0 + (has_role(cm.roles, Role::BeatdownTank) && !early_1x ? 120.0 : 0.0) +
                        ((cid == 26000055 || cid == 26000004) && !early_1x ? 120.0 : 0.0) +
                        (cid == 26000047 ? 120.0 : 0.0) +
                        (has_role(cm.roles, Role::Siege) ? 80.0 : 0.0) +
                        (has_role(cm.roles, Role::Cycle) && !cm.is_spell ? 110.0 : 0.0) +
                        (passive_spawner ? 110.0 : 0.0) +
                        (threat_present && !has_role(cm.roles, Role::BuildingsOnly) && !cm.is_spell ? 140.0 : 0.0) -
                        (early_1x && heavy_reactive ? 280.0 : 0.0) -
                        (short_def_bldg && !threat_present ? 320.0 : 0.0) -
                        cost * 4.0 + (cm.is_spell ? -400.0 : 50.0);
            if (sc > best_sc) { best_sc = sc; act = cr::play(slot, (*cell)[0], (*cell)[1]); }
        }
    }
    if (best_sc > -1e8) { best.score = best_sc; best.action = act; best.kind = 2; }
}

}  // namespace bot

void init(int seat) {
    bot::G.reset(seat);
}

cr::Action decide(const cr::Observation& obs) {
    bot::G.update(obs);

    bot::Candidate best{};
    best.score = bot::wait_baseline_score();
    best.action = cr::wait();
    best.kind = 0;

    // 1. Immediate lethal spell check (always highest priority!).
    bot::score_lethal_spells(obs, best);
    if (best.score > 50000.0) {
        if (const auto* play = std::get_if<cr::Play>(&best.action)) {
            if (obs.is_legal_cell(play->slot, play->cell[0], play->cell[1]) && obs.placements[play->slot]) {
                cr::Id cid = obs.placements[play->slot]->effective_card_id.value_or(
                    obs.placements[play->slot]->visible_card_id.value_or(0));
                int form = obs.placements[play->slot]->form_code.value_or(0);
                bot::G.record_own_play(obs.tick, cid, form, bot::cell_cx(play->cell[0]), bot::cell_cy(obs.own_row(play->cell[1])));
                return best.action;
            }
        }
    }

    // Hard anti-double-enqueue: wait 1 step when a card is still queued, unless critical barrel intercept!
    const bool card_in_queue = (bot::G.pending_card_count >= 1);
    if (!card_in_queue) {
        bot::score_abilities(obs, best);
        bot::score_incoming_counters(obs, best);
        bot::score_defense_lane(obs, 0, best);
        bot::score_defense_lane(obs, 1, best);
        bot::score_spells(obs, best);
        bot::score_offense(obs, best);
        bot::score_anti_leak(obs, best);
    } else {
        bot::score_incoming_counters(obs, best); // Only allow urgent barrel spell if not already pending
        bot::score_abilities(obs, best);
    }

    if (const auto* play = std::get_if<cr::Play>(&best.action)) {
        if (!obs.is_legal_cell(play->slot, play->cell[0], play->cell[1])) return cr::wait();
        if (obs.placements[play->slot]) {
            cr::Id cid = obs.placements[play->slot]->effective_card_id.value_or(
                obs.placements[play->slot]->visible_card_id.value_or(0));
            int form = obs.placements[play->slot]->form_code.value_or(0);
            bot::G.record_own_play(obs.tick, cid, form, bot::cell_cx(play->cell[0]), bot::cell_cy(obs.own_row(play->cell[1])));
        }
    } else if (const auto* ab = std::get_if<cr::ActivateAbility>(&best.action)) {
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ab->source_entity) == obs.ability_sources.end()) {
            return cr::wait();
        }
        bot::G.last_action_tick = obs.tick;
    }

    return best.action;
}
