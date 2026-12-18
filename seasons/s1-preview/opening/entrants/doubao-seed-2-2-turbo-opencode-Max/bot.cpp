#include "cr_arena.hpp"
#include "cards.hpp"
#include "deck_profiles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using cr::Cell;
using cr::Id;
using cr::Observation;
using cr::Point;

struct KnownEnemy {
    int tick = 0;
    int count = 0;
};

struct GlobalState {
    int seat = 0;
    int last_tick = -1;
    const deckprofile::Profile* profile = nullptr;
    std::map<Id, KnownEnemy> seen;
    std::map<Id, int> last_event_seq;
};

GlobalState g_state;

struct Info {
    Id id = 0;
    std::string_view name;
    const cr::cards::Card* card = nullptr;
    const cr::cards::Stats* stats = nullptr;
    int cost = 0;
    int slot = -1;
    int form = 0;
};

struct EnemyView {
    const cr::Entity* e = nullptr;
    double dist_own = 0.0;   // arena units from own back edge
    double depth = 0.0;       // >0 on enemy half in own-depth coordinates
    double danger = 0.0;
    bool flying = false;
    bool building = false;
    bool building_only = false;
    bool air_target = true;
};

double dist(double x1, double y1, double x2, double y2) {
    return std::hypot(x1 - x2, y1 - y2);
}

double point_dist(const Point& a, const Point& b) {
    return dist(a[0], a[1], b[0], b[1]);
}

int clampi(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

double own_depth(const Observation& obs, int y) {
    // cr::Observation::own_y performs the seat-1 vertical reflection.
    return obs.own_y(y);
}

double depth_from_bridge(const Observation& obs, int y) {
    // Positive once an enemy has crossed the river toward us.
    return own_depth(obs, y) - 16000.0;
}

Cell abs_to_cell(const Point& p) {
    return {clampi(p[0] / cr::units_per_cell, 0, cr::columns - 1),
            clampi(p[1] / cr::units_per_cell, 0, cr::rows - 1)};
}

Cell own_depth_cell(int col, int depth_units, const Observation& obs) {
    // Depth is measured from our own back edge toward the enemy. Play targets use absolute
    // rows: seat 0 has its back edge at row 0 and attacks increasing rows; seat 1 has its back
    // edge at row 31 and attacks decreasing rows.
    int relative_row = clampi(depth_units / cr::units_per_cell, 0, cr::rows - 1);
    int absolute_row = obs.owner == 0 ? relative_row : cr::rows - 1 - relative_row;
    return {clampi(col, 0, cr::columns - 1), absolute_row};
}

Point cell_center(const Cell& c) {
    return {c[0] * 1000 + 500, c[1] * 1000 + 500};
}

int tower_col(int tower_index) {
    // Own tower indices are mapped by owner in caller.
    return tower_index;
}

bool contains(std::string_view s, std::string_view needle) {
    return s.find(needle) != std::string_view::npos;
}

bool is_spell_id(Id id) {
    return id >= 28000000 && id < 29000000;
}

bool is_building_id(Id id) {
    return id >= 27000000 && id < 28000000;
}

bool is_win_condition(Id id, std::string_view name) {
    switch (id) {
        case 26000003: case 26000006: case 26000009: case 26000021:
        case 26000024: case 26000029: case 26000036: case 26000051:
        case 26000055: case 26000059: case 26000060: case 26000067:
        case 26000085: case 28000010: case 28000004:
        case 27000002: case 27000008: case 27000013:
            return true;
        default: break;
    }
    return contains(name, "Giant") || contains(name, "Hog") || contains(name, "Ram") ||
           contains(name, "Balloon") || contains(name, "Lava") || contains(name, "Hound") ||
           contains(name, "RoyalGiant") || contains(name, "MegaKnight") ||
           contains(name, "Graveyard") || contains(name, "Barrel") ||
           contains(name, "Xbow") || contains(name, "Mortar") ||
           contains(name, "Drill") || contains(name, "Wallbreakers");
}

bool is_tank(Id id, std::string_view name) {
    switch (id) {
        case 26000003: case 26000004: case 26000009: case 26000020:
        case 26000029: case 26000055: case 26000060: case 26000067:
        case 26000085: case 26000087:
            return true;
        default: break;
    }
    return contains(name, "Golem") || contains(name, "Pekka") || contains(name, "Giant") ||
           contains(name, "Hound") || contains(name, "Knight") || contains(name, "Valkyrie") ||
           contains(name, "Bowler");
}

bool is_swarm(Id id, std::string_view name) {
    switch (id) {
        case 26000002: case 26000005: case 26000008: case 26000010:
        case 26000012: case 26000019: case 26000041: case 26000047:
        case 26000049: case 26000053: case 26000058: case 26000059:
        case 26000084:
            return true;
        default: break;
    }
    return contains(name, "Skeleton") || contains(name, "Goblin") || contains(name, "Barbarian") ||
           contains(name, "Bat") || contains(name, "Minion") || contains(name, "Recruit") ||
           contains(name, "Hogs") || contains(name, "Spirit") || contains(name, "Wallbreaker");
}

bool is_air_card(Id id, std::string_view name) {
    if (id == 26000005 || id == 26000006 || id == 26000015 || id == 26000029 ||
        id == 26000037 || id == 26000039 || id == 26000049 || id == 26000056 ||
        id == 26000080 || id == 26000087 || id == 26000063)
        return true;
    return cr::cards::airborne(name) || contains(name, "Dragon") || contains(name, "Minion") ||
           contains(name, "Bat") || contains(name, "Balloon") || contains(name, "Hound") ||
           contains(name, "Phoenix");
}

bool has_air_attack(const Info& info) {
    if (!info.stats) {
        // Safe broad fallback for ranged support and named anti-air cards.
        return !is_spell_id(info.id) && !is_building_id(info.id);
    }
    if (info.stats->targets_air.has_value()) return *info.stats->targets_air;
    return !info.stats->buildings_only.value_or(false);
}

bool targets_only_buildings(const Info& info) {
    if (info.stats && info.stats->buildings_only.has_value())
        return *info.stats->buildings_only;
    return is_win_condition(info.id, info.name);
}

double card_power(const Info& info) {
    double hp = info.stats && info.stats->ranked_hitpoints ? *info.stats->ranked_hitpoints : 0.0;
    double dmg = info.stats && info.stats->ranked_damage ? *info.stats->ranked_damage : 0.0;
    double count = info.stats && info.stats->count ? *info.stats->count : 1.0;
    double hit_time = info.stats && info.stats->hit_speed_ms ? *info.stats->hit_speed_ms : 1200.0;
    double dps = dmg * 1000.0 / std::max(250.0, hit_time) * std::max(1.0, count * 0.65);
    return hp * 0.25 + dps * 3.0 + info.cost * 80.0;
}

std::vector<Info> hand_infos(const Observation& obs) {
    std::vector<Info> out;
    const auto& player = obs.own_player();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!obs.hand_slots[slot] || !obs.placements[slot].has_value()) continue;
        const auto& p = *obs.placements[slot];
        Id id = p.visible_card_id.value_or(player.hand.size() > static_cast<size_t>(slot)
                                               ? player.hand[slot] : 0);
        Info info;
        info.id = id;
        info.slot = slot;
        info.form = p.form_code.value_or(0);
        const auto* card = cr::cards::find(id);
        info.card = card;
        info.name = card ? card->name : std::string_view{};
        info.cost = static_cast<int>(std::lround(p.effective_cost.value_or(card ? card->base_cost : 3.0)));
        info.stats = cr::cards::find_stats(id, info.form);
        out.push_back(info);
    }
    return out;
}

double effective_elixir(const Observation& obs) {
    if (obs.effective_elixir) return *obs.effective_elixir;
    return obs.own_player().elixir_exact.value_or(0.0);
}

bool pending_play(const Observation& obs) {
    for (const auto& a : obs.pending_actions) {
        if (a.kind == "play_card" || a.kind == "play") return true;
    }
    return false;
}

std::vector<EnemyView> enemies(const Observation& obs) {
    std::vector<EnemyView> out;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner || e.entity_kind == "projectile" || e.entity_kind == "area") continue;
        if (!e.position.has_value()) continue;
        EnemyView v;
        v.e = &e;
        v.flying = cr::cards::airborne(e.name);
        v.building = (e.entity_kind == "building");
        v.dist_own = own_depth(obs, (*e.position)[1]);
        v.depth = depth_from_bridge(obs, (*e.position)[1]);
        const auto* st = cr::cards::find_by_unit(e.name);
        double hp = e.hitpoints.value_or(st && st->ranked_hitpoints ? *st->ranked_hitpoints : 500);
        double max_hp = e.max_hitpoints.value_or(hp);
        double dmg = st && st->ranked_damage ? *st->ranked_damage : 100.0;
        double interval = st && st->hit_speed_ms ? *st->hit_speed_ms : 1300.0;
        double dps = dmg * 1000.0 / std::max(300.0, interval);
        double proximity = std::clamp(v.depth / 11000.0, 0.0, 2.2);
        if (v.dist_own < 7000) proximity += 2.0;
        if (v.dist_own < 4500) proximity += 2.5;
        v.danger = (hp * 0.08 + dps * 1.8 + 120.0) * (0.25 + proximity);
        if (v.building) v.danger *= 0.35;
        if (v.flying) v.danger *= 1.12;
        v.building_only = st && st->buildings_only.value_or(false);
        v.air_target = !st || st->targets_air.value_or(true);
        out.push_back(v);
    }
    std::sort(out.begin(), out.end(), [](const EnemyView& a, const EnemyView& b) {
        return a.danger > b.danger;
    });
    return out;
}

const cr::Tower* own_princess(const Observation& obs, int col_hint) {
    const cr::Tower* best = nullptr;
    double bd = std::numeric_limits<double>::infinity();
    for (const auto& t : obs.towers) {
        if (t.owner != obs.owner || t.tower_kind.find("princess") == std::string::npos) continue;
        if (t.hitpoints.value_or(1) <= 0 || !t.position.has_value()) continue;
        double d = std::abs((*t.position)[0] - col_hint * 1000.0);
        if (d < bd) { bd = d; best = &t; }
    }
    if (!best) {
        for (const auto& t : obs.towers) {
            if (t.owner == obs.owner && t.hitpoints.value_or(1) > 0) return &t;
        }
    }
    return best;
}

const cr::Tower* threatened_tower(const Observation& obs, const std::vector<EnemyView>& es) {
    const cr::Tower* best = nullptr;
    double score = 0.0;
    for (const auto& t : obs.towers) {
        if (t.owner != obs.owner || t.hitpoints.value_or(1) <= 0 || !t.position.has_value()) continue;
        double ts = 20.0;
        for (const auto& v : es) {
            if (!v.e->position || !t.position.has_value()) continue;
            double d = point_dist(*v.e->position, *t.position);
            if (v.dist_own < 15500) ts += v.danger * std::exp(-d / 7000.0) * 0.015;
        }
        if (t.tower_kind.find("princess") != std::string::npos) ts *= 1.2;
        if (ts > score) { score = ts; best = &t; }
    }
    return best;
}

Cell defensive_center(const Observation& obs, const std::vector<EnemyView>& es, const cr::Tower* tower) {
    double x = 9000, y_depth = 5200;
    if (tower && tower->position.has_value()) {
        x = (*tower->position)[0];
        y_depth = obs.own_y((*tower->position)[1]);
        y_depth += 1100; // in front of tower toward river
    }
    if (!es.empty() && es.front().e->position) {
        const auto& p = *es.front().e->position;
        x = x * 0.55 + p[0] * 0.45;
        double ed = own_depth(obs, p[1]);
        // Meet fast units near the bridge rather than at our tower; ranged units are
        // positioned separately below with a positive offset.
        y_depth = std::clamp(ed - 900.0, 5000.0, 14500.0);
    }
    return own_depth_cell(static_cast<int>(x / 1000.0), static_cast<int>(y_depth), obs);
}

double cell_legal_score(const Observation& obs, int slot, const Cell& c) {
    return obs.is_legal_cell(slot, c[0], c[1]) ? 0.0 : std::numeric_limits<double>::infinity();
}

std::optional<Cell> best_legal_near(const Observation& obs, int slot, Cell desired,
                                    int radius = 4, double x_weight = 1.0, double y_weight = 1.0) {
    if (obs.is_legal_cell(slot, desired[0], desired[1])) return desired;
    // The legal mask can exclude a compact radius around the ideal anchor (especially for
    // footprint buildings). Scan the full mask and minimize weighted grid distance; radius is
    // retained in the interface but must not force a far-edge fallback.
    (void)radius;
    auto cells = obs.legal_cells(slot);
    if (cells.empty()) return std::nullopt;
    double best = std::numeric_limits<double>::infinity();
    Cell bc = cells.front();
    for (const Cell& c : cells) {
        double dx = (c[0] - desired[0]) * x_weight;
        double dy = (c[1] - desired[1]) * y_weight;
        double score = dx * dx + dy * dy;
        if (score < best) { best = score; bc = c; }
    }
    return bc;
}

std::optional<Cell> best_scored_cell(const Observation& obs, int slot,
                                     const std::vector<Cell>& preferred,
                                     std::function<double(const Cell&)> scorer) {
    double best = std::numeric_limits<double>::infinity();
    Cell answer{};
    bool found = false;
    for (int row = 0; row < cr::rows; ++row) {
        for (int col = 0; col < cr::columns; ++col) {
            Cell c{col, row};
            if (!obs.is_legal_cell(slot, col, row)) continue;
            double s = scorer(c);
            if (s < best) { best = s; answer = c; found = true; }
        }
    }
    if (!found) {
        for (const auto& p : preferred) {
            auto c = best_legal_near(obs, slot, p, 5);
            if (c) return c;
        }
        return std::nullopt;
    }
    return answer;
}

bool is_swarm_id(Id id, std::string_view name);
bool is_swarm_like_enemy(const EnemyView& v);

bool can_attack_air(const Info& info, const EnemyView& v) {
    if (v.flying && !has_air_attack(info)) return false;
    if (is_spell_id(info.id)) return true;
    if (v.building_only && !targets_only_buildings(info) && !is_spell_id(info.id)) {
        // Generic troops can still body-block; do not disqualify completely.
        return true;
    }
    return true;
}

double defensive_match_score(const Info& info, const EnemyView& v) {
    double score = 0.0;
    if (!can_attack_air(info, v)) return -1e9;
    if (is_spell_id(info.id)) {
        score = 4.0;
        if (is_swarm_like_enemy(v)) score += 4;
        return score - info.cost * 0.15;
    }
    double ep = card_power(info);
    double enemy_hp = v.e->hitpoints.value_or(500);
    score = std::min(8.0, ep / std::max(250.0, enemy_hp) * 2.0);
    if (v.flying) score += has_air_attack(info) ? 2.5 : -8.0;
    if (is_swarm_id(v.e->native_data_global_id.value_or(0), v.e->name)) {
        if (contains(info.name, "Valkyrie") || contains(info.name, "Wizard") ||
            contains(info.name, "Bomber") || contains(info.name, "BabyDragon") ||
            contains(info.name, "Bow") || info.id == 28000001 || info.id == 28000008 ||
            info.id == 28000009 || info.id == 28000017 || info.id == 26000013)
            score += 3.5;
        if (info.stats && info.stats->count && *info.stats->count >= 3) score += 1.5;
    }
    if (v.building) score -= 4.0;
    if (targets_only_buildings(info) && !v.building) score -= 2.0;
    // Cheap bodies are excellent when enemy is already close to tower.
    if (v.dist_own < 6500 && info.cost <= 3) score += 2.0;
    if (info.cost >= 6 && v.dist_own > 10500) score -= 1.2;
    return score;
}

bool is_swarm_like_enemy(const EnemyView& v) {
    return is_swarm_id(v.e->native_data_global_id.value_or(0), v.e->name);
}

bool is_swarm_id(Id id, std::string_view name) {
    (void)id;
    return contains(name, "Skeleton") || contains(name, "Goblin") || contains(name, "Barbarian") ||
           contains(name, "Bat") || contains(name, "Minion") || contains(name, "Recruit") ||
           contains(name, "Hog") || contains(name, "Spirit") || contains(name, "Pup");
}

std::optional<cr::Action> try_ability(const Observation& obs) {
    for (const auto& ab : obs.own_player().abilities) {
        if (!ab.available.value_or(true)) continue;
        if (ab.remaining_cooldown_ms.value_or(0) > 0) continue;
        if (ab.charges.has_value() && *ab.charges <= 0) continue;
        double cost = ab.elixir_cost.value_or(0.0);
        if (effective_elixir(obs) < cost + 0.05) continue;
        bool source_listed = false;
        for (auto id : obs.ability_sources) if (id == ab.source_entity) source_listed = true;
        if (!source_listed) continue;
        // Use hero abilities when the hero is actually near combat or low-ish HP.
        const cr::Entity* src = nullptr;
        for (const auto& e : obs.entities) {
            if (e.entity_id == ab.source_entity && e.owner == obs.owner) { src = &e; break; }
        }
        bool useful = false;
        if (src && src->position) {
            int nearby_enemies = 0;
            int close_enemies = 0;
            for (const auto& e : obs.entities) {
                if (e.owner == obs.owner || !e.position || e.entity_kind != "character") continue;
                double d = point_dist(*e.position, *src->position);
                if (d < 6500) ++nearby_enemies;
                if (d < 4200) ++close_enemies;
            }
            double hp_ratio = 1.0;
            if (src->hitpoints && src->max_hitpoints && *src->max_hitpoints > 0)
                hp_ratio = static_cast<double>(*src->hitpoints) / *src->max_hitpoints;
            bool enough_elixir = effective_elixir(obs) >= cost + 1.2;
            useful = enough_elixir &&
                     (close_enemies > 0 || (nearby_enemies > 0 && (hp_ratio < 0.92 || cost <= 1.0)));
        }
        if (useful) return cr::activate_ability(ab.source_entity, ab.ability_id);
    }
    return std::nullopt;
}

// Spell targeting: maximize enemy value while avoiding unnecessary tower damage.
std::optional<cr::Action> try_spell(const Observation& obs, const std::vector<Info>& hand,
                                    const std::vector<EnemyView>& es) {
    for (const auto& info : hand) {
        if (!is_spell_id(info.id)) continue;
        const double radius = info.stats && info.stats->spell_radius ? *info.stats->spell_radius : 2500.0;
        const bool big = (info.id == 28000003 || info.id == 28000007 || info.id == 28000009 ||
                          info.id == 28000005 || info.id == 28000014);
        const bool spawn_spell = (info.id == 28000010 || info.id == 28000004);
        double best_score = 0.0;
        Cell best_cell{};
        bool found = false;

        if (!spawn_spell) for (int row = 0; row < cr::rows; ++row) {
            for (int col = 0; col < cr::columns; ++col) {
                Cell c{col, row};
                if (!obs.is_legal_cell(info.slot, col, row)) continue;
                Point center = cell_center(c);
                double enemy_value = 0.0;
                double close_value = 0.0;
                int hits = 0;
                int killable = 0;
                bool own_tower_hit = false;
                for (const auto& v : es) {
                    if (!v.e->position) continue;
                    double d = point_dist(center, *v.e->position);
                    if (d > radius) continue;
                    ++hits;
                    double hp = v.e->hitpoints.value_or(500);
                    double spell_damage = info.stats && info.stats->ranked_damage
                                              ? static_cast<double>(*info.stats->ranked_damage)
                                              : 250.0;
                    double kill = std::clamp(spell_damage / std::max(1.0, hp), 0.15, 2.0);
                    if (spell_damage + 60.0 >= hp) ++killable;
                    double weight = 90.0 + std::min(500.0, v.danger) * 0.45 + 180.0 * kill;
                    enemy_value += weight;
                    if (v.dist_own < 10000) close_value += weight * 0.9;
                }
                for (const auto& t : obs.towers) {
                    if (!t.position.has_value() || t.hitpoints.value_or(0) <= 0 || t.owner != obs.owner)
                        continue;
                    if (dist(center[0], center[1], (*t.position)[0], (*t.position)[1]) < radius)
                        own_tower_hit = true;
                }
                double s = enemy_value + close_value;
                if (own_tower_hit) s -= 260.0;
                // A spell is good on one killable mid-cost threat, or on a cluster.
                double threshold = big ? 300.0 : 190.0;
                if (info.id == 28000011 || info.id == 28000008 || info.id == 28000017) threshold = 120.0;
                if (killable >= 1) threshold = std::min(threshold, 130.0);
                if (hits >= 2) threshold *= 0.78;
                if (s > best_score && s >= threshold) {
                    best_score = s; best_cell = c; found = true;
                }
            }
        }
        if (found) return cr::play(info.slot, best_cell[0], best_cell[1]);

        // Direct tower finisher: only spend a spell when its crown damage can actually finish.
        if (info.card && info.card->ranked_crown_damage > 0) {
            const cr::Tower* low = nullptr;
            for (const auto& t : obs.towers) {
                if (t.owner == obs.owner || t.tower_kind.find("princess") == std::string::npos) continue;
                if (!t.position.has_value() || t.hitpoints.value_or(0) <= 0) continue;
                if (!low || t.hitpoints.value_or(99999) < low->hitpoints.value_or(99999)) low = &t;
            }
            if (low && low->position && low->hitpoints.value_or(0) <= info.card->ranked_crown_damage + 120) {
                Cell c = abs_to_cell(*low->position);
                auto legal = best_legal_near(obs, info.slot, c, 3);
                if (legal) return cr::play(info.slot, (*legal)[0], (*legal)[1]);
            }
        }

        // Graveyard / barrel are finishers, not opening plays: require a surviving tank/push,
        // late/double elixir, or an already damaged enemy tower.
        bool has_front = false;
        for (const auto& e : obs.entities) {
            if (e.owner != obs.owner || !e.position || e.entity_kind != "character") continue;
            double d = own_depth(obs, (*e.position)[1]);
            if (d > 14000 && d < 30000) { has_front = true; break; }
        }
        bool enemy_tower_wounded = false;
        for (const auto& t : obs.towers) {
            if (t.owner == obs.owner || t.tower_kind.find("princess") == std::string::npos) continue;
            if (t.hitpoints && t.max_hitpoints && *t.hitpoints < *t.max_hitpoints * 0.72)
                enemy_tower_wounded = true;
        }
        bool finisher_window = obs.tick > 2200 || obs.elixir_multiplier.value_or(1.0) >= 1.9;
        if ((info.id == 28000010 || info.id == 28000004) && effective_elixir(obs) >= info.cost + 1.0 &&
            (has_front || enemy_tower_wounded || finisher_window)) {
            const cr::Tower* target = nullptr;
            for (const auto& t : obs.towers) {
                if (t.owner == obs.owner || t.tower_kind.find("princess") == std::string::npos) continue;
                if (t.hitpoints.value_or(0) <= 0 || !t.position.has_value()) continue;
                if (!target || t.hitpoints.value_or(99999) < target->hitpoints.value_or(99999)) target = &t;
            }
            if (target && target->position.has_value()) {
                Cell c = abs_to_cell(*target->position);
                if (info.id == 28000004) { // Barrel lands slightly behind tower.
                    c = own_depth_cell(c[0], 26500, obs);
                }
                auto legal = best_legal_near(obs, info.slot, c, 3);
                if (legal && effective_elixir(obs) >= info.cost)
                    return cr::play(info.slot, (*legal)[0], (*legal)[1]);
            }
        }
    }
    return std::nullopt;
}

std::optional<cr::Action> try_defense(const Observation& obs, const std::vector<Info>& hand,
                                     const std::vector<EnemyView>& es) {
    if (es.empty()) return std::nullopt;
    const EnemyView& top = es.front();
    bool crossed = top.e->position && depth_from_bridge(obs, (*top.e->position)[1]) > -4500;
    bool emergency = top.dist_own < 9000 || (top.e->position && depth_from_bridge(obs, (*top.e->position)[1]) > 2500);
    bool pressing = top.dist_own < 15500 || (crossed && top.danger > 260);
    if (!emergency && !pressing) return std::nullopt;

    const cr::Tower* tower = threatened_tower(obs, es);
    Cell desired = defensive_center(obs, es, tower);

    // Defensive buildings are only cheap/medium defensive structures. X-bow and Mortar are
    // offensive win conditions and must never be dropped as an idle "defensive building".
    int same_buildings = 0;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner && e.entity_kind == "building") ++same_buildings;
    }
    for (const auto& info : hand) {
        if (!is_building_id(info.id) || info.cost > effective_elixir(obs) + 0.01) continue;
        if (info.id == 27000007 || info.id == 27000002 || info.id == 27000008 || info.id == 27000013)
            continue;
        if (same_buildings >= 2) continue;
        int building_depth = 6200;
        Cell b = own_depth_cell(desired[0], building_depth, obs);
        auto legal = best_legal_near(obs, info.slot, b, 4, 0.8, 1.4);
        if (legal) return cr::play(info.slot, (*legal)[0], (*legal)[1]);
    }

    // Score all immediate troop responses to the most dangerous visible threat.
    const Info* best_info = nullptr;
    double best_score = -1e9;
    Cell best_cell{};
    const auto* profile = deckprofile::detect(obs);
    for (const auto& info : hand) {
        if (is_spell_id(info.id) || is_building_id(info.id)) continue;
        if (info.cost > effective_elixir(obs) + 0.01) continue;
        double s = 0.0;
        if (profile) {
            if (info.id == profile->air && top.flying) s += 5.0;
            if (info.id == profile->splash && es.size() >= 2) s += 3.0;
            if (info.id == profile->tank && (emergency || top.dist_own < 11000)) s += 2.5;
            if (info.id == profile->building) s += 2.0;
        }
        // Consider top two threats, favor cards that answer the whole wave.
        for (size_t i = 0; i < std::min<size_t>(3, es.size()); ++i) {
            double ms = defensive_match_score(info, es[i]);
            s += ms * (i == 0 ? 2.0 : 0.8 / (i + 1));
        }
        if (s < 1.0) continue;

        Cell target = desired;
        if (is_swarm_id(0, info.name)) {
            // Swarm surrounds slightly ahead/side of the incoming unit.
            int side = (top.e->position && (*top.e->position)[0] < 9000) ? 1 : -1;
            target[0] = clampi(desired[0] + side, 1, 16);
            target = own_depth_cell(target[0], std::clamp<int>(static_cast<int>(top.dist_own) - 1200, 3000, 11500), obs);
        } else if (contains(info.name, "Archer") || contains(info.name, "Musketeer") ||
                   contains(info.name, "Wizard") || contains(info.name, "Princess") ||
                   contains(info.name, "Dragon") || contains(info.name, "Minion") ||
                   contains(info.name, "Witch") || contains(info.name, "Dart") ||
                   contains(info.name, "Firecracker") || contains(info.name, "Machine")) {
            int d = std::clamp<int>(static_cast<int>(top.dist_own) + 1800, 4200, 12500);
            target = own_depth_cell(desired[0], d, obs);
        } else {
            int d = std::clamp<int>(static_cast<int>(top.dist_own) - 700, 2500, 11000);
            target = own_depth_cell(desired[0], d, obs);
        }
        auto legal = best_legal_near(obs, info.slot, target, 4, 1.1, 1.0);
        if (!legal) continue;
        // Prefer a cell near the selected tactical target.
        double pos_penalty = std::abs((*legal)[0] - target[0]) * 0.08 +
                             std::abs(obs.owner == 0 ? (*legal)[1] - target[1] : target[1] - (*legal)[1]) * 0.05;
        s -= pos_penalty;
        if (s > best_score) { best_score = s; best_info = &info; best_cell = *legal; }
    }
    if (best_info && best_score > 0.5)
        return cr::play(best_info->slot, best_cell[0], best_cell[1]);

    // If only spells can answer an air/swarm push, try spell even below general threshold.
    auto spell = try_spell(obs, hand, es);
    if (spell) return spell;
    return std::nullopt;
}

bool own_tank_on_field(const Observation& obs) {
    for (const auto& e : obs.entities) {
        if (e.owner != obs.owner || !e.position) continue;
        if (is_tank(e.native_data_global_id.value_or(0), e.name) && own_depth(obs, (*e.position)[1]) > 14500)
            return true;
    }
    return false;
}

bool own_combat_unit_near_bridge(const Observation& obs) {
    for (const auto& e : obs.entities) {
        if (e.owner != obs.owner || !e.position || e.entity_kind == "building") continue;
        double d = own_depth(obs, (*e.position)[1]);
        if (d > 12500 && d < 18500) return true;
    }
    return false;
}

std::optional<cr::Action> try_offense(const Observation& obs, const std::vector<Info>& hand,
                                      const std::vector<EnemyView>& es) {
    double elixir = effective_elixir(obs);
    int game_tick = obs.tick;
    bool late = game_tick > 2400;
    bool double_elixir = obs.elixir_multiplier.value_or(1.0) >= 1.9;

    // Counterpush support: after a defensive unit survives near bridge, spend on support behind it.
    bool friendly_near = false;
    Point friendly_pos{9000, 18000};
    for (const auto& e : obs.entities) {
        if (e.owner != obs.owner || !e.position || e.entity_kind == "building") continue;
        double d = own_depth(obs, (*e.position)[1]);
        if (d > 10500) {
            friendly_near = true;
            friendly_pos = *e.position;
            break;
        }
    }
    bool early_bridge_deck = false;
    for (const auto& info : hand) {
        if (info.id == 26000021 || info.id == 26000036 || info.id == 26000051 ||
            info.id == 26000059 || info.id == 26000058 || info.id == 26000032) {
            early_bridge_deck = true;
        }
    }
    bool offensive_window = late || double_elixir || friendly_near || own_tank_on_field(obs) ||
                             (game_tick > 300 && early_bridge_deck && elixir >= 7.0);

    // Fast cycle decks: once Hog/Ram/Wallbreakers is already crossing, immediately spend a
    // cheap support spell/spirit at the bridge instead of waiting for the generic support gate.
    for (const auto& e : obs.entities) {
        if (e.owner != obs.owner || !e.position || e.entity_kind != "character") continue;
        double d = own_depth(obs, (*e.position)[1]);
        bool fast_core = contains(e.name, "Hog") || contains(e.name, "Ram") ||
                         contains(e.name, "Wallbreaker") || contains(e.name, "BattleRam");
        if (!fast_core || d < 13500 || d > 23500) continue;
        for (const auto& info : hand) {
            if (info.cost > elixir + 0.01 || info.cost > 3 || is_building_id(info.id)) continue;
            int lane = clampi((*e.position)[0] / 1000.0, 2, 15);
            int depth = std::clamp<int>(static_cast<int>(d) - 1800, 10500, 16500);
            Cell desired = own_depth_cell(lane, depth, obs);
            auto legal = best_legal_near(obs, info.slot, desired, 3);
            if (legal) return cr::play(info.slot, (*legal)[0], (*legal)[1]);
        }
    }

    // Place a win condition at bridge or behind a tank.
    const auto* profile = deckprofile::detect(obs);
    std::vector<Info> win_cards;
    for (const auto& info : hand) {
        if (!is_win_condition(info.id, info.name) || info.cost > elixir + 0.01) continue;
        if (is_building_id(info.id) && info.id != 27000002 && info.id != 27000008 && info.id != 27000013) continue;
        if ((info.id == 27000002 || info.id == 27000008) && !offensive_window) continue;
        win_cards.push_back(info);
    }
    std::sort(win_cards.begin(), win_cards.end(), [profile](const Info& a, const Info& b) {
        int pa = profile && (a.id == profile->win || a.id == profile->secondary) ? 2 : 0;
        int pb = profile && (b.id == profile->win || b.id == profile->secondary) ? 2 : 0;
        if (pa != pb) return pa > pb;
        return a.cost < b.cost;
    });
    for (const auto& info : win_cards) {
        Cell target;
        if (info.id == 26000032) {
            // Miner targets a low/full enemy princess tower, rear area.
            const cr::Tower* t = nullptr;
            for (const auto& tw : obs.towers) {
                if (tw.owner == obs.owner || tw.tower_kind.find("princess") == std::string::npos) continue;
                if (tw.hitpoints.value_or(0) <= 0 || !tw.position.has_value()) continue;
                if (!t || tw.hitpoints.value_or(99999) < t->hitpoints.value_or(99999)) t = &tw;
            }
            if (!t || !t->position.has_value()) continue;
            target = abs_to_cell(*t->position);
            target = own_depth_cell(target[0], 25800, obs);
        } else if (info.id == 28000010 || info.id == 28000004) {
            continue; // handled in spell routine
        } else if (info.id == 27000002 || info.id == 27000008) {
            int depth = info.id == 27000008 ? 16800 : 17800;
            target = own_depth_cell(info.id == 27000008 ? 9 : 8, depth, obs);
        } else if (contains(info.name, "Wallbreakers")) {
            int lane = 5;
            if (!es.empty() && es.front().e->position) lane = (*es.front().e->position)[0] < 9000 ? 5 : 12;
            target = own_depth_cell(lane, 14500, obs);
        } else if (info.id == 26000059 || contains(info.name, "RoyalHogs") || contains(info.name, "Ram") ||
                   info.id == 26000021 || contains(info.name, "Hog")) {
            int lane = 5;
            if (!es.empty() && es.front().e->position) lane = (*es.front().e->position)[0] < 9000 ? 5 : 12;
            target = own_depth_cell(lane, 15000, obs);
        } else {
            bool left = true;
            const cr::Tower* enemy_left = nullptr;
            for (const auto& tw : obs.towers) {
                if (tw.owner != obs.owner && tw.tower_kind.find("princess_left") != std::string::npos) enemy_left = &tw;
            }
            if (enemy_left && enemy_left->hitpoints.value_or(1) <= 0) left = false;
            int lane = left ? 5 : 12;
            // Tank goes just behind bridge; if another tank already leads, add support behind.
            int depth = own_tank_on_field(obs) ? 13200 : 15800;
            target = own_depth_cell(lane, depth, obs);
        }
        auto legal = best_legal_near(obs, info.slot, target, 4, 1.0, 1.1);
        if (legal) return cr::play(info.slot, (*legal)[0], (*legal)[1]);
    }

    // Support cards behind a friendly push, or safely in own half at high elixir.
    if (friendly_near || double_elixir || elixir >= 8.2 || (late && elixir >= 6.0)) {
        const Info* best = nullptr;
        double best_s = -1e9;
        Cell best_cell{};
        for (const auto& info : hand) {
            if (is_spell_id(info.id) || is_win_condition(info.id, info.name)) continue;
            if (is_building_id(info.id) && info.id != 27000000 && info.id != 27000006) continue;
            if (info.cost > elixir + 0.01) continue;
            double s = card_power(info) / 500.0;
            if (has_air_attack(info)) s += 1.2;
            if (is_swarm_id(0, info.name)) s += 0.7;
            int lane = 7;
            int depth = friendly_near ? 11200 : 5200;
            if (friendly_near) lane = clampi(friendly_pos[0] / 1000.0, 3, 14);
            if (is_building_id(info.id)) depth = 6200;
            Cell desired = own_depth_cell(lane, depth, obs);
            auto legal = best_legal_near(obs, info.slot, desired, 4);
            if (!legal) continue;
            // Don't overcommit all elixir before an actual threat when early.
            if (!friendly_near && game_tick < 500 && info.cost > 4) s -= 2.0;
            if (s > best_s) { best_s = s; best = &info; best_cell = *legal; }
        }
        if (best && best_s > 0.0)
            return cr::play(best->slot, best_cell[0], best_cell[1]);
    }

    // Early/mid proactive pressure. We should not wait for double elixir with a hand of
    // bridge spam, and should not overbuild passive huts.
    int own_buildings = 0;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner && e.entity_kind == "building") ++own_buildings;
    }
    if (!friendly_near && game_tick > 250 && game_tick < 2600 && elixir >= 7.2) {
        const Info* pressure = nullptr;
        double pressure_score = -1e9;
        Cell pressure_cell{};
        for (const auto& info : hand) {
            if (info.cost > elixir || info.cost > 5) continue;
            if (is_building_id(info.id) || is_spell_id(info.id)) continue;
            double s = 1.0 + card_power(info) / 900.0;
            if (is_win_condition(info.id, info.name)) s += 3.0;
            if (info.cost <= 3) s += 0.7;
            int lane = 5;
            if (!es.empty() && es.front().e->position) lane = (*es.front().e->position)[0] < 9000 ? 5 : 12;
            int depth = is_win_condition(info.id, info.name) ? 14500 : 11500;
            Cell desired = own_depth_cell(lane, depth, obs);
            auto legal = best_legal_near(obs, info.slot, desired, 4);
            if (!legal) continue;
            if (s > pressure_score) { pressure_score = s; pressure = &info; pressure_cell = *legal; }
        }
        if (pressure) return cr::play(pressure->slot, pressure_cell[0], pressure_cell[1]);
    }

    // Passive buildings / collector only with floating elixir and limited existing buildings.
    if ((elixir >= 7.2 || double_elixir) && own_buildings < 2) {
        for (const auto& info : hand) {
            if (!is_building_id(info.id) || info.cost > elixir) continue;
            if (info.id == 27000002 || info.id == 27000008 || info.id == 27000013) continue;
            int depth = info.id == 27000007 ? 3500 : 6000;
            int col = info.id == 27000007 ? 9 : 8;
            Cell c = own_depth_cell(col, depth, obs);
            auto legal = best_legal_near(obs, info.slot, c, 4);
            if (legal) return cr::play(info.slot, (*legal)[0], (*legal)[1]);
        }
    }
    return std::nullopt;
}

std::optional<cr::Action> try_cycle(const Observation& obs, const std::vector<Info>& hand) {
    double elixir = effective_elixir(obs);
    const Info* best = nullptr;
    double best_s = std::numeric_limits<double>::infinity();
    Cell best_cell{};
    for (const auto& info : hand) {
        if (info.cost > elixir || info.cost > 3) continue;
        // Prefer cheap utility that can actually be placed safely.
        int depth = 4500;
        int col = 8;
        if (info.id == 26000010 || info.id == 26000030 || info.id == 26000031 ||
            info.id == 26000084 || info.id == 28000016) {
            col = 8; depth = 5000;
        } else if (is_spell_id(info.id)) {
            // Cycle spells at center own side; may hit advancing units.
            col = 9; depth = 10500;
        } else {
            col = 8; depth = 5200;
        }
        Cell desired = own_depth_cell(col, depth, obs);
        auto legal = best_legal_near(obs, info.slot, desired, 5);
        if (!legal) continue;
        double s = info.cost + (is_spell_id(info.id) ? 0.8 : 0.0);
        if (s < best_s) { best_s = s; best = &info; best_cell = *legal; }
    }
    if (best) return cr::play(best->slot, best_cell[0], best_cell[1]);
    return std::nullopt;
}

void observe_events(const Observation& obs) {
    for (const auto& ev : obs.events) {
        if (!ev.owner.has_value() || *ev.owner == obs.owner) continue;
        if (ev.event_type != "action_executed" && ev.event_type != "card_revealed") continue;
        Id cid = ev.card_id.value_or(0);
        if (cid == 0) {
            if (ev.data.is_null()) continue;
            // Data object may expose card_id in some projections.
            const auto& d = ev.data;
            try {
                if (!d.get("card_id").is_null()) cid = d.get("card_id").as<Id>();
            } catch (...) {}
        }
        if (cid == 0) continue;
        int seq = static_cast<int>(ev.seq);
        auto it = g_state.last_event_seq.find(cid);
        if (it != g_state.last_event_seq.end() && it->second == seq) continue;
        g_state.last_event_seq[cid] = seq;
        auto& k = g_state.seen[cid];
        if (k.tick != obs.tick) { k.tick = obs.tick; k.count += 1; }
    }
}

} // namespace

void init(int seat) {
    g_state = GlobalState{};
    g_state.seat = seat;
}

cr::Action decide(const cr::Observation& obs) {
    observe_events(obs);

    // Avoid queueing another card while one is still pending in this decision window.
    if (!pending_play(obs)) {
        auto hand = hand_infos(obs);
        auto es = enemies(obs);

        // Do not make a blind first play at 6 elixir. Wait for the opponent's opening, then
        // answer or spend the recovered elixir on a planned proactive action.
        if (obs.tick < 100 && effective_elixir(obs) < 8.5 && es.empty()) {
            return cr::wait();
        }

        auto ability = try_ability(obs);
        if (ability) return *ability;

        // Emergency defensive spells/troops dominate all greedy offense.
        auto defense = try_defense(obs, hand, es);
        if (defense) return *defense;

        // Positive expected spell value even without a nearby tower threat.
        auto spell = try_spell(obs, hand, es);
        if (spell) return *spell;

        auto offense = try_offense(obs, hand, es);
        if (offense) return *offense;

        // Avoid full-cap elixir waste by cycling the cheapest legal card.
        if (effective_elixir(obs) >= 9.4 || (obs.elixir_multiplier.value_or(1.0) >= 2.0 &&
                                             effective_elixir(obs) >= 7.5 && es.empty())) {
            auto cycle = try_cycle(obs, hand);
            if (cycle) return *cycle;
        }
    }

    return cr::wait();
}
