#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace cr;

constexpr float INF_TIME = 1e9f;
constexpr float TOWER_DPS = 216.25f;  // level-16 princess tower
constexpr float K_DEF = 650.0f;       // tower-damage value of one elixir, defence
constexpr float K_OFF = 600.0f;       // tower-damage value of one elixir, offence
constexpr float TOWER_KILL_BONUS = 4000.0f;
constexpr float TOWER_SAVE_BONUS = 2600.0f;
constexpr float DAMAGE_CAP = 7000.0f;

// ---------------------------------------------------------------- card data

struct CardInfo {
    bool ok = false;
    Id id = 0;
    cards::Kind kind = cards::Kind::troop;
    float cost = 0.0f;
    float hp = 0.0f;
    float dps = 0.0f;
    float range = 1000.0f;
    float speed = 0.0f;
    float radius = 0.0f;
    float damage = 0.0f;
    int count = 1;
    int crown_damage = 0;
    bool air = false;
    bool targets_air = false;
    bool targets_ground = false;
    bool buildings_only = false;
    bool splash = false;
    bool has_damage = false;
    bool kamikaze = false;
};

struct RawStats {
    float dps = 150.0f;
    float range = 1000.0f;
    float speed = 1000.0f;
    bool air = false;
    bool targets_air = true;
    bool targets_ground = true;
    bool buildings_only = false;
    bool splash = false;
};

struct EnemyInfo {
    Id id = 0;
    float x = 0.0f;
    float y = 0.0f;  // own-relative y
    float hp = 0.0f; // current hp + shield
    float dps = 0.0f;
    float range = 1000.0f;
    float speed = 0.0f;
    float dist_tower = 0.0f;
    float nearest_tower_hp = 0.0f;
    float arrival = 121.0f;
    float tower_start = 121.0f;
    bool air = false;
    bool is_building = false;
    bool targets_air = true;
    bool targets_ground = true;
    bool buildings_only = false;
    bool splash = false;
    bool deploying = false;
};

struct OwnInfo {
    Id id = 0;
    float x = 0.0f;
    float y = 0.0f;  // own-relative y
    float hp = 0.0f;
    float dps = 0.0f;
    float range = 1000.0f;
    bool air = false;
    bool targets_air = true;
    bool targets_ground = true;
    bool splash = false;
};

struct TowerInfo {
    Id id = 0;
    int owner = 0;
    float x = 0.0f;
    float y = 0.0f;  // own-relative y
    float hp = 0.0f;
    float max_hp = 0.0f;
    bool king = false;
    bool alive = false;
};

int g_seat = 0;
int g_lane = 0;
int g_last_play_tick = -1000;
float g_opp_elixir = 6.0f;
float g_last_elapsed_ms = -1.0f;

// ---------------------------------------------------------------- utilities

inline float dyn(float ax, float ay, float bx, float by) {
    const float dx = ax - bx;
    const float dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

std::string lower_string(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

RawStats raw_stats_from(const cards::Stats& s) {
    RawStats r;
    const float dmg = s.ranked_damage ? static_cast<float>(*s.ranked_damage) : 0.0f;
    const float hs = s.hit_speed_ms ? static_cast<float>(std::max(100, *s.hit_speed_ms)) : 1000.0f;
    r.dps = dmg * 1000.0f / hs;
    r.range = s.range ? static_cast<float>(*s.range) : 1000.0f;
    r.speed = s.move_speed ? static_cast<float>(*s.move_speed) * (1000.0f / 60.0f) : 0.0f;
    r.air = s.flying.value_or(false) || cards::airborne(s.unit);
    r.targets_air = s.targets_air.value_or(true);
    r.targets_ground = s.targets_ground.value_or(true);
    r.buildings_only = s.buildings_only.value_or(false);
    r.splash = s.splash.value_or(false);
    return r;
}

RawStats raw_stats_fallback(const std::string& name) {
    const std::string n = lower_string(name);
    auto has = [&](std::string_view sub) { return n.find(sub) != std::string::npos; };
    RawStats r;
    if (has("skeleton")) {
        r.dps = 130.0f * 1000.0f / 1100.0f; r.range = 500.0f; r.speed = 1500.0f;
    } else if (has("bat")) {
        r.dps = 130.0f * 1000.0f / 1200.0f; r.range = 1200.0f; r.speed = 2000.0f; r.air = true;
    } else if (has("minion")) {
        r.dps = 171.0f * 1000.0f / 1200.0f; r.range = 2500.0f; r.speed = 1500.0f; r.air = true;
    } else if (has("spear")) {
        r.dps = 130.0f * 1000.0f / 1600.0f; r.range = 5000.0f; r.speed = 2000.0f;
    } else if (has("goblin")) {
        r.dps = 200.0f * 1000.0f / 1100.0f; r.range = 500.0f; r.speed = 2000.0f;
    } else if (has("barbarian")) {
        r.dps = 306.0f * 1000.0f / 1400.0f; r.range = 700.0f; r.speed = 1000.0f;
    } else if (has("recruit")) {
        r.dps = 212.0f * 1000.0f / 1300.0f; r.range = 1600.0f; r.speed = 1000.0f;
    } else if (has("royalhog")) {
        r.dps = 118.0f * 1000.0f / 1200.0f; r.range = 750.0f; r.speed = 2000.0f; r.buildings_only = true;
    } else if (has("wallbreaker")) {
        r.dps = 482.0f * 1000.0f / 1200.0f; r.range = 500.0f; r.speed = 2000.0f; r.buildings_only = true; r.splash = true;
    } else if (has("lava")) {
        r.dps = 114.0f * 1000.0f / 1500.0f; r.range = 3500.0f; r.speed = 1000.0f; r.air = true;
    } else if (has("phoenix")) {
        r.dps = 347.0f * 1000.0f / 1000.0f; r.range = 1600.0f; r.speed = 1000.0f; r.air = true;
    } else if (has("elixir")) {
        r.dps = 404.0f * 1000.0f / 1100.0f; r.range = 800.0f; r.speed = 750.0f;
    } else if (has("golemite")) {
        r.dps = 150.0f; r.range = 800.0f; r.speed = 750.0f;
    } else if (has("guard")) {
        r.dps = 130.0f; r.range = 800.0f; r.speed = 1000.0f;
    } else if (has("spirit")) {
        r.dps = 343.0f * 1000.0f / 300.0f; r.range = 2500.0f; r.speed = 2000.0f; r.splash = true;
    }
    return r;
}

CardInfo card_info(const Observation& obs, int slot) {
    CardInfo c;
    if (slot < 0 || slot >= hand_size) return c;
    const auto& pl = obs.placements[slot];
    Id id = 0;
    if (pl) {
        if (pl->effective_card_id) id = *pl->effective_card_id;
        else if (pl->visible_card_id) id = *pl->visible_card_id;
    }
    if (id == 0) {
        const auto& hand = obs.own_player().hand;
        if (slot < static_cast<int>(hand.size())) id = hand[slot];
    }
    const auto* card = cards::find(id);
    if (!card) return c;
    c.ok = true;
    c.id = id;
    c.kind = card->kind;
    c.cost = (pl && pl->effective_cost) ? static_cast<float>(*pl->effective_cost) : static_cast<float>(card->base_cost);
    c.crown_damage = card->ranked_crown_damage;
    const int form = (pl && pl->form_code) ? *pl->form_code : 0;
    const auto* st = cards::find_stats(id, form);
    if (!st) st = &card->stats;
    c.count = std::max(1, st->count.value_or(1));
    const float hp = st->ranked_hitpoints ? static_cast<float>(*st->ranked_hitpoints) : 0.0f;
    const float dmg = st->ranked_damage ? static_cast<float>(*st->ranked_damage) : 0.0f;
    const float hs = st->hit_speed_ms ? static_cast<float>(std::max(100, *st->hit_speed_ms)) : 1000.0f;
    c.hp = hp * static_cast<float>(c.count);
    c.damage = dmg;
    c.dps = dmg * 1000.0f / hs * static_cast<float>(c.count);
    c.kamikaze = (id == 26000030 || id == 26000031 || id == 26000084 || id == 28000016);
    c.range = st->range ? static_cast<float>(*st->range) : 1000.0f;
    if (st->move_speed) c.speed = static_cast<float>(*st->move_speed) * (1000.0f / 60.0f);
    c.radius = st->spell_radius ? static_cast<float>(*st->spell_radius) : 0.0f;
    c.air = st->flying.value_or(false) || cards::airborne(st->unit);
    c.targets_air = st->targets_air.value_or(false);
    c.targets_ground = st->targets_ground.value_or(false);
    c.buildings_only = st->buildings_only.value_or(false);
    c.splash = st->splash.value_or(false);
    c.has_damage = c.dps > 0.5f;
    if (c.kind == cards::Kind::spell && c.has_damage) c.has_damage = true;
    return c;
}

std::vector<TowerInfo> collect_towers(const Observation& obs, int owner) {
    std::vector<TowerInfo> out;
    for (const auto& t : obs.towers) {
        if (t.owner != owner) continue;
        TowerInfo info;
        info.id = t.entity_id;
        info.owner = t.owner;
        if (t.position) {
            info.x = static_cast<float>((*t.position)[0]);
            info.y = static_cast<float>(obs.own_y((*t.position)[1]));
        }
        info.hp = t.hitpoints ? static_cast<float>(*t.hitpoints) : 0.0f;
        info.max_hp = t.max_hitpoints ? static_cast<float>(*t.max_hitpoints) : info.hp;
        info.king = (t.tower_kind == "king");
        info.alive = t.active.value_or(true) && info.hp > 0.0f;
        out.push_back(info);
    }
    return out;
}

std::vector<EnemyInfo> collect_enemies(const Observation& obs, const std::vector<TowerInfo>& own_towers) {
    std::vector<EnemyInfo> out;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner) continue;
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (!e.position) continue;
        if (e.hitpoints && *e.hitpoints <= 0) continue;
        EnemyInfo info;
        info.id = e.entity_id;
        info.x = static_cast<float>((*e.position)[0]);
        info.y = static_cast<float>(obs.own_y((*e.position)[1]));
        info.hp = static_cast<float>(e.hitpoints.value_or(0)) + static_cast<float>(e.shield.value_or(0));
        const cards::Stats* st = cards::find_by_unit(e.name);
        RawStats raw = st ? raw_stats_from(*st) : raw_stats_fallback(e.name);
        info.dps = raw.dps;
        info.range = raw.range;
        info.speed = raw.speed;
        info.air = raw.air || cards::airborne(e.name);
        info.is_building = (e.entity_kind == "building");
        info.targets_air = raw.targets_air;
        info.targets_ground = raw.targets_ground;
        info.buildings_only = raw.buildings_only;
        info.splash = raw.splash;
        if (e.deployment_runtime && e.deployment_runtime->remaining_native_ms &&
            *e.deployment_runtime->remaining_native_ms > 0) {
            info.deploying = true;
            info.dps *= 0.7f;
        }
        float best = INF_TIME;
        float best_hp = 0.0f;
        for (const auto& t : own_towers) {
            if (!t.alive) continue;
            const float d = dyn(info.x, info.y, t.x, t.y);
            if (d < best) { best = d; best_hp = t.hp; }
        }
        info.dist_tower = (best >= INF_TIME) ? 30000.0f : best;
        info.nearest_tower_hp = best_hp;
        if (info.speed < 50.0f) {
            info.arrival = (info.dist_tower <= info.range + 200.0f) ? 0.0f : 121.0f;
        } else {
            const float eff = std::min(info.range, 7600.0f);
            info.arrival = std::max(0.0f, info.dist_tower - eff) / info.speed;
        }
        if (info.dist_tower <= 7500.0f) info.tower_start = 0.0f;
        else if (info.range > 7600.0f) info.tower_start = 121.0f;
        else if (info.speed >= 50.0f) info.tower_start = (info.dist_tower - 7500.0f) / info.speed;
        else info.tower_start = 121.0f;
        out.push_back(info);
    }
    return out;
}

std::vector<OwnInfo> collect_own_units(const Observation& obs) {
    std::vector<OwnInfo> out;
    for (const auto& e : obs.entities) {
        if (e.owner != obs.owner) continue;
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (!e.position) continue;
        if (e.hitpoints && *e.hitpoints <= 0) continue;
        OwnInfo info;
        info.id = e.entity_id;
        info.x = static_cast<float>((*e.position)[0]);
        info.y = static_cast<float>(obs.own_y((*e.position)[1]));
        info.hp = static_cast<float>(e.hitpoints.value_or(0));
        const cards::Stats* st = cards::find_by_unit(e.name);
        RawStats raw = st ? raw_stats_from(*st) : raw_stats_fallback(e.name);
        info.dps = raw.dps;
        const std::string lower_name = lower_string(e.name);
        if (lower_name.find("spirit") != std::string::npos) info.dps = 0.0f;
        info.range = raw.range;
        info.air = raw.air;
        info.targets_air = raw.targets_air;
        info.targets_ground = raw.targets_ground;
        info.splash = raw.splash;
        out.push_back(info);
    }
    return out;
}

// Time until a pooled enemy group of `hp` is destroyed. Damage sources:
// a tower starting at tower_start (DPS tower_dps) and our card dealing card_dps
// during [card_start, card_end). Returns a large value if it never dies.
float kill_time(float hp, float tower_dps, float tower_start,
                float card_dps, float card_start, float card_end) {
    if (hp <= 0.0f) return 0.0f;
    float t = 0.0f;
    float rem = hp;
    for (int guard = 0; guard < 64 && rem > 0.05f && t < 119.0f; ++guard) {
        const bool tower_on = t >= tower_start - 1e-4f;
        const bool card_on = t >= card_start - 1e-4f && t < card_end - 1e-4f;
        const float rate = (tower_on ? tower_dps : 0.0f) + (card_on ? card_dps : 0.0f);
        float next = 120.0f;
        if (!tower_on) next = std::min(next, tower_start);
        if (t < card_start) next = std::min(next, card_start);
        else if (t < card_end) next = std::min(next, card_end);
        if (next < t + 1e-4f) next = t + 1e-4f;
        if (rate <= 1e-5f) {
            t = next;
            continue;
        }
        const float dur = std::min(next, 120.0f) - t;
        if (dur <= 0.0f) { t += 1e-4f; continue; }
        const float need = rem / rate;
        if (need <= dur + 1e-5f) return t + need;
        rem -= rate * dur;
        t += dur;
    }
    return 121.0f;
}

bool can_target(const EnemyInfo& e, const CardInfo& c) {
    if (c.buildings_only) {
        if (!e.is_building) return false;
    }
    if (e.air) return c.targets_air;
    return c.targets_ground;
}

bool enemy_can_hit_card(const EnemyInfo& e, const CardInfo& c) {
    if (e.buildings_only && c.kind != cards::Kind::building) return false;
    if (c.kind == cards::Kind::building) return e.targets_ground || e.targets_air;
    if (c.air) return e.targets_air;
    return e.targets_ground;
}

// ---------------------------------------------------------------- spell values

float spell_unit_damage(const CardInfo& c) {
    switch (c.id) {
        case 28000000: return 1100.0f;      // Fireball
        case 28000001: return 196.0f;       // Arrows
        case 28000003: return 2372.0f;      // Rocket
        case 28000005: return 237.0f;       // Freeze
        case 28000007: return 1689.0f;      // Lightning (top 3)
        case 28000008: return 306.0f;       // Zap
        case 28000009: return 950.0f;       // Poison, effective over duration
        case 28000011: return 429.0f;       // Log
        case 28000012: return 133.0f;       // Tornado
        case 28000014: return 390.0f;       // Earthquake
        case 28000015: return 343.0f;       // Barbarian Barrel
        case 28000017: return 286.0f;       // Snowball
        case 28000018: return 613.0f;       // Royal Delivery
        default: return 0.0f;
    }
}

// Value of casting a damaging spell at (px,py) in own-relative coordinates.
// Value is expressed as own-tower damage prevented (plus optional enemy tower damage).
float spell_value(const CardInfo& c, float px, float py,
                  const std::vector<EnemyInfo>& enemies,
                  const std::vector<TowerInfo>& enemy_towers,
                  float tower_chip_weight) {
    if (c.kind != cards::Kind::spell) return 0.0f;
    if (c.id == 28000002 || c.id == 28000004 || c.id == 28000010) return 0.0f; // Rage/Barrel/Graveyard
    const float radius = c.radius > 1.0f ? c.radius : 2000.0f;
    const float base_dmg = spell_unit_damage(c);
    const bool lightning = (c.id == 28000007);
    const bool ground_only = (c.id == 28000011 || c.id == 28000014 || c.id == 28000015);
    const bool no_buildings = (c.id == 28000018);
    std::vector<int> inside;
    for (int i = 0; i < static_cast<int>(enemies.size()); ++i) {
        const EnemyInfo& e = enemies[i];
        if (e.hp <= 0.0f) continue;
        if (dyn(px, py, e.x, e.y) > radius) continue;
        if (ground_only && e.air) continue;
        if (no_buildings && e.is_building) continue;
        inside.push_back(i);
    }
    // damage per target
    std::vector<float> dmg(inside.size(), base_dmg);
    if (lightning) {
        std::vector<int> order(inside.size());
        for (int i = 0; i < static_cast<int>(inside.size()); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return enemies[inside[a]].hp > enemies[inside[b]].hp;
        });
        for (int k = 0; k < static_cast<int>(order.size()); ++k) dmg[order[k]] = (k < 3) ? 1689.0f : 0.0f;
    }
    float total_hp = 0.0f;
    float total_dps = 0.0f;
    float new_hp = 0.0f;
    float new_dps = 0.0f;
    float arrival = 121.0f;
    float tower_start = 121.0f;
    float tower_hp = INF_TIME;
    float freeze_bonus = 0.0f;
    for (int k = 0; k < static_cast<int>(inside.size()); ++k) {
        const EnemyInfo& e = enemies[inside[k]];
        if (e.dps <= 0.5f) continue;
        total_hp += e.hp;
        total_dps += e.dps;
        const float remaining = std::max(0.0f, e.hp - dmg[k]);
        new_hp += remaining;
        if (remaining > 0.5f) new_dps += e.dps;
        arrival = std::min(arrival, e.arrival);
        tower_start = std::min(tower_start, e.tower_start);
        tower_hp = std::min(tower_hp, e.nearest_tower_hp);
    }
    float prevented = 0.0f;
    if (total_hp > 0.0f && total_dps > 0.0f) {
        const float t_no = kill_time(total_hp, TOWER_DPS, tower_start, 0.0f, 0.0f, 0.0f);
        const float t_with = kill_time(new_hp, TOWER_DPS, tower_start, 0.0f, 0.0f, 0.0f);
        const float dmg_no = std::min(DAMAGE_CAP, total_dps * std::max(0.0f, std::min(t_no, 120.0f) - arrival));
        const float dmg_with = std::min(DAMAGE_CAP, new_dps * std::max(0.0f, std::min(t_with, 120.0f) - arrival));
        prevented = std::max(0.0f, dmg_no - dmg_with);
        if (tower_hp < INF_TIME * 0.5f && dmg_no >= tower_hp && dmg_with < tower_hp) prevented += TOWER_SAVE_BONUS;
        if (c.id == 28000005) {
            freeze_bonus = std::min(2500.0f, 0.5f * total_dps * 3.0f);
        }
    }
    float tower_chip = 0.0f;
    float bonus = 0.0f;
    if (c.crown_damage > 0) {
        for (const auto& t : enemy_towers) {
            if (!t.alive) continue;
            if (dyn(px, py, t.x, t.y) > radius) continue;
            tower_chip += static_cast<float>(c.crown_damage);
            if (static_cast<float>(c.crown_damage) >= t.hp) bonus += TOWER_KILL_BONUS;
        }
    }
    return prevented + freeze_bonus + tower_chip * tower_chip_weight + bonus;
}

// Value of a one-shot spirit (Ice/Fire/Electro/Heal) placed at (px,py).
float burst_value(const CardInfo& c, float px, float py,
                  const std::vector<EnemyInfo>& enemies) {
    if (!c.kamikaze) return 0.0f;
    const float radius = 2200.0f;
    float total_hp = 0.0f, total_dps = 0.0f, new_hp = 0.0f, new_dps = 0.0f;
    float arrival = 121.0f, tower_start = 121.0f, tower_hp = INF_TIME;
    for (const auto& e : enemies) {
        if (e.hp <= 0.0f || e.dps <= 0.5f) continue;
        if (dyn(px, py, e.x, e.y) > radius) continue;
        if (e.air ? !c.targets_air : !c.targets_ground) continue;
        total_hp += e.hp;
        total_dps += e.dps;
        const float remaining = std::max(0.0f, e.hp - c.damage);
        new_hp += remaining;
        if (remaining > 0.5f) new_dps += e.dps;
        arrival = std::min(arrival, e.arrival);
        tower_start = std::min(tower_start, e.tower_start);
        tower_hp = std::min(tower_hp, e.nearest_tower_hp);
    }
    if (total_hp <= 0.0f || total_dps <= 0.0f) return -INF_TIME;
    const float t_no = kill_time(total_hp, TOWER_DPS, tower_start, 0.0f, 0.0f, 0.0f);
    const float t_with = kill_time(new_hp, TOWER_DPS, tower_start, 0.0f, 0.0f, 0.0f);
    const float dmg_no = std::min(DAMAGE_CAP, total_dps * std::max(0.0f, std::min(t_no, 120.0f) - arrival));
    const float dmg_with = std::min(DAMAGE_CAP, new_dps * std::max(0.0f, std::min(t_with, 120.0f) - arrival));
    float prevented = std::max(0.0f, dmg_no - dmg_with);
    if (tower_hp < INF_TIME * 0.5f && dmg_no >= tower_hp && dmg_with < tower_hp) prevented += TOWER_SAVE_BONUS;
    return prevented;
}

// ---------------------------------------------------------------- defence scoring

struct DefEval {
    float score = -INF_TIME;
    int slot = 0;
    int col = 0;
    int row = 0;
    bool valid = false;
};

float defense_troop_score(const CardInfo& c, float px, float py,
                          const std::vector<EnemyInfo>& enemies,
                          const std::vector<OwnInfo>& own_units,
                          const std::vector<TowerInfo>& own_towers,
                          bool& saved_tower) {
    saved_tower = false;
    if (!c.has_damage) return 0.0f;
    const float influence = 9500.0f;
    float min_dist = INF_TIME;
    float total_hp = 0.0f;
    float total_dps = 0.0f;
    float arrival = 121.0f;
    float tower_start = 121.0f;
    float tower_hp = INF_TIME;
    float enemy_dps_on_card = 0.0f;
    bool enemy_splash = false;
    int target_count = 0;
    float target_x_sum = 0.0f;
    float arrival_nonbuilding = 121.0f;
    bool has_buildings_only_target = false;
    bool high_hp_target = false;
    for (const auto& e : enemies) {
        if (e.hp <= 0.0f) continue;
        const float d = dyn(px, py, e.x, e.y);
        if (d > influence) continue;
        if (can_target(e, c)) {
            ++target_count;
            total_hp += e.hp;
            total_dps += e.dps;
            if (e.hp > 1800.0f) high_hp_target = true;
            target_x_sum += e.x * e.hp;
            min_dist = std::min(min_dist, d);
            arrival = std::min(arrival, e.arrival);
            if (e.buildings_only) has_buildings_only_target = true;
            else arrival_nonbuilding = std::min(arrival_nonbuilding, e.arrival);
            tower_start = std::min(tower_start, e.tower_start);
            tower_hp = std::min(tower_hp, e.nearest_tower_hp);
            if (e.splash) enemy_splash = true;
        }
        if (enemy_can_hit_card(e, c)) enemy_dps_on_card += e.dps;
    }
    if (target_count == 0 || total_hp <= 0.0f || total_dps <= 0.0f) return -INF_TIME;
    // splash clustering
    float card_dps = c.dps;
    if (c.splash) {
        float cluster = 0.0f;
        int counted = 0;
        for (const auto& e : enemies) {
            if (e.hp <= 0.0f || !can_target(e, c)) continue;
            if (dyn(px, py, e.x, e.y) > influence) continue;
            int near = 0;
            for (const auto& o : enemies) {
                if (o.hp <= 0.0f || !can_target(o, c)) continue;
                if (dyn(e.x, e.y, o.x, o.y) <= 2600.0f) ++near;
            }
            cluster += static_cast<float>(near);
            ++counted;
        }
        if (counted > 0) card_dps *= clampf(cluster / static_cast<float>(counted), 1.0f, 3.5f);
    }
    if ((c.id == 26000037 || c.id == 27000003) && high_hp_target) card_dps *= 3.0f;
    float card_hp = c.hp;
    if (enemy_splash) card_hp *= 0.7f;
    float speed = c.speed;
    float travel = 0.0f;
    if (c.kind != cards::Kind::building && speed > 1.0f) {
        travel = std::max(0.0f, min_dist - c.range) / std::max(speed, 300.0f);
    }
    const float t_engage = 0.75f + travel;
    const float survive = (enemy_dps_on_card > 0.1f) ? (card_hp / enemy_dps_on_card) : 120.0f;
    const float t_end = t_engage + survive;
    float friend_dps = 0.0f;
    for (const auto& f : own_units) {
        if (f.dps <= 0.5f) continue;
        if (dyn(f.x, f.y, px, py) > 7000.0f) continue;
        bool hits_group = false;
        for (const auto& e : enemies) {
            if (e.hp <= 0.0f || e.dps <= 0.5f) continue;
            if (dyn(px, py, e.x, e.y) > influence) continue;
            if (!can_target(e, c)) continue;
            if (e.air ? f.targets_air : f.targets_ground) { hits_group = true; break; }
        }
        if (hits_group) friend_dps += f.dps;
    }
    const float base_dps = TOWER_DPS + 0.65f * friend_dps;
    const float base_start = (friend_dps > 0.5f) ? 0.0f : tower_start;
    const float t_no = kill_time(total_hp, base_dps, base_start, 0.0f, 0.0f, 0.0f);
    const float t_with = kill_time(total_hp, base_dps, base_start, card_dps, t_engage, t_end);
    float arrival_with = arrival;
    if (c.kind == cards::Kind::building && has_buildings_only_target) {
        arrival_with = std::min(arrival_nonbuilding, t_end);
    }
    const float dmg_no = std::min(DAMAGE_CAP, total_dps * std::max(0.0f, std::min(t_no, 120.0f) - arrival));
    const float dmg_with = std::min(DAMAGE_CAP, total_dps * std::max(0.0f, std::min(t_with, 120.0f) - arrival_with));
    float prevented = std::max(0.0f, dmg_no - dmg_with);
    if (tower_hp < INF_TIME * 0.5f && dmg_no >= tower_hp && dmg_with < tower_hp) {
        prevented += TOWER_SAVE_BONUS;
        saved_tower = true;
    }
    // placement prior
    float pf = 1.0f;
    if (c.kind == cards::Kind::building) {
        pf = clampf(1.0f - std::fabs(min_dist - 4000.0f) / 7000.0f, 0.25f, 1.0f);
        if (min_dist > c.range + 4000.0f) pf *= 0.5f;
    } else if (c.range <= 1800.0f) {
        pf = clampf(1.0f - std::max(0.0f, min_dist - 1600.0f) / 4500.0f, 0.15f, 1.0f);
    } else {
        pf = clampf(min_dist / 2600.0f, 0.3f, 1.0f);
        pf *= clampf(1.0f - std::max(0.0f, min_dist - c.range) / 6000.0f, 0.15f, 1.0f);
    }
    const float value = prevented * pf;
    return value - c.cost * K_DEF;
}

// ---------------------------------------------------------------- offence helpers

bool card_is_bridge_wincon(Id id) {
    switch (id) {
        case 26000021: case 26000036: case 26000051: case 26000059:
        case 26000058: case 26000006: case 26000024: case 26000060:
        case 26000085: case 27000013: case 26000056:
            return true;
        default: return false;
    }
}

bool card_is_direct_tower(Id id) {
    return id == 26000032 || id == 28000004 || id == 28000010;
}

bool card_is_backtank(Id id) {
    switch (id) {
        case 26000003: case 26000009: case 26000029: case 26000067:
        case 26000004: case 26000055: case 26000020: case 26000043:
            return true;
        default: return false;
    }
}

bool card_is_siege(Id id) {
    return id == 27000008 || id == 27000002;
}

bool card_is_spawner(Id id) {
    return id == 27000001 || id == 27000009 || id == 27000012 ||
           id == 27000007 || id == 27000010;
}

bool card_is_defensive_building(Id id) {
    return id == 27000000 || id == 27000006 || id == 27000003 || id == 27000004;
}

float lane_bridge_x(int lane) { return lane == 0 ? 3500.0f : 14500.0f; }

int lane_of(float x) { return x < 9000.0f ? 0 : 1; }

bool nearest_legal_cell(const Observation& obs, int slot, float tx, float ty,
                        int& out_col, int& out_row) {
    const auto cells = obs.legal_cells(slot);
    bool found = false;
    float best = INF_TIME;
    for (const auto& cell : cells) {
        const float cx = static_cast<float>(cell[0] * 1000 + 500);
        const float cy = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
        const float d = dyn(cx, cy, tx, ty);
        if (d < best) {
            best = d;
            out_col = cell[0];
            out_row = cell[1];
            found = true;
        }
    }
    return found;
}

TowerInfo pick_enemy_target_tower(const std::vector<TowerInfo>& towers, int lane) {
    TowerInfo best;
    best.alive = false;
    float best_hp = INF_TIME;
    for (const auto& t : towers) {
        if (!t.alive || t.king) continue;
        if (lane_of(t.x) != lane) continue;
        if (t.hp < best_hp) { best_hp = t.hp; best = t; }
    }
    if (!best.alive) {
        for (const auto& t : towers) {
            if (!t.alive || !t.king) continue;
            if (t.hp < best_hp) { best_hp = t.hp; best = t; best.alive = true; }
        }
    }
    if (!best.alive) {
        for (const auto& t : towers) {
            if (!t.alive) continue;
            if (t.hp < best_hp) { best_hp = t.hp; best = t; best.alive = true; }
        }
    }
    return best;
}

}  // namespace

void init(int seat) {
    g_seat = seat;
    g_lane = 0;
    g_last_play_tick = -1000;
    g_opp_elixir = 6.0f;
    g_last_elapsed_ms = -1.0f;
}

cr::Action decide(const cr::Observation& obs) {
    const Player& me = obs.own_player();
    const float elixir = static_cast<float>(obs.effective_elixir.value_or(me.elixir_exact.value_or(0.0)));
    const float elixir_exact = static_cast<float>(me.elixir_exact.value_or(elixir));
    int opp_crowns = 0;
    for (const auto& p : obs.players) if (p.owner != obs.owner) opp_crowns = p.crowns;
    const bool ahead = me.crowns > opp_crowns;
    const bool behind = me.crowns < opp_crowns;
    if (obs.elapsed_ms) {
        const float now_ms = static_cast<float>(*obs.elapsed_ms);
        if (g_last_elapsed_ms >= 0.0f && now_ms > g_last_elapsed_ms) {
            const float mult = obs.elixir_multiplier ? static_cast<float>(*obs.elixir_multiplier) : 1.0f;
            g_opp_elixir = std::min(10.0f, g_opp_elixir + (now_ms - g_last_elapsed_ms) / 1000.0f * mult / 2.8f);
        }
        g_last_elapsed_ms = now_ms;
    }
    for (const auto& ev : obs.events) {
        if (!ev.owner || *ev.owner == obs.owner) continue;
        if (ev.event_type != "action_executed" || !ev.card_id) continue;
        const auto* ecard = cards::find(*ev.card_id);
        if (ecard) g_opp_elixir = std::max(0.0f, g_opp_elixir - static_cast<float>(ecard->base_cost));
    }
    if (obs.pending_actions.size() > 0) {
        for (const auto& p : obs.pending_actions) {
            if (p.owner == obs.owner) return cr::wait();
        }
    }
    const std::vector<TowerInfo> own_towers = collect_towers(obs, obs.owner);
    const std::vector<TowerInfo> enemy_towers = collect_towers(obs, 1 - obs.owner);
    const std::vector<EnemyInfo> enemies = collect_enemies(obs, own_towers);
    const std::vector<OwnInfo> own_units = collect_own_units(obs);

    bool urgent = false;
    for (const auto& e : enemies) {
        if (e.hp <= 0.0f) continue;
        if (e.dps < 1.0f) continue;
        if (e.y < 17200.0f) urgent = true;
        if (e.dist_tower <= e.range + 700.0f) urgent = true;
    }
    bool emergency = false;
    for (const auto& t : own_towers) {
        if (t.alive && t.hp < 0.55f * t.max_hp) {
            for (const auto& e : enemies) {
                if (e.hp > 0.0f && dyn(e.x, e.y, t.x, t.y) < 9000.0f) { emergency = true; break; }
            }
        }
    }
    auto emit = [](const char*, cr::Action a) { return a; };
    float enemy_pressure = 0.0f;
    for (const auto& e : enemies) {
        if (e.hp <= 0.0f || e.dps <= 0.5f) continue;
        enemy_pressure += e.dps * e.hp / TOWER_DPS;
    }
    float own_pressure = 0.0f;
    for (const auto& u : own_units) {
        if (u.hp <= 0.0f || u.dps <= 0.5f) continue;
        if (u.y < 7000.0f) continue;
        own_pressure += u.dps * u.hp / TOWER_DPS;
    }
    const bool enemy_buildup = enemy_pressure > 2000.0f && enemy_pressure > own_pressure * 0.8f;
    // A quiet cooldown between two non-emergency plays.
    if (!emergency && obs.tick - g_last_play_tick < 5) return cr::wait();

    // ---- defence -------------------------------------------------------
    if (urgent) {
        DefEval best;
        const float threshold = emergency ? -500.0f : 0.0f;
        float best_score = threshold;
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok) continue;
            if (c.cost > elixir + 0.01f) continue;
            const auto cells = obs.legal_cells(slot);
            if (c.kind == cards::Kind::spell) {
                if (c.id == 28000002 || c.id == 28000004 || c.id == 28000010) continue;
                for (const auto& cell : cells) {
                    const float px = static_cast<float>(cell[0] * 1000 + 500);
                    const float py = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
                    const float v = spell_value(c, px, py, enemies, enemy_towers, 0.35f);
                    const float s = v - c.cost * K_DEF;
                    if (s > best_score) {
                        best_score = s;
                        best.score = s;
                        best.slot = slot;
                        best.col = cell[0];
                        best.row = cell[1];
                        best.valid = true;
                    }
                }
            } else if (c.kamikaze) {
                for (const auto& cell : cells) {
                    const float px = static_cast<float>(cell[0] * 1000 + 500);
                    const float py = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
                    const float s = burst_value(c, px, py, enemies) - c.cost * K_DEF;
                    if (s > best_score) {
                        best_score = s;
                        best.score = s;
                        best.slot = slot;
                        best.col = cell[0];
                        best.row = cell[1];
                        best.valid = true;
                    }
                }
            } else {
                if (c.dps <= 0.5f) continue;
                for (const auto& cell : cells) {
                    const float px = static_cast<float>(cell[0] * 1000 + 500);
                    const float py = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
                    bool save = false;
                    const float s = defense_troop_score(c, px, py, enemies, own_units, own_towers, save);
                    if (s > best_score) {
                        best_score = s;
                        best.score = s;
                        best.slot = slot;
                        best.col = cell[0];
                        best.row = cell[1];
                        best.valid = true;
                    }
                }
            }
        }
        if (best.valid && best_score > threshold) {
            g_last_play_tick = obs.tick;
            return emit("defense", cr::play(best.slot, best.col, best.row));
        }
    }

    float danger = 0.0f;
    for (const auto& e : enemies) {
        if (e.hp <= 0.0f || e.dps <= 0.5f) continue;
        if (e.y < 17200.0f || e.dist_tower <= e.range + 700.0f) {
            danger += e.dps * e.hp / TOWER_DPS;
        }
    }
    const bool must_defend = urgent && danger > 500.0f;

    // ---- abilities -----------------------------------------------------
    if (!obs.ability_sources.empty()) {
        for (const auto& a : me.abilities) {
            if (a.available && !*a.available) continue;
            if (a.elixir_cost && *a.elixir_cost > elixir + 0.01f) continue;
            if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), a.source_entity) ==
                obs.ability_sources.end()) continue;
            const Entity* source = nullptr;
            for (const auto& e : obs.entities) {
                if (e.owner == obs.owner && e.entity_id == a.source_entity) { source = &e; break; }
            }
            if (!source || !source->position) continue;
            const float sx = static_cast<float>((*source->position)[0]);
            const float sy = static_cast<float>(obs.own_y((*source->position)[1]));
            if (a.ability_id.find("LaneSwitch") != std::string::npos && sy < 13000.0f) continue;
            if (a.ability_id.find("Teleport") != std::string::npos && sy < 11000.0f) continue;
            bool near_enemy = false;
            for (const auto& e : enemies) {
                if (e.hp > 0.0f && dyn(sx, sy, e.x, e.y) < 7000.0f) { near_enemy = true; break; }
            }
            if (!near_enemy && sy < 12000.0f) continue;
            g_last_play_tick = obs.tick;
            return emit("ability", cr::activate_ability(a.source_entity, a.ability_id));
        }
    }
    if (must_defend || emergency) return cr::wait();

    // ---- offence -------------------------------------------------------
    int push_lane = -1;
    float front_y[2] = {-1.0f, -1.0f};
    float front_x[2] = {0.0f, 0.0f};
    float push_hp[2] = {0.0f, 0.0f};
    for (const auto& u : own_units) {
        if (u.y < 7500.0f) continue;
        const int lane = lane_of(u.x);
        if (u.y > front_y[lane]) { front_y[lane] = u.y; front_x[lane] = u.x; }
        push_hp[lane] += u.hp;
    }
    float best_push_front = -1.0f;
    for (int l = 0; l < 2; ++l) {
        if (front_y[l] > 7500.0f && front_y[l] > best_push_front) {
            best_push_front = front_y[l];
            push_lane = l;
        }
    }
    int lane = push_lane;
    if (lane < 0) {
        float hp[2] = {INF_TIME, INF_TIME};
        for (const auto& t : enemy_towers) {
            if (!t.alive) continue;
            if (t.king) continue;
            const int l = lane_of(t.x);
            hp[l] = std::min(hp[l], t.hp);
        }
        for (int l = 0; l < 2; ++l) {
            if (hp[l] == INF_TIME) {
                for (const auto& t : enemy_towers) {
                    if (t.alive && t.king) hp[l] = t.hp;
                }
            }
        }
        if (hp[0] < hp[1] - 400.0f) g_lane = 0;
        else if (hp[1] < hp[0] - 400.0f) g_lane = 1;
        lane = g_lane;
    }
    const float mult = obs.elixir_multiplier ? static_cast<float>(*obs.elixir_multiplier) : 1.0f;
    const float thr_scale = mult >= 2.5f ? 0.7f : (mult >= 1.5f ? 0.85f : 1.0f);
    const bool opp_low = g_opp_elixir < 3.0f;
    const bool opp_high = g_opp_elixir > 7.0f;

    // A finishing spell is always welcome.
    for (int slot = 0; slot < hand_size; ++slot) {
        if (!obs.hand_slots[slot]) continue;
        CardInfo c = card_info(obs, slot);
        if (!c.ok || c.kind != cards::Kind::spell) continue;
        if (c.id == 28000002 || c.id == 28000004 || c.id == 28000010) continue;
        if (c.cost > elixir + 0.01f) continue;
        const auto cells = obs.legal_cells(slot);
        float best_v = -INF_TIME;
        int bc = 0, br = 0;
        for (const auto& cell : cells) {
            const float px = static_cast<float>(cell[0] * 1000 + 500);
            const float py = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
            const float v = spell_value(c, px, py, enemies, enemy_towers, 1.0f);
            if (v > best_v) { best_v = v; bc = cell[0]; br = cell[1]; }
        }
        if (best_v >= TOWER_KILL_BONUS) {
            g_last_play_tick = obs.tick;
            return emit("finish_spell", cr::play(slot, bc, br));
        }
    }

    // Support an existing push.
    bool save_for_defense = enemy_buildup && own_pressure <= enemy_pressure * 1.1f &&
                            elixir < 9.0f * thr_scale && !opp_low;
    if (ahead && elixir < 9.0f * thr_scale) save_for_defense = true;
    if (!save_for_defense && push_lane >= 0 && front_y[push_lane] >= 8000.0f && elixir >= 4.5f * thr_scale) {
        float best_s = -INF_TIME;
        int bs = -1, bc = 0, br = 0;
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok) continue;
            if (c.cost > elixir + 0.01f) continue;
            if (c.kind == cards::Kind::spell) continue;
            if (c.kind == cards::Kind::building) continue;
            if (card_is_bridge_wincon(c.id) || card_is_direct_tower(c.id) ||
                card_is_backtank(c.id) || card_is_siege(c.id)) continue;
            float support_reserve = opp_low ? 1.0f : (opp_high ? 3.0f : 2.0f);
            if (behind) support_reserve = std::max(0.0f, support_reserve - 1.0f);
            if (c.cost > elixir - support_reserve * thr_scale) continue;
            const float ty = clampf(front_y[push_lane] - 3000.0f, 2000.0f, 14000.0f);
            const float tx = clampf(front_x[push_lane], 2500.0f, 15500.0f);
            int col = 0, row = 0;
            if (!nearest_legal_cell(obs, slot, tx, ty, col, row)) continue;
            float s = 100.0f - c.cost * 5.0f;
            if (c.range >= 2500.0f) s += 20.0f;
            if (c.splash) s += 10.0f;
            if (c.air) s += 8.0f;
            if (s > best_s) { best_s = s; bs = slot; bc = col; br = row; }
        }
        if (bs >= 0 && best_s > 0.0f) {
            g_last_play_tick = obs.tick;
            return emit("support", cr::play(bs, bc, br));
        }
    }

    // Start / extend a push with a win condition or tank.
    if (!save_for_defense) {
        float best_s = -INF_TIME;
        int bs = -1, bc = 0, br = 0;
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok) continue;
            if (c.kind != cards::Kind::troop) continue;
            if (c.cost > elixir + 0.01f) continue;
            float score = -INF_TIME;
            float need = 6.0f;
            float tx = 0.0f, ty = 0.0f;
            bool need_legal = true;
            if (card_is_direct_tower(c.id)) {
                const TowerInfo t = pick_enemy_target_tower(enemy_towers, lane);
                if (!t.alive) continue;
                if (!nearest_legal_cell(obs, slot, t.x, t.y, bc, br)) continue;
                need_legal = false;
                score = 95.0f - c.cost * 5.0f;
                need = 5.0f;
            } else if (card_is_bridge_wincon(c.id)) {
                tx = lane_bridge_x(lane); ty = 14800.0f;
                score = 100.0f - c.cost * 5.0f;
                need = 6.0f;
            } else if (card_is_backtank(c.id)) {
                tx = lane_bridge_x(lane); ty = 3000.0f;
                score = 90.0f - c.cost * 5.0f;
                need = 7.0f;
            } else if (card_is_siege(c.id)) {
                tx = lane_bridge_x(lane); ty = 13800.0f;
                score = 70.0f - c.cost * 5.0f;
                need = 7.0f;
            } else {
                continue;
            }
            const float need_adjusted = need + (opp_high ? 1.0f : 0.0f) - (opp_low ? 1.0f : 0.0f) - (behind ? 1.0f : 0.0f);
            if (elixir < need_adjusted * thr_scale) continue;
            const float push_reserve = opp_low ? 0.0f : 1.0f;
            if (elixir - c.cost < push_reserve * thr_scale) continue;
            if (need_legal) {
                if (!nearest_legal_cell(obs, slot, tx, ty, bc, br)) continue;
            }
            if (push_lane >= 0 && lane_of(front_x[push_lane]) == lane) score -= 20.0f;
            if (score > best_s) { best_s = score; bs = slot; }
        }
        if (bs >= 0) {
            g_last_play_tick = obs.tick;
            return emit("push", cr::play(bs, bc, br));
        }
    }

    // Direct tower spells / spawners as win conditions.
    for (int slot = 0; slot < hand_size && !save_for_defense; ++slot) {
        if (!obs.hand_slots[slot]) continue;
        CardInfo c = card_info(obs, slot);
        if (!c.ok) continue;
        if (c.cost > elixir + 0.01f) continue;
        if (c.id == 28000004 || c.id == 28000010) {
            if (c.id == 28000010 && push_lane < 0) continue; // Graveyard needs a tank
            if (elixir < 5.0f * thr_scale) continue;
            if (elixir - c.cost < 1.0f * thr_scale) continue;
            const TowerInfo t = pick_enemy_target_tower(enemy_towers, lane);
            if (!t.alive) continue;
            int col = 0, row = 0;
            if (!nearest_legal_cell(obs, slot, t.x, t.y, col, row)) continue;
            g_last_play_tick = obs.tick;
            return emit("direct_spell", cr::play(slot, col, row));
        }
    }

    // Offensive spells with real value.
    if (!save_for_defense) {
        float best_v = -INF_TIME;
        int bs = -1, bc = 0, br = 0;
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok || c.kind != cards::Kind::spell) continue;
            if (c.id == 28000002 || c.id == 28000004 || c.id == 28000010) continue;
            if (c.cost > elixir + 0.01f) continue;
            if (elixir < c.cost + 1.0f * thr_scale && elixir < 9.3f) continue;
            const auto cells = obs.legal_cells(slot);
            for (const auto& cell : cells) {
                const float px = static_cast<float>(cell[0] * 1000 + 500);
                const float py = static_cast<float>(obs.own_y(cell[1] * 1000 + 500));
                const float v = spell_value(c, px, py, enemies, enemy_towers, 1.0f) - c.cost * K_OFF;
                if (v > best_v) { best_v = v; bs = slot; bc = cell[0]; br = cell[1]; }
            }
        }
        if (bs >= 0 && best_v > 0.0f) {
            g_last_play_tick = obs.tick;
            return emit("off_spell", cr::play(bs, bc, br));
        }
    }

    // Spawner / collector buildings while safe.
    if (!save_for_defense && elixir >= 7.5f * thr_scale) {
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok || c.kind != cards::Kind::building) continue;
            if (!card_is_spawner(c.id)) continue;
            if (c.cost > elixir + 0.01f) continue;
            if (c.cost > elixir - 2.0f * thr_scale) continue;
            int col = 0, row = 0;
            const float tx = (c.id == 27000007) ? 9000.0f : lane_bridge_x(g_lane);
            if (!nearest_legal_cell(obs, slot, tx, 2800.0f, col, row)) continue;
            g_last_play_tick = obs.tick;
            return emit("spawner", cr::play(slot, col, row));
        }
    }

    // Proactively place a defensive building at the centre when nothing else is happening.
    if (!urgent && !save_for_defense && push_lane < 0 && elixir >= 7.0f * thr_scale) {
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok || c.kind != cards::Kind::building) continue;
            if (!card_is_defensive_building(c.id)) continue;
            if (c.cost > elixir - 2.0f * thr_scale) continue;
            int col = 0, row = 0;
            if (!nearest_legal_cell(obs, slot, 9000.0f, 10500.0f, col, row)) continue;
            g_last_play_tick = obs.tick;
            return emit("build_def", cr::play(slot, col, row));
        }
    }

    // If no win condition is available, cycle a cheap troop at the back.
    if (!urgent && !save_for_defense && push_lane < 0 && elixir >= 7.0f * thr_scale) {
        bool has_push_card = false;
        for (int slot = 0; slot < hand_size; ++slot) {
            CardInfo c = card_info(obs, slot);
            if (!c.ok) continue;
            if (card_is_bridge_wincon(c.id) || card_is_direct_tower(c.id) ||
                card_is_backtank(c.id) || card_is_siege(c.id) ||
                c.id == 28000010 || c.id == 28000004) {
                has_push_card = true;
                break;
            }
        }
        if (!has_push_card) {
            int best_slot = -1;
            float best_cost = 10.0f;
            for (int slot = 0; slot < hand_size; ++slot) {
                CardInfo c = card_info(obs, slot);
                if (!c.ok || c.kind != cards::Kind::troop) continue;
                if (c.cost > elixir + 0.01f) continue;
                if (c.cost > 2.0f) continue;
                if (c.kamikaze) continue;
                if (c.cost < best_cost) { best_cost = c.cost; best_slot = slot; }
            }
            if (best_slot >= 0) {
                int col = 0, row = 0;
                if (nearest_legal_cell(obs, best_slot, lane_bridge_x(g_lane), 2800.0f, col, row)) {
                    g_last_play_tick = obs.tick;
                    return emit("cycle_back", cr::play(best_slot, col, row));
                }
            }
        }
    }

    // Overflow cycling.
    if (elixir_exact >= 9.35f) {
        int best_slot = -1;
        float best_cost = INF_TIME;
        CardInfo best_c;
        for (int slot = 0; slot < hand_size; ++slot) {
            if (!obs.hand_slots[slot]) continue;
            CardInfo c = card_info(obs, slot);
            if (!c.ok) continue;
            if (c.cost > elixir + 0.01f) continue;
            if (c.cost < best_cost) { best_cost = c.cost; best_slot = slot; best_c = c; }
        }
        if (best_slot >= 0) {
            if (best_c.kind == cards::Kind::spell) {
                if (best_c.id == 28000002) {
                    if (push_lane >= 0) {
                        int col = 0, row = 0;
                        if (nearest_legal_cell(obs, best_slot, front_x[push_lane], front_y[push_lane], col, row)) {
                            g_last_play_tick = obs.tick;
                            return emit("cycle", cr::play(best_slot, col, row));
                        }
                    }
                } else if (best_c.id == 28000010) {
                    if (push_lane >= 0) {
                        const TowerInfo t = pick_enemy_target_tower(enemy_towers, lane);
                        if (t.alive) {
                            int col = 0, row = 0;
                            if (nearest_legal_cell(obs, best_slot, t.x, t.y, col, row)) {
                                g_last_play_tick = obs.tick;
                                return cr::play(best_slot, col, row);
                            }
                        }
                    }
                } else if (best_c.id != 28000004) {
                    const TowerInfo t = pick_enemy_target_tower(enemy_towers, lane);
                    if (t.alive) {
                        int col = 0, row = 0;
                        if (nearest_legal_cell(obs, best_slot, t.x, t.y, col, row)) {
                            g_last_play_tick = obs.tick;
                            return emit("cycle", cr::play(best_slot, col, row));
                        }
                    }
                } else {
                    const TowerInfo t = pick_enemy_target_tower(enemy_towers, lane);
                    if (t.alive) {
                        int col = 0, row = 0;
                        if (nearest_legal_cell(obs, best_slot, t.x, t.y, col, row)) {
                            g_last_play_tick = obs.tick;
                            return emit("cycle", cr::play(best_slot, col, row));
                        }
                    }
                }
            } else {
                int col = 0, row = 0;
                if (nearest_legal_cell(obs, best_slot, lane_bridge_x(g_lane), 3000.0f, col, row)) {
                    g_last_play_tick = obs.tick;
                    return cr::play(best_slot, col, row);
                }
            }
        }
    }

    return cr::wait();
}
