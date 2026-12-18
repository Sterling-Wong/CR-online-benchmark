#pragma once

#include "cards_info.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bot {

inline constexpr int LEFT_X = 3500;
inline constexpr int RIGHT_X = 14500;
inline constexpr int KING_X = 9000;
inline constexpr int RIVER_Y = 16000;
inline constexpr int OWN_KING_Y = 3000;
inline constexpr int OWN_PRINCESS_Y = 6500;
inline constexpr int ENEMY_PRINCESS_Y = 25500;
inline constexpr int ENEMY_KING_Y = 29000;

inline constexpr int PRINCESS_DPS = 160;
inline constexpr int KING_DPS = 145;

inline double dist2d(int x1, int y1, int x2, int y2) {
    const double dx = static_cast<double>(x1 - x2);
    const double dy = static_cast<double>(y1 - y2);
    return std::sqrt(dx * dx + dy * dy);
}

inline int cell_cx(int col) { return col * 1000 + 500; }
inline int cell_cy(int orow) { return orow * 1000 + 500; }
inline int clamp_col(int c) { return std::clamp(c, 0, cr::columns - 1); }
inline int clamp_row(int r) { return std::clamp(r, 0, cr::rows - 1); }
inline int lane_of_x(int x) { return x < KING_X ? 0 : 1; }
inline int lane_x(int lane) { return lane == 0 ? LEFT_X : RIGHT_X; }

inline std::optional<std::string> safe_json_str(const cr::Json& obj, std::string_view key) {
    const auto& v = obj.get(key);
    if (v.is_null()) return std::nullopt;
    try { return v.as<std::string>(); } catch (...) { return std::nullopt; }
}

inline std::optional<cr::Id> safe_json_int(const cr::Json& obj, std::string_view key) {
    const auto& v = obj.get(key);
    if (v.is_null()) return std::nullopt;
    try { return v.as<cr::Id>(); } catch (...) { return std::nullopt; }
}

struct TowerState {
    bool alive = false;
    int hp = 0;
    int max_hp = 4858;
    int x = 0;
    int oy = 0;
    cr::Id entity_id = -1;
    std::string kind;
};

struct TrackedUnit {
    cr::Id entity_id = -1;
    int owner = 0;
    std::string name;
    int x = 0;
    int oy = 0;
    int hp = 0;
    int max_hp = 1;
    int shield = 0;
    int eff_hp = 1;
    int pending_spell_dmg = 0; // Expected damage from our OWN in-flight spells!
    int deploy_ms = 0;
    bool is_building = false;
    int lane = 0;
    UnitInfo info{};
    int proj_target_x = 0;
    int proj_target_oy = 0;
    int est_vx = 0;
    int est_vy = 0;
    bool has_velocity = false;
};

struct RecentPlay {
    cr::Id card_id = 0;
    int tick = 0;
    int expires_tick = 0;
    int x = 0;
    int oy = 0;
    int lane = 0;
    int radius = 0;
    int burst_dmg = 0;
    bool is_spell = false;
    bool is_damage_spell = false;
    bool is_barrel_resp = false;
    bool hits_air = false;
    bool hits_buildings = false;
    double def_power_est = 0.0;
    double elixir_cost = 0.0;
};

struct IncomingEvent {
    std::string native_id;
    cr::Id card_id = 0;
    int tick = 0;
    int x = 0;
    int oy = 0;
    bool has_pos = false;
    bool expired = false;
    bool answered = false;
    int form_code = 0;
};

struct OwnDeckProfile {
    bool has_beatdown = false;
    bool has_golem_lava = false;
    bool has_egiant = false;
    bool has_egolem = false;
    bool has_sparky = false;
    bool has_rg = false;
    bool has_hog_ram = false;
    bool has_barrel = false;
    bool has_graveyard = false;
    bool has_drill = false;
    bool has_miner = false;
    bool has_wallbreakers = false;
    bool has_siege = false;
    bool has_xbow = false;
    bool has_mortar = false;
    bool has_pump = false;
    bool has_def_building = false;
    bool has_small_spell = false;
    bool has_big_spell = false;
    bool has_tornado = false;
    bool has_freeze = false;
    bool has_rage = false;
    bool has_bait_cards = false;
    bool has_recruits = false;
    bool has_balloon = false;
    bool has_mk_pekka = false;
    double avg_cost = 3.5;
    int spell_count = 0;
    bool initialized = false;
};

struct LaneStats {
    double enemy_threat_hp = 0.0;
    double enemy_threat_dps = 0.0;
    double enemy_ground_hp = 0.0;
    double enemy_air_hp = 0.0;
    double enemy_swarm_count = 0.0;
    double enemy_building_targeter_hp = 0.0;
    double enemy_splash_count = 0.0;
    double enemy_backline_count = 0.0;
    double enemy_elixir_on_own_side = 0.0;
    double own_def_hp = 0.0;
    double own_def_dps = 0.0;
    double own_push_hp = 0.0;
    double own_push_dps = 0.0;
    double own_tank_hp = 0.0;
    double own_air_dps = 0.0;
    double own_anti_air_dps = 0.0;
    double own_elixir_in_lane = 0.0;
    double enemy_push_elixir = 0.0; // Enemy troops committed on enemy side (oy <= 25500)
    double recent_def_power = 0.0;
    double recent_def_elixir = 0.0;
    int recent_def_count = 0;
    double enemy_active_threat_hp = 0.0; // Threats actually near/on our side or fast approaching
    bool has_own_building = false;
    bool has_own_siege = false;
    bool has_enemy_building = false;
    bool has_enemy_siege = false;
    bool has_enemy_egiant = false;
    bool has_enemy_sparky = false;
    bool has_enemy_air_wincon = false;
    bool has_enemy_charge = false;
    bool has_enemy_death_bomb = false;
    bool has_enemy_monk = false;
    bool has_enemy_swarm_wincon = false;
    double nearest_enemy_oy = 32000.0;
    double unopposed_tower_dmg = 0.0;
    double covered_tower_dmg = 0.0;
    double remaining_threat = 0.0;
    double enemy_total_hp = 0.0;
    double enemy_ranged_hp = 0.0;
    double enemy_eff_hp_after_spells = 0.0;
};

struct EnemyMemory {
    std::vector<cr::Id> deck;
    std::vector<cr::Id> recent_played;
    std::set<std::string> seen_native_ids;
    std::unordered_map<cr::Id, int> last_seen_tick;
    std::unordered_map<cr::Id, std::array<int, 2>> last_pos;
    std::unordered_map<cr::Id, int> last_pos_tick;
    std::vector<IncomingEvent> incoming;

    double est_elixir = 6.0;
    int last_elapsed_ms = 0;
    bool has_pump = false;
    bool has_barrel = false;
    bool has_graveyard = false;
    bool has_drill = false;
    bool has_miner = false;
    bool has_log_arrows = false;
    bool has_zap_snow = false;
    bool has_big_spell = false;
    bool has_swarm = false;
    bool has_air_wincon = false;
    bool has_building = false;
    bool has_tank_killer = false;
    bool has_beatdown = false;
    bool has_hog_ram = false;
    bool has_siege = false;
    bool has_sparky = false;
    bool has_egiant = false;
    bool has_mk = false;
    bool has_pekka = false;
    bool has_princess = false;
    bool has_firecracker = false;
    bool has_dart_gob = false;
    int last_heavy_play_tick = -1000;
    int last_heavy_play_lane = 0;
    int last_heavy_play_cost = 0;

    bool is_card_in_hand_likely(cr::Id id) const {
        if (deck.size() < 5) {
            return std::find(deck.begin(), deck.end(), id) != deck.end();
        }
        int dist = 0;
        for (int i = static_cast<int>(recent_played.size()) - 1; i >= 0; --i) {
            if (recent_played[i] == id) return dist >= 4;
            ++dist;
        }
        return std::find(deck.begin(), deck.end(), id) != deck.end();
    }

    bool knows_card(cr::Id id) const {
        return std::find(deck.begin(), deck.end(), id) != deck.end();
    }

    void note_card(cr::Id id) {
        if (id == 0 || id == 28000006) return;
        if (std::find(deck.begin(), deck.end(), id) == deck.end() && deck.size() < 8) {
            deck.push_back(id);
        }
        recent_played.push_back(id);
        if (recent_played.size() > 16) recent_played.erase(recent_played.begin());
        if (id == 27000007) has_pump = true;
        if (id == 28000004) has_barrel = true;
        if (id == 28000010) has_graveyard = true;
        if (id == 27000013) has_drill = true;
        if (id == 26000032) has_miner = true;
        if (id == 28000011 || id == 28000001 || id == 28000015) has_log_arrows = true;
        if (id == 28000008 || id == 28000017) has_zap_snow = true;
        if (id == 28000000 || id == 28000003 || id == 28000007 || id == 28000009) has_big_spell = true;
        if (id == 26000012 || id == 26000041 || id == 26000002 || id == 26000049 ||
            id == 26000005 || id == 26000008 || id == 26000025) has_swarm = true;
        if (id == 26000006 || id == 26000029 || id == 26000056 || id == 26000107) has_air_wincon = true;
        if (id == 27000000 || id == 27000001 || id == 27000002 || id == 27000003 ||
            id == 27000004 || id == 27000006 || id == 27000008 || id == 27000009 || id == 27000012) has_building = true;
        if (id == 26000004 || id == 26000018 || id == 26000037 || id == 27000003 ||
            id == 26000043 || id == 26000044 || id == 26000065) has_tank_killer = true;
        if (id == 26000009 || id == 26000003 || id == 26000029 || id == 26000085 ||
            id == 26000060 || id == 26000067 || id == 26000024) has_beatdown = true;
        if (id == 26000021 || id == 26000059 || id == 26000036 || id == 26000051 || id == 26000058) has_hog_ram = true;
        if (id == 27000008 || id == 27000002) has_siege = true;
        if (id == 26000033) has_sparky = true;
        if (id == 26000085) has_egiant = true;
        if (id == 26000055) has_mk = true;
        if (id == 26000004) has_pekka = true;
        if (id == 26000026) has_princess = true;
        if (id == 26000064) has_firecracker = true;
        if (id == 26000040) has_dart_gob = true;
    }
};

struct MatchState {
    int seat = 0;
    int play_count = 0;
    int last_action_tick = -100;
    int last_spell_tick = -100;
    int last_xbow_tick = -500;
    int last_def_tick[2] = {-100, -100};
    int last_miner_spot = 0;
    int prev_elapsed_ms = 0;
    bool first_obs = true;

    OwnDeckProfile own_deck;
    EnemyMemory enemy;
    std::vector<RecentPlay> own_recent;

    // Barrel projectile tracker for preemptive Log/Arrows/Snowball
    std::unordered_map<cr::Id, std::array<int, 3>> barrel_proj_prev; // id -> [x, oy, tick]
    int predicted_barrel_tick = -1000;
    int predicted_barrel_x = 0;
    int predicted_barrel_oy = 0;
    bool has_predicted_barrel = false;

    double own_elixir = 6.0;
    double elixir_mult = 1.0;
    int elapsed_ms = 0;
    int remaining_ms = 180000;
    bool is_overtime = false;
    bool is_double = false;
    bool is_triple = false;
    bool is_late_normal = false;
    bool is_early_opening = false;
    bool is_tiebreaker_soon = false;

    TowerState own_king, own_left, own_right;
    TowerState enemy_king, enemy_left, enemy_right;
    bool own_king_awake = false;
    bool enemy_king_awake = false;
    int own_crowns = 0;
    int enemy_crowns = 0;

    std::vector<TrackedUnit> own_units;
    std::vector<TrackedUnit> enemy_units;
    std::vector<TrackedUnit> enemy_projectiles;
    std::array<LaneStats, 2> lanes;

    int target_lane = 0;
    int lowest_own_tower_hp = 4858;
    int lowest_enemy_tower_hp = 4858;
    bool pending_def_lane[2] = {false, false};
    int pending_def_count[2] = {0, 0};
    bool pending_spell_near_enemy_tower[2] = {false, false};
    bool pending_barrel_response = false;
    int pending_card_count = 0;

    void reset(int s) {
        *this = MatchState{};
        seat = s;
    }

    const TowerState& own_tower(int lane) const { return lane == 0 ? own_left : own_right; }
    const TowerState& enemy_tower(int lane) const { return lane == 0 ? enemy_left : enemy_right; }

    int enemy_target_x(int lane) const {
        const auto& t = enemy_tower(lane);
        return t.alive ? t.x : enemy_king.x;
    }
    int enemy_target_oy(int lane) const {
        const auto& t = enemy_tower(lane);
        return t.alive ? t.oy : enemy_king.oy;
    }
    int own_target_x(int lane) const {
        const auto& t = own_tower(lane);
        return t.alive ? t.x : own_king.x;
    }
    int own_target_oy(int lane) const {
        const auto& t = own_tower(lane);
        return t.alive ? t.oy : own_king.oy;
    }

    void record_own_play(int tick, cr::Id cid, int form, int x, int oy) {
        auto cm = get_card_meta(cid, form);
        RecentPlay rp{};
        rp.card_id = cid;
        rp.tick = tick;
        rp.x = x;
        rp.oy = oy;
        rp.lane = lane_of_x(x);
        rp.is_spell = cm.is_spell;
        rp.hits_air = cm.targets_air;
        rp.hits_buildings = cm.hits_buildings;
        rp.radius = cm.spell_radius;
        rp.burst_dmg = cm.burst_dmg;
        rp.elixir_cost = static_cast<double>(cm.cost);

        if (cid == 28000011) { rp.expires_tick = tick + 34; rp.is_damage_spell = true; }       // Log
        else if (cid == 28000015) { rp.expires_tick = tick + 30; rp.is_damage_spell = true; rp.def_power_est = 750; } // BarbLog
        else if (cid == 28000001) { rp.expires_tick = tick + 32; rp.is_damage_spell = true; }  // Arrows
        else if (cid == 28000000) { rp.expires_tick = tick + 26; rp.is_damage_spell = true; }  // Fireball
        else if (cid == 28000017) { rp.expires_tick = tick + 26; rp.is_damage_spell = true; }  // Snowball
        else if (cid == 28000008) { rp.expires_tick = tick + 14; rp.is_damage_spell = true; }  // Zap
        else if (cid == 28000003) { rp.expires_tick = tick + 38; rp.is_damage_spell = true; }  // Rocket
        else if (cid == 28000007) { rp.expires_tick = tick + 18; rp.is_damage_spell = true; }  // Lightning
        else if (cid == 28000009) { rp.expires_tick = tick + 150; rp.is_damage_spell = true; } // Poison (8s!)
        else if (cid == 28000014) { rp.expires_tick = tick + 60; rp.is_damage_spell = true; }  // Earthquake
        else if (cid == 28000018) { rp.expires_tick = tick + 68; rp.is_damage_spell = true; rp.def_power_est = 900; } // RoyalDelivery
        else if (cid == 28000012) { rp.expires_tick = tick + 24; rp.is_damage_spell = false; } // Tornado
        else if (cid == 28000005) { rp.expires_tick = tick + 75; rp.is_damage_spell = false; } // Freeze
        else if (cid == 28000002) { rp.expires_tick = tick + 20; rp.is_damage_spell = true; }  // Rage
        else {
            // Deployed troop or building: give ~1.5s commit window!
            rp.expires_tick = tick + (cm.deploy_ms / 50) + 12;
            if (oy < 16500 && !cm.buildings_only) {
                rp.def_power_est = cm.dps * 2.5 + cm.total_hp * 0.22;
                if (cm.is_building) rp.def_power_est = 650.0 + cm.dps * 2.2;
                last_def_tick[rp.lane] = tick;
            }
        }
        if (oy < 10500 && std::abs(x - lane_x(rp.lane)) < 4000) {
            rp.is_barrel_resp = true;
            for (auto& ie : enemy.incoming) {
                if (ie.card_id == 28000004 && lane_of_x(ie.x) == rp.lane && !ie.expired) {
                    ie.answered = true;
                }
            }
        }
        own_recent.push_back(rp);
        if (cid == 27000008) last_xbow_tick = tick;
        if (rp.is_spell && cid != 28000004 && cid != 28000010) last_spell_tick = tick;
        last_action_tick = tick;
        ++play_count;
    }

    bool barrel_recently_answered(int ln, int tick) const {
        for (const auto& rp : own_recent) {
            if (rp.is_barrel_resp && rp.lane == ln && tick - rp.tick <= 48) {
                return true;
            }
        }
        return false;
    }

    bool recent_spell_covers_unit(const RecentPlay& rp, const TrackedUnit& eu) const {
        if (!rp.is_damage_spell) return false;
        if (eu.info.flying && !rp.hits_air) return false;
        if (eu.info.is_building && !rp.hits_buildings) return false;
        if (rp.card_id == 28000011) {
            return std::abs(eu.x - rp.x) <= 2100 && eu.oy >= rp.oy - 1000 && eu.oy <= rp.oy + 10100;
        }
        if (rp.card_id == 28000015) {
            return std::abs(eu.x - rp.x) <= 1550 && eu.oy >= rp.oy - 800 && eu.oy <= rp.oy + 4500;
        }
        return dist2d(rp.x, rp.oy, eu.x, eu.oy) <= rp.radius + 350;
    }

    void update_deck_profile(const cr::Player& own) {
        if (own_deck.initialized || own.deck.empty()) return;
        own_deck = OwnDeckProfile{};
        double sum_cost = 0.0;
        int n = 0, bait = 0;
        for (cr::Id cid : own.deck) {
            auto cm = get_card_meta(cid, 0);
            sum_cost += cm.cost;
            ++n;
            if (cm.is_spell && !has_role(cm.roles, Role::SpellTroop)) ++own_deck.spell_count;
            if (has_role(cm.roles, Role::BeatdownTank)) own_deck.has_beatdown = true;
            if (cid == 26000009 || cid == 26000029) own_deck.has_golem_lava = true;
            if (cid == 26000085) own_deck.has_egiant = true;
            if (cid == 26000067) own_deck.has_egolem = true;
            if (cid == 26000033) own_deck.has_sparky = true;
            if (cid == 26000024) own_deck.has_rg = true;
            if (cid == 26000021 || cid == 26000059 || cid == 26000036 || cid == 26000051) own_deck.has_hog_ram = true;
            if (cid == 28000004) { own_deck.has_barrel = true; ++bait; }
            if (cid == 28000010) own_deck.has_graveyard = true;
            if (cid == 27000013) own_deck.has_drill = true;
            if (cid == 26000032) own_deck.has_miner = true;
            if (cid == 26000058) { own_deck.has_wallbreakers = true; ++bait; }
            if (cid == 27000008) { own_deck.has_siege = true; own_deck.has_xbow = true; }
            if (cid == 27000002) { own_deck.has_siege = true; own_deck.has_mortar = true; }
            if (cid == 27000007) own_deck.has_pump = true;
            if (has_role(cm.roles, Role::DefBuilding) && !has_role(cm.roles, Role::Siege) && cid != 27000013) own_deck.has_def_building = true;
            if (has_role(cm.roles, Role::SmallSpell) && !has_role(cm.roles, Role::SpellTroop)) own_deck.has_small_spell = true;
            if (has_role(cm.roles, Role::BigSpell) && cid != 28000005) own_deck.has_big_spell = true;
            if (cid == 28000012) own_deck.has_tornado = true;
            if (cid == 28000005) own_deck.has_freeze = true;
            if (cid == 28000002) own_deck.has_rage = true;
            if (cid == 26000047) own_deck.has_recruits = true;
            if (cid == 26000006) own_deck.has_balloon = true;
            if (cid == 26000055 || cid == 26000004) own_deck.has_mk_pekka = true;
            if (cid == 26000026 || cid == 26000040 || cid == 26000041 || cid == 26000012 || cid == 26000056) ++bait;
        }
        own_deck.has_bait_cards = (bait >= 2);
        if (n > 0) own_deck.avg_cost = sum_cost / n;
        own_deck.initialized = true;
    }

    void update(const cr::Observation& obs) {
        const auto& own = obs.own_player();
        update_deck_profile(own);

        elixir_mult = obs.elixir_multiplier.value_or(1.0);
        elapsed_ms = obs.elapsed_ms.value_or(obs.tick * 50);
        remaining_ms = obs.remaining_ms.value_or(180000);
        own_elixir = obs.effective_elixir.value_or(own.elixir_exact.value_or(0.0));
        is_overtime = (obs.phase == "overtime");
        is_double = (elixir_mult >= 1.9 && elixir_mult < 2.9);
        is_triple = (elixir_mult >= 2.9);
        is_late_normal = (!is_overtime && remaining_ms <= 60000);
        is_early_opening = (!is_overtime && obs.tick < 220);
        is_tiebreaker_soon = (is_overtime && remaining_ms <= 45000);

        // Expire old recent plays.
        own_recent.erase(std::remove_if(own_recent.begin(), own_recent.end(),
            [&](const RecentPlay& rp) { return obs.tick > rp.expires_tick; }), own_recent.end());

        // Enemy elixir tracking.
        if (first_obs) {
            first_obs = false;
            enemy.est_elixir = own.elixir_exact.value_or(6.0);
            enemy.last_elapsed_ms = elapsed_ms;
            prev_elapsed_ms = elapsed_ms;
        } else {
            int dt_ms = std::max(0, elapsed_ms - enemy.last_elapsed_ms);
            enemy.last_elapsed_ms = elapsed_ms;
            double regen_ms = 2800.0 / std::max(0.5, elixir_mult);
            enemy.est_elixir = std::min(10.0, enemy.est_elixir + static_cast<double>(dt_ms) / regen_ms);
        }

        // Incremental events (deduplicated by native_event_id).
        for (const auto& ev : obs.events) {
            if (!ev.owner || *ev.owner == obs.owner) continue;
            const auto native_id = safe_json_str(ev.data, "native_event_id").value_or("");
            if (ev.event_type == "action_executed") {
                if (!native_id.empty() && enemy.seen_native_ids.count(native_id)) continue;
                if (!native_id.empty()) enemy.seen_native_ids.insert(native_id);
                const auto kind = safe_json_str(ev.data, "kind").value_or("play_card");
                const int form = static_cast<int>(safe_json_int(ev.data, "form_code").value_or(0));
                if (kind == "activate_ability") {
                    const auto ab_id = safe_json_str(ev.data, "ability_id").value_or("");
                    double ab_cost = 2.0;
                    if (ab_id == "ArcherQueenRapid" || ab_id == "GoldenKnightChain" || ab_id == "Deflect" ||
                        ab_id == "MightyMinerLaneSwitch" || ab_id == "MiniPekkHeroAbility" || ab_id == "BarbLogHeroAbility") {
                        ab_cost = 1.0;
                    } else if (ab_id == "ChampGuardianAbility" || ab_id == "ValkyrieHero_Ability" ||
                               ab_id == "Musketeer_hero_Ability" || ab_id == "DarkPrinceHero_Ability" ||
                               ab_id == "BerserkerHeroAbility") {
                        ab_cost = 3.0;
                    }
                    enemy.est_elixir = std::max(0.0, enemy.est_elixir - ab_cost);
                } else if (ev.card_id) {
                    cr::Id cid = *ev.card_id;
                    auto cm = get_card_meta(cid, form);
                    double cost = (cid == 28000006) ? 4.0 : cm.cost;
                    enemy.est_elixir = std::max(0.0, enemy.est_elixir - cost);
                    enemy.note_card(cid);
                    enemy.last_seen_tick[cid] = ev.tick;
                    if (cost >= 5 || cid == 27000007 || cid == 26000033) {
                        enemy.last_heavy_play_tick = ev.tick;
                        enemy.last_heavy_play_cost = static_cast<int>(cost);
                        if (ev.position) enemy.last_heavy_play_lane = lane_of_x((*ev.position)[0]);
                    }
                    if (cid == 28000004 || cid == 26000032 || cid == 27000013 || cid == 28000010 || cid == 28000018) {
                        IncomingEvent ie{};
                        ie.native_id = native_id;
                        ie.card_id = cid;
                        ie.tick = ev.tick;
                        ie.form_code = form;
                        if (ev.position) {
                            ie.x = (*ev.position)[0];
                            ie.oy = obs.own_y((*ev.position)[1]);
                            ie.has_pos = true;
                        }
                        enemy.incoming.push_back(ie);
                    }
                }
            } else if (ev.event_type == "action_position_revealed" && ev.position) {
                int px = (*ev.position)[0];
                int poy = obs.own_y((*ev.position)[1]);
                if (!native_id.empty()) {
                    for (auto& ie : enemy.incoming) {
                        if (ie.native_id == native_id) {
                            ie.x = px; ie.oy = poy; ie.has_pos = true;
                        }
                    }
                }
                if (ev.card_id && (*ev.card_id == 26000009 || *ev.card_id == 26000029 || *ev.card_id == 26000085 ||
                                    *ev.card_id == 26000033 || *ev.card_id == 26000004 || *ev.card_id == 27000007)) {
                    enemy.last_heavy_play_lane = lane_of_x(px);
                }
            } else if (ev.event_type == "card_revealed" && ev.card_id) {
                enemy.note_card(*ev.card_id);
            }
        }

        // Expire old incoming events.
        for (auto& ie : enemy.incoming) {
            int max_age = (ie.card_id == 28000010) ? 185 : 75;
            if (ie.card_id == 28000004) max_age = 72; // Note: revealed at ~55 ticks! Give reaction window after reveal!
            if (ie.card_id == 26000032) max_age = 55;
            if (ie.card_id == 27000013) max_age = 70;
            if (obs.tick - ie.tick > max_age) ie.expired = true;
        }
        enemy.incoming.erase(std::remove_if(enemy.incoming.begin(), enemy.incoming.end(),
            [](const IncomingEvent& ie) { return ie.expired; }), enemy.incoming.end());

        // Towers
        own_king = {}; own_left = {}; own_right = {};
        enemy_king = {}; enemy_left = {}; enemy_right = {};
        own_crowns = 0; enemy_crowns = 0;
        for (const auto& p : obs.players) {
            if (p.owner == obs.owner) own_crowns = p.crowns;
            else enemy_crowns = p.crowns;
        }
        for (const auto& t : obs.towers) {
            TowerState ts{};
            ts.alive = t.active.value_or(false) && t.hitpoints.value_or(0) > 0;
            ts.hp = std::max(0, t.hitpoints.value_or(0));
            ts.max_hp = std::max(1, t.max_hitpoints.value_or(4858));
            if (t.position) { ts.x = (*t.position)[0]; ts.oy = obs.own_y((*t.position)[1]); }
            ts.entity_id = t.entity_id;
            ts.kind = t.tower_kind;
            if (t.owner == obs.owner) {
                if (t.tower_kind == "king") own_king = ts;
                else if (t.tower_kind == "princess_left") own_left = ts;
                else if (t.tower_kind == "princess_right") own_right = ts;
            } else {
                if (t.tower_kind == "king") enemy_king = ts;
                else if (t.tower_kind == "princess_left") enemy_left = ts;
                else if (t.tower_kind == "princess_right") enemy_right = ts;
            }
        }
        own_king_awake = own_king.alive && (own_king.hp < own_king.max_hp || !own_left.alive || !own_right.alive);
        enemy_king_awake = enemy_king.alive && (enemy_king.hp < enemy_king.max_hp || !enemy_left.alive || !enemy_right.alive);

        lowest_own_tower_hp = 99999;
        lowest_enemy_tower_hp = 99999;
        if (own_left.alive) lowest_own_tower_hp = std::min(lowest_own_tower_hp, own_left.hp);
        if (own_right.alive) lowest_own_tower_hp = std::min(lowest_own_tower_hp, own_right.hp);
        if (own_king.alive) lowest_own_tower_hp = std::min(lowest_own_tower_hp, own_king.hp);
        if (enemy_left.alive) lowest_enemy_tower_hp = std::min(lowest_enemy_tower_hp, enemy_left.hp);
        if (enemy_right.alive) lowest_enemy_tower_hp = std::min(lowest_enemy_tower_hp, enemy_right.hp);
        if (enemy_king.alive) lowest_enemy_tower_hp = std::min(lowest_enemy_tower_hp, enemy_king.hp);

        if (enemy_left.alive && !enemy_right.alive) target_lane = 0;
        else if (!enemy_left.alive && enemy_right.alive) target_lane = 1;
        else if (enemy_left.alive && enemy_right.alive) target_lane = (enemy_left.hp <= enemy_right.hp) ? 0 : 1;
        else target_lane = (own_left.hp >= own_right.hp) ? 0 : 1;

        pending_def_lane[0] = pending_def_lane[1] = false;
        pending_def_count[0] = pending_def_count[1] = 0;
        pending_spell_near_enemy_tower[0] = pending_spell_near_enemy_tower[1] = false;
        pending_barrel_response = false;
        pending_card_count = 0;
        for (const auto& pa : obs.pending_actions) {
            if (pa.owner != obs.owner || pa.kind != "play_card") continue;
            ++pending_card_count;
            if (pa.target_grid) {
                int px = cell_cx((*pa.target_grid)[0]);
                int poy = cell_cy(obs.own_row((*pa.target_grid)[1]));
                int ln = lane_of_x(px);
                if (poy < 16500) {
                    pending_def_lane[ln] = true;
                    ++pending_def_count[ln];
                }
                if (poy > 21000 && pa.card_id && get_card_meta(*pa.card_id).is_spell) {
                    pending_spell_near_enemy_tower[ln] = true;
                }
                if (poy < 10500 && std::abs(px - lane_x(ln)) < 4000) {
                    pending_barrel_response = true;
                }
            }
        }

        // Rebuild units + predict flying GoblinBarrelSpell!
        own_units.clear();
        enemy_units.clear();
        enemy_projectiles.clear();
        lanes = {};
        has_predicted_barrel = false;

        int enemy_pumps = 0;
        double dt_s = std::max(0.0, (elapsed_ms - prev_elapsed_ms) / 1000.0);
        prev_elapsed_ms = elapsed_ms;

        for (const auto& e : obs.entities) {
            if (!e.position) continue;
            int ex = (*e.position)[0];
            int eoy = obs.own_y((*e.position)[1]);
            if (e.entity_kind == "projectile") {
                if (e.owner != obs.owner) {
                    TrackedUnit p{};
                    p.entity_id = e.entity_id;
                    p.owner = e.owner;
                    p.name = e.name;
                    p.x = ex; p.oy = eoy;
                    p.lane = lane_of_x(ex);
                    if (e.visible_aim) {
                        p.proj_target_x = (*e.visible_aim)[0];
                        p.proj_target_oy = obs.own_y((*e.visible_aim)[1]);
                    }
                    // Track GoblinBarrelSpell trajectory!
                    if (e.name.find("GoblinBarrel") != std::string::npos && eoy < 25000 && eoy > 6000) {
                        auto it = barrel_proj_prev.find(e.entity_id);
                        if (it != barrel_proj_prev.end() && obs.tick > it->second[2]) {
                            double dt = static_cast<double>(obs.tick - it->second[2]);
                            double vx = (ex - it->second[0]) / dt;
                            double vy = (eoy - it->second[1]) / dt;
                            if (vy < -50.0) { // Moving toward our side!
                                double ticks_to_tower = (OWN_PRINCESS_Y - eoy) / vy;
                                if (ticks_to_tower > 0 && ticks_to_tower <= 30) {
                                    int pred_x = std::clamp(static_cast<int>(ex + vx * ticks_to_tower), 1000, 17000);
                                    has_predicted_barrel = true;
                                    predicted_barrel_x = pred_x;
                                    predicted_barrel_oy = OWN_PRINCESS_Y;
                                    predicted_barrel_tick = obs.tick + static_cast<int>(ticks_to_tower);
                                }
                            }
                        }
                        barrel_proj_prev[e.entity_id] = {ex, eoy, obs.tick};
                    }
                    enemy_projectiles.push_back(p);
                }
                continue;
            }
            if (e.entity_kind != "character" && e.entity_kind != "building") continue;
            int hp = e.hitpoints.value_or(0);
            if (hp <= 0) continue;

            UnitInfo ui = classify_entity(e);
            if (ui.is_ignored) continue;

            TrackedUnit tu{};
            tu.entity_id = e.entity_id;
            tu.owner = e.owner;
            tu.name = e.name;
            tu.x = ex;
            tu.oy = eoy;
            tu.hp = hp;
            tu.max_hp = std::max(hp, e.max_hitpoints.value_or(hp));
            tu.shield = std::max(0, e.shield.value_or(0));
            tu.eff_hp = tu.hp + tu.shield;
            tu.info = ui;
            tu.is_building = (e.entity_kind == "building") || ui.is_building;
            if (e.deployment_runtime && !e.deployment_runtime->complete.value_or(true)) {
                tu.deploy_ms = std::max(0, e.deployment_runtime->remaining_native_ms.value_or(0));
            }
            tu.lane = lane_of_x(ex);

            if (e.owner != obs.owner) {
                if (tu.info.is_pump) ++enemy_pumps;
                auto it = enemy.last_pos.find(e.entity_id);
                auto itt = enemy.last_pos_tick.find(e.entity_id);
                if (it != enemy.last_pos.end() && itt != enemy.last_pos_tick.end() && obs.tick > itt->second) {
                    double dt = (obs.tick - itt->second) * 0.05;
                    if (dt > 0.01 && dt < 1.5) {
                        tu.est_vx = static_cast<int>((ex - it->second[0]) / dt);
                        tu.est_vy = static_cast<int>((eoy - it->second[1]) / dt);
                        tu.has_velocity = true;
                    }
                }
                enemy.last_pos[e.entity_id] = {ex, eoy};
                enemy.last_pos_tick[e.entity_id] = obs.tick;

                // Subtract expected damage from OUR in-flight spells!
                for (const auto& rp : own_recent) {
                    if (recent_spell_covers_unit(rp, tu)) {
                        int d = rp.burst_dmg;
                        if (rp.card_id == 28000014 && tu.info.is_building) d = 1150;
                        if (rp.card_id == 28000009) d = 260; // Poison ticks steadily
                        tu.pending_spell_dmg += d;
                    }
                }
                enemy_units.push_back(tu);
            } else {
                own_units.push_back(tu);
            }
        }
        if (enemy_pumps > 0 && dt_s > 0.0) {
            enemy.est_elixir = std::min(10.0, enemy.est_elixir + enemy_pumps * 0.095 * dt_s);
        }

        if (obs.tick % 100 == 0) {
            if (enemy.last_pos.size() > 128) {
                for (auto it = enemy.last_pos_tick.begin(); it != enemy.last_pos_tick.end();) {
                    if (obs.tick - it->second > 80) {
                        enemy.last_pos.erase(it->first);
                        it = enemy.last_pos_tick.erase(it);
                    } else ++it;
                }
            }
            if (barrel_proj_prev.size() > 16) {
                for (auto it = barrel_proj_prev.begin(); it != barrel_proj_prev.end();) {
                    if (obs.tick - it->second[2] > 60) it = barrel_proj_prev.erase(it);
                    else ++it;
                }
            }
        }

        compute_lane_stats(obs.tick);
    }

    void compute_lane_stats(int tick) {
        for (const auto& eu : enemy_units) {
            const int ln = eu.lane;
            auto& ls = lanes[ln];
            // Effective HP after our already-cast in-flight spells!
            const int rem_hp = std::max(0, eu.eff_hp - eu.pending_spell_dmg);
            ls.enemy_total_hp += eu.eff_hp;
            ls.enemy_eff_hp_after_spells += rem_hp;

            if (eu.info.is_building) {
                ls.has_enemy_building = true;
                if (eu.info.is_siege && eu.oy <= 22000 && eu.oy >= 14000) {
                    ls.has_enemy_siege = true;
                    ls.enemy_threat_hp += rem_hp * 1.1;
                    ls.enemy_active_threat_hp += rem_hp * 1.1;
                    ls.enemy_threat_dps += (rem_hp > 0 ? eu.info.dps * 1.2 : 0.0);
                    if (rem_hp > 200) ls.unopposed_tower_dmg += 1450.0;
                }
                if (eu.info.is_wincon && eu.oy < 15000 && rem_hp > 0) {
                    ls.enemy_threat_hp += rem_hp;
                    ls.enemy_active_threat_hp += rem_hp;
                    ls.enemy_threat_dps += eu.info.dps;
                    ls.unopposed_tower_dmg += 950.0;
                    ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(eu.oy));
                }
                continue;
            }
            if (rem_hp <= 0) continue; // Doomed by our in-flight spell!
            if (eu.oy > 21500 && !eu.info.is_wincon) {
                if (eu.oy <= 26500 && !eu.info.is_building) {
                    ls.enemy_push_elixir += eu.info.elixir_value_est * (static_cast<double>(rem_hp) / std::max(1, eu.eff_hp));
                }
                continue;
            }
            if (eu.oy > 16500 && !eu.info.is_building) {
                ls.enemy_push_elixir += eu.info.elixir_value_est * (static_cast<double>(rem_hp) / std::max(1, eu.eff_hp));
            }

            const double hp_frac = static_cast<double>(rem_hp) / std::max(1, eu.eff_hp);
            const double proximity = std::clamp((22000.0 - eu.oy) / 14000.0, 0.0, 1.35);
            const double weight = (eu.oy <= 16500) ? 1.0 : std::clamp((22000.0 - eu.oy) / 5500.0, 0.15, 0.85);
            ls.enemy_threat_hp += rem_hp * weight;
            if (eu.oy <= 16500 || (eu.oy <= 18500 && eu.info.move_speed >= 90)) {
                ls.enemy_active_threat_hp += rem_hp * weight;
            }
            ls.enemy_threat_dps += eu.info.dps * hp_frac * weight;
            if (eu.info.flying) ls.enemy_air_hp += rem_hp * weight;
            else ls.enemy_ground_hp += rem_hp * weight;
            if (eu.info.is_swarm_member) ls.enemy_swarm_count += weight;
            if (eu.info.buildings_only) ls.enemy_building_targeter_hp += rem_hp * weight;
            if (eu.info.splash) ls.enemy_splash_count += weight;
            if (eu.info.is_backline_dps) {
                ls.enemy_backline_count += weight;
                ls.enemy_ranged_hp += rem_hp * weight;
            }
            if (eu.oy <= 16500) {
                ls.enemy_elixir_on_own_side += eu.info.elixir_value_est * hp_frac;
                ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(eu.oy));
            }
            if (eu.info.is_egiant && eu.oy <= 19500) ls.has_enemy_egiant = true;
            if (eu.info.is_sparky && eu.oy <= 20000) ls.has_enemy_sparky = true;
            if (eu.info.flying && eu.info.is_wincon && eu.oy <= 21500) ls.has_enemy_air_wincon = true;
            if (eu.info.is_charge && eu.oy <= 19500) ls.has_enemy_charge = true;
            if (eu.info.is_death_bomb && eu.oy <= 17000) ls.has_enemy_death_bomb = true;
            if (eu.info.is_monk && eu.oy <= 21000) ls.has_enemy_monk = true;
            if (eu.name == "SkeletonBalloon" || eu.name == "SkeletonBalloon_EV1") ls.has_enemy_swarm_wincon = true;

            double eff_tower_dps = own_tower(ln).alive ? PRINCESS_DPS : KING_DPS;
            if (eu.oy < 13000 && own_king_awake) eff_tower_dps += 60.0;
            double speed_ups = std::max(30.0, eu.info.move_speed * 20.0);
            double dist_to_tower = std::max(0.0, dist2d(eu.x, eu.oy, own_target_x(ln), own_target_oy(ln)) - std::max(800, eu.info.range));
            double walk_s = dist_to_tower / speed_ups;
            double hp_at_tower = rem_hp - eff_tower_dps * (walk_s * 0.65);
            if (eu.info.is_wincon && hp_at_tower < rem_hp * 0.35 && eu.oy < 16500) {
                hp_at_tower = std::max(hp_at_tower, rem_hp * 0.2);
            }
            if (hp_at_tower > 0) {
                double time_hitting = hp_at_tower / eff_tower_dps;
                double dmg = time_hitting * eu.info.dps;
                if (eu.info.is_death_bomb && eu.oy < 12000) dmg += 900.0;
                if (eu.info.is_wincon) dmg *= 1.3;
                if (eu.info.is_spirit) dmg = eu.info.burst * 0.65;
                ls.unopposed_tower_dmg += dmg * (0.5 + 0.5 * proximity);
            }
        }

        // Factor in tracked incoming hidden events (only if NOT already answered!).
        for (const auto& ie : enemy.incoming) {
            if (!ie.has_pos || ie.answered) continue;
            int ln = lane_of_x(ie.x);
            if (ie.card_id == 28000004 && barrel_recently_answered(ln, tick)) continue;
            auto& ls = lanes[ln];
            if (ie.card_id == 28000004 && ie.oy < 12000) {
                ls.unopposed_tower_dmg += 950.0;
                ls.enemy_threat_hp += 969;
                ls.enemy_active_threat_hp += 969;
                ls.enemy_threat_dps += 540;
                ls.enemy_swarm_count += 3;
                ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(ie.oy));
            } else if (ie.card_id == 26000032 && ie.oy < 13000) {
                ls.unopposed_tower_dmg += 620.0;
                ls.enemy_threat_hp += 1934;
                ls.enemy_active_threat_hp += 1934;
                ls.enemy_threat_dps += 238;
                ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(ie.oy));
            } else if (ie.card_id == 27000013 && ie.oy < 13000) {
                ls.unopposed_tower_dmg += 1050.0;
                ls.enemy_threat_hp += 2098;
                ls.enemy_active_threat_hp += 2098;
                ls.enemy_threat_dps += 420;
                ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(ie.oy));
            } else if (ie.card_id == 28000010 && ie.oy < 13000) {
                ls.unopposed_tower_dmg += 1300.0;
                ls.enemy_threat_hp += 1400;
                ls.enemy_active_threat_hp += 1400;
                ls.enemy_threat_dps += 450;
                ls.enemy_swarm_count += 6;
                ls.nearest_enemy_oy = std::min(ls.nearest_enemy_oy, static_cast<double>(ie.oy));
            }
        }

        // Credit recently committed plays in own_recent (covers deploy delay!).
        for (const auto& rp : own_recent) {
            if (rp.def_power_est > 0.0 && rp.oy < 16500 && !rp.is_spell) {
                lanes[rp.lane].recent_def_power += rp.def_power_est;
                lanes[rp.lane].recent_def_elixir += rp.elixir_cost;
                ++lanes[rp.lane].recent_def_count;
            }
        }

        // Own existing defenders & push units.
        for (const auto& ou : own_units) {
            const int ln = ou.lane;
            auto& ls = lanes[ln];
            if (ou.info.is_building && !ou.info.is_pump && ou.oy < 16500) {
                ls.has_own_building = true;
                if (ou.info.is_siege) ls.has_own_siege = true;
                ls.own_def_hp += ou.eff_hp;
                ls.own_def_dps += ou.info.dps;
                if (ou.info.targets_air) ls.own_anti_air_dps += ou.info.dps;
                if (std::abs(ou.x - KING_X) <= 2800 && ou.oy >= 7000 && ou.oy <= 14500) {
                    auto& other = lanes[1 - ln];
                    other.own_def_hp += ou.eff_hp * 0.65;
                    other.own_def_dps += ou.info.dps * 0.65;
                    if (ou.info.targets_air) other.own_anti_air_dps += ou.info.dps * 0.65;
                }
                continue;
            }
            if (ou.oy < 15500) {
                ls.own_def_hp += ou.eff_hp;
                ls.own_def_dps += ou.info.dps;
                if (ou.info.targets_air) ls.own_anti_air_dps += ou.info.dps;
                if (ou.oy >= 8500 && !ou.info.is_building) {
                    ls.own_push_hp += ou.eff_hp * 0.6;
                    ls.own_push_dps += ou.info.dps * 0.6;
                    if (ou.info.is_tank) ls.own_tank_hp += ou.eff_hp;
                }
            } else {
                ls.own_push_hp += ou.eff_hp;
                ls.own_push_dps += ou.info.dps;
                if (ou.info.is_tank) ls.own_tank_hp += ou.eff_hp;
                if (ou.info.flying) ls.own_air_dps += ou.info.dps;
                if (ou.info.targets_air) ls.own_anti_air_dps += ou.info.dps;
                ls.own_elixir_in_lane += ou.info.elixir_value_est;
            }
        }

        for (int ln = 0; ln < 2; ++ln) {
            auto& ls = lanes[ln];
            double def_power = ls.own_def_dps * 3.5 + ls.own_def_hp * 0.25;
            if (ls.has_own_building) def_power += 450.0;
            // Take max(entity_power, recent_commit_power) rather than blindly double-counting once deployed, plus a small synergy buffer.
            double combined_def = std::max(def_power, ls.recent_def_power * 0.9);
            if (ls.enemy_air_hp > 200 && ls.own_anti_air_dps < 90) {
                combined_def *= 0.28;
            }
            ls.covered_tower_dmg = std::min(ls.unopposed_tower_dmg, combined_def * 0.92);
            ls.remaining_threat = std::max(0.0, ls.unopposed_tower_dmg - ls.covered_tower_dmg);
            if (pending_def_lane[ln]) {
                ls.remaining_threat *= (pending_def_count[ln] >= 2 ? 0.35 : 0.60);
            }
        }
    }

    int own_tower_hp_sum() const { return own_left.hp + own_right.hp + own_king.hp; }
    int enemy_tower_hp_sum() const { return enemy_left.hp + enemy_right.hp + enemy_king.hp; }
};

}  // namespace bot
