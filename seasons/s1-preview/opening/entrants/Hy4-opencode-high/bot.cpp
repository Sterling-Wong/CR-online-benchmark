// S1 hand-written C++ bot: elixir-aware counter-play engine.
// Reads the public observation, tracks opponent elixir / card cycle / incoming plays,
// evaluates every legal (slot, cell) pair with a unified value model
// (defense, offense, spells, tempo) and plays the best candidate.
#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using cr::Id;

constexpr double kRiver = 16000.0;

// ---------------------------------------------------------------- utilities
template<class T>
std::optional<T> jget(const cr::Json& j, std::string_view key) {
    const auto& v = j.get(key);
    if (v.is_null()) return std::nullopt;
    try { return v.as<T>(); } catch (...) { return std::nullopt; }
}
double clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
double gauss(double d, double sigma) { return std::exp(-0.5 * (d / sigma) * (d / sigma)); }
double dist(int ax, int ay, int bx, int by) { return std::hypot(ax - bx, ay - by); }
bool has_id(std::initializer_list<Id> ids, Id id) {
    for (Id x : ids) if (x == id) return true;
    return false;
}

// ---------------------------------------------------------------- persistent state
struct Incoming {
    Id card = 0;
    int x = 9000, y = 16000, tick = 0;
    double cost = 0;
};
struct State {
    int seat = 0;
    double enemy_elixir = 6.0;
    int last_tick = 0;
    double last_elapsed = 0.0;
    std::vector<std::string> seen_events;
    std::vector<Incoming> incoming;
    std::vector<Id> known_enemy_cards;
    Id last_card = 0;
    int last_card_tick = -1000;
    int last_x = 0, last_y = 0;
    Id last_ability = 0;
    int last_ability_tick = -1000;
    int our_plays = 0;
    std::map<Id, int> enemy_hp;   // last publicly visible enemy HP (hidden HP is common)
};
State G;

// ---------------------------------------------------------------- card view
struct Unit;
struct CardView {
    const cr::cards::Card* card = nullptr;
    const cr::cards::Stats* st = nullptr;
    Id id = 0;
    double cost = 0;
    int form = 0;
    bool spell = false, building = false, troop = false;
    bool air = false, splash = false, targets_air = false, targets_ground = false;
    bool targets_buildings = false, buildings_only = false;
    int count = 1, dmg = 0, hit_ms = 1200, range = 1200, speed = 60, hp = 0;
    int crown_dmg = 0, radius = 2500;
    double dps = 0;
    bool win = false, tank = false, siege = false, tower_spell = false;
    bool spawn_spell = false, spawner = false, cycle = false, support = false;
    bool can_hit(const Unit& e) const;
};

struct Unit {
    int x = 0, y = 0;
    double oy = 0;
    int hp = 0, maxhp = 0;
    int dmg = 0, hit_ms = 1200, range = 1200, speed = 60;
    bool air = false, splash = false, buildings_only = false, is_building = false;
    double threat = 0, cost = 0.5;
    std::string name;
    Id id = 0;
};

bool CardView::can_hit(const Unit& e) const {
    if (e.air && !targets_air) return false;
    if (!e.air && !targets_ground) return false;
    if (e.is_building && !targets_buildings) return false;
    return true;
}

CardView make_card(const cr::Observation& obs, int slot) {
    CardView c;
    const auto& p = obs.placements[slot];
    if (!p) return c;
    c.id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
    c.form = p->form_code.value_or(0);
    c.cost = p->effective_cost.value_or(4.0);
    c.card = cr::cards::find(c.id);
    if (!c.card) return c;
    c.st = cr::cards::find_stats(c.card->id, c.form);
    if (!c.st) c.st = &c.card->stats;
    c.spell = c.card->kind == cr::cards::Kind::spell;
    c.building = c.card->kind == cr::cards::Kind::building;
    c.troop = c.card->kind == cr::cards::Kind::troop;
    c.air = c.st->flying.value_or(false);
    c.splash = c.st->splash.value_or(false);
    c.targets_air = c.st->targets_air.value_or(c.st->range.value_or(0) >= 3000);
    c.targets_ground = c.st->targets_ground.value_or(true);
    c.targets_buildings = c.st->targets_buildings.value_or(true);
    c.buildings_only = c.st->buildings_only.value_or(false);
    c.count = c.st->count.value_or(1);
    c.dmg = c.st->ranked_damage.value_or(0);
    c.hit_ms = c.st->hit_speed_ms.value_or(1200);
    if (c.hit_ms <= 0) c.hit_ms = 1200;
    c.range = c.st->range.value_or(1200);
    c.speed = c.st->move_speed.value_or(60);
    c.hp = c.st->ranked_hitpoints.value_or(0) * c.count;
    c.crown_dmg = c.card->ranked_crown_damage;
    c.radius = c.st->spell_radius.value_or(2500);
    c.dps = c.dmg * c.count * 1000.0 / c.hit_ms;
    if (c.spell) {
        c.spawn_spell = has_id({28000004, 28000010, 28000018, 28000015}, c.id);
    }
    // Cards that can be dropped straight onto an enemy tower.
    c.tower_spell = has_id({28000004, 28000010, 26000032}, c.id);
    if (c.troop || c.building) {
        c.win = c.buildings_only || has_id({
            26000003, 26000006, 26000009, 26000021, 26000024, 26000029, 26000032,
            26000036, 26000051, 26000056, 26000058, 26000059, 26000060, 26000067,
            26000107}, c.id);
        c.tank = has_id({26000003, 26000009, 26000029, 26000060, 26000067,
                         26000004, 26000020, 26000055, 26000047}, c.id);
        c.siege = has_id({27000008, 27000002}, c.id);
        c.spawner = has_id({27000001, 27000009, 27000007, 27000012,
                            27000013, 27000010, 27000005}, c.id);
        c.cycle = c.cost <= 2.0;
        c.support = !c.win && !c.tank && !c.siege && !c.spawner;
    }
    return c;
}

// Elixir invested in one body of a named unit (card cost / spawn count).
double body_cost(std::string_view name) {
    for (const auto& c : cr::cards::s2_cards)
        if (c.stats.unit == name)
            return (double)c.base_cost / std::max(1, c.stats.count.value_or(1));
    for (const auto& v : cr::cards::variants) {
        if (v.stats.unit != name) continue;
        const cr::cards::Card* c = cr::cards::find(v.base_id);
        if (c) return (double)c->base_cost / std::max(1, v.stats.count.value_or(1));
    }
    return 0.45;  // derived / summoned body
}

Unit make_unit(const cr::Observation& obs, const cr::Entity& e) {
    Unit u;
    u.id = e.entity_id;
    u.name = e.name;
    u.x = e.position ? (*e.position)[0] : 9000;
    u.y = e.position ? (*e.position)[1] : 16000;
    u.oy = obs.own_y(u.y);
    u.is_building = e.entity_kind == "building";
    u.air = cr::cards::airborne(e.name);
    const cr::cards::Stats* st = cr::cards::find_by_unit(e.name);
    // Enemy hitpoints are frequently masked (null/0) in the public view; fall back
    // to the catalog's level-16 body HP and remember the last visible value.
    int known = e.hitpoints.value_or(0);
    if (known <= 0) {
        const int full = st ? st->ranked_hitpoints.value_or(0) : 0;
        const auto it = G.enemy_hp.find(e.entity_id);
        known = it != G.enemy_hp.end() ? it->second : (full > 0 ? full : 800);
    } else {
        G.enemy_hp[e.entity_id] = known;
    }
    u.hp = known;
    const int catalog_hp = st ? st->ranked_hitpoints.value_or(0) : 0;
    u.maxhp = e.max_hitpoints.value_or(std::max(known, catalog_hp));
    if (st) {
        u.dmg = st->ranked_damage.value_or(0);
        u.hit_ms = st->hit_speed_ms.value_or(1200);
        u.range = st->range.value_or(1200);
        u.speed = st->move_speed.value_or(60);
        u.splash = st->splash.value_or(false);
        u.buildings_only = st->buildings_only.value_or(false);
    } else {
        u.dmg = std::max(30, u.maxhp / 12);
        if (u.maxhp == 0) u.maxhp = 800;
        u.hit_ms = 1200;
        u.range = u.air ? 2500 : 1000;
        u.speed = 60;
        const std::string& n = e.name;
        if (n.find("Golem") != std::string::npos || n.find("Giant") != std::string::npos
            || n.find("Lava") != std::string::npos || n.find("Pekka") != std::string::npos
            || n.find("Hog") != std::string::npos || n.find("Balloon") != std::string::npos
            || n.find("Ram") != std::string::npos || n.find("Wallbreaker") != std::string::npos)
            u.buildings_only = true;
    }
    if (u.hit_ms <= 0) u.hit_ms = 1200;
    if (u.is_building) u.buildings_only = false;
    u.cost = body_cost(e.name);
    // Denying the opponent's committed elixir is the core defensive currency.
    u.threat = u.cost * (1.0 + (u.buildings_only ? 0.35 : 0.0) + (u.air ? 0.1 : 0.0));
    return u;
}

// ---------------------------------------------------------------- context
struct Ctx {
    const cr::Observation& obs;
    std::vector<Unit> enemies, friends;
    double our = 0, their = 6, mult = 1, pressure = 0, visible_threat = 0, imminent = 0;
    int elapsed = 0, weak_x = 3500, weak_tower_x = 3500;
    bool overtime = false, defense_mode = false;
    double weak_tower_hp = 1e9;
    bool has_tank = false;
    int tank_x = 9000;
    double tank_oy = 0, friend_push = 0;
    int push_x = 9000;
    bool enemy_splash_near = false;
};

Ctx build_ctx(const cr::Observation& obs) {
    Ctx c{obs};
    c.our = obs.effective_elixir.value_or(obs.own_player().elixir_exact.value_or(0));
    c.their = G.enemy_elixir;
    c.mult = obs.elixir_multiplier.value_or(1.0);
    c.elapsed = obs.elapsed_ms.value_or(0);
    c.overtime = obs.phase == "overtime" || c.elapsed > 178000;

    for (const auto& e : obs.entities) {
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (!e.position) continue;
        if (e.owner == obs.owner) {
            Unit u = make_unit(obs, e);
            c.friends.push_back(u);
            if (u.hp > 3000 && (u.buildings_only || u.oy > 9000) && u.oy < 22000) {
                if (!c.has_tank || u.oy > c.tank_oy) {
                    c.has_tank = true;
                    c.tank_x = u.x;
                    c.tank_oy = u.oy;
                }
            }
            if (u.oy > 17000) {
                c.friend_push += u.threat;
                c.push_x = u.x;
            }
        } else {
            Unit u = make_unit(obs, e);
            c.enemies.push_back(u);
            const double urg = clamp((19000 - u.oy) / 8000.0, 0.0, 1.6);
            if (u.oy < 20000) c.visible_threat += u.threat * urg;
            if (u.oy < 15500) c.imminent += u.threat * urg;   // crossed into our half
            if (u.splash && u.oy < 18000) c.enemy_splash_near = true;
        }
    }
    for (const auto& t : obs.towers) {
        if (t.owner == obs.owner || !t.position || t.hitpoints.value_or(0) <= 0) continue;
        if (t.tower_kind == "princess_left" || t.tower_kind == "princess_right") {
            const int hp = t.hitpoints.value_or(0);
            if (hp > 0 && hp < c.weak_tower_hp) {
                c.weak_tower_hp = hp;
                c.weak_tower_x = (*t.position)[0];
            }
        }
    }
    c.weak_x = c.weak_tower_x < 9000 ? 3500 : 14500;
    if (c.weak_tower_hp > 1e8) c.weak_x = 3500;

    // Predicted pressure from recently revealed opponent plays (before entities appear).
    double incoming = 0;
    for (const auto& in : G.incoming) {
        if (obs.tick - in.tick > 240) continue;   // 12 s
        const double oy = obs.own_y(in.y);
        const double urg = clamp((26000 - oy) / 15000.0, 0.1, 1.0);
        incoming += in.cost * 0.55 * urg * std::max(0.0, 1.0 - (obs.tick - in.tick) / 300.0);
    }
    c.pressure = std::max(c.imminent, incoming * 0.6);
    c.defense_mode = c.imminent > 1.0 || incoming > 2.0;
    return c;
}

// ---------------------------------------------------------------- scoring
double cost_penalty(const Ctx& c, const CardView& card) {
    double p = (c.defense_mode ? 0.7 : 0.5) * card.cost;
    if (c.our < card.cost + 1.0) p += 0.35;
    if (card.cost >= 5 && c.their > c.our + 2.0) p += 0.7;
    return p;
}

double defense_score(const CardView& card, int cx, int cy, const Ctx& ctx) {
    if (card.spell || card.buildings_only) return 0;
    double total = 0;
    const double reach = card.range > 0 ? card.range : 1200;
    const double cy_own = ctx.obs.own_y(cy);
    // Spawner / no-damage buildings still defend: they absorb a push and release a body.
    const double dps = card.building && card.dps == 0 ? 300.0 : card.dps;
    const double hp = card.building && card.dps == 0 ? 2200.0 : card.hp;
    const int count = card.building && card.dps == 0 ? 1 : card.count;
    for (const Unit& e : ctx.enemies) {
        if (!card.can_hit(e)) continue;
        const double d = dist(cx, cy, e.x, e.y);
        double pos;
        if (card.building) {
            pos = gauss(d, std::max(3500.0, reach * 0.9));
        } else if (reach <= 1900) {
            pos = gauss(d, 3200);
            if (cy_own > e.oy + 1500) pos *= 0.55;
        } else {
            const double ideal = std::min(reach * 0.75, 5000.0);
            pos = 1.0 / (1.0 + std::abs(d - ideal) / 2600.0);
            if (cy_own > e.oy + 2000) pos *= 0.5;
        }
        // Intercept where the threat will be after deployment (~1.2 s).
        if (cy_own > kRiver) pos *= 0.3;
        const double pred_oy = e.oy - e.speed * 1000.0 / 60.0 * 1.2;
        const int pred_y = ctx.obs.owner == 0 ? (int)pred_oy : (int)(32000 - pred_oy);
        pos *= 0.65 + 0.35 * gauss(dist(cx, cy, e.x, pred_y), 3000);
        const double eff = std::min(1.0, dps * 4.0 / std::max(1.0, (double)e.hp));
        double surv = std::min(1.0, hp / std::max(1.0, e.dmg * 1000.0 / e.hit_ms * 3.0));
        if (count >= 3 && (e.splash || ctx.enemy_splash_near)) surv *= 0.4;
        // Fragile cards must not be dropped inside an enemy's attack envelope.
        const double body_hp = hp / std::max(1, count);
        if (card.range > 3000 && d < 2500) surv *= 0.6;
        if (body_hp < 1200 && d < std::max(1500.0, (double)e.range)) surv *= 0.6;
        if (card.splash && ctx.enemies.size() >= 4) surv *= 1.15;
        const double urg = clamp((19000 - e.oy) / 8000.0, 0.0, 1.6);
        double val = e.threat * eff * surv * pos * urg * 1.5;
        if (e.buildings_only) val *= 1.3;
        // Classic centre pull: drag building-only win conditions off the lane so
        // both princess towers get to shoot them.
        if (e.buildings_only) {
            const int centre_y = ctx.obs.owner == 0 ? 10500 : 21500;
            val *= 1.0 + 0.55 * gauss(dist(cx, cy, 9000, centre_y), 4200);
        }
        if (card.building && e.buildings_only) {
            const double ideal_x = e.x < 9000 ? 8500 : 9500;
            const int iy = ctx.obs.owner == 0 ? 10500 : 21500;
            val += e.threat * (0.7 + 0.9 * gauss(dist(cx, cy, ideal_x, iy), 4500)) * urg * 1.3;
        }
        total += val;
    }
    return std::min(total, 18.0) * (ctx.defense_mode ? 1.6 : 0.3);
}

double offense_score(const CardView& card, int cx, int cy, const Ctx& ctx) {
    if (card.spell && !card.spawn_spell && !card.tower_spell) return 0;
    const double oy = ctx.obs.own_y(cy);
    const double pressure_mult = clamp(1.0 - ctx.pressure / 8.0, 0.06, 1.0);
    const double adv = clamp(ctx.our - ctx.their, -6, 6);
    const double invest = clamp((ctx.our - 5.5) / 3.5, 0.0, 1.3);
    const double phase = ctx.mult >= 2.0 ? 1.15 : 1.0;
    double base = 0, pos = 0;

    if (card.tower_spell || (card.spawn_spell && has_id({28000004, 28000010}, card.id))) {
        base = (card.id == 28000010 ? 4.6 : 4.2) * (1 + adv * 0.06) * invest * pressure_mult * phase;
        pos = gauss(std::hypot(std::abs(cx - ctx.weak_x), oy - 25500), 4500);
        if (oy < 19000) pos *= 0.15;
        if (card.id == 28000010 && ctx.has_tank && ctx.tank_oy > 18000) base *= 1.25;
    } else if (card.win && !card.tank && !card.siege) {
        base = 4.0 * (1 + adv * 0.07) * invest * pressure_mult * phase;
        pos = gauss(std::hypot(std::abs(cx - ctx.weak_x) * 0.8, oy - 15400), 4200);
        if (oy > 17000) pos *= 0.3;
    } else if (card.tank) {
        base = 3.1 * (1 + adv * 0.07) * invest * pressure_mult * phase;
        pos = gauss(std::hypot(std::abs(cx - (ctx.weak_x < 9000 ? 4500 : 13500)) * 0.7, oy - 3500), 4500);
    } else if (card.siege) {
        base = 3.8 * invest * pressure_mult * phase;
        pos = gauss(std::hypot(std::abs(cx - ctx.weak_x) * 0.9, oy - 14500), 3500);
    } else if (card.spawner || card.building) {
        base = 1.6 * invest * pressure_mult;
        pos = gauss(std::hypot(cx - 9000, oy - 10500), 4000);
    } else if (card.spawn_spell) {
        base = 1.5 * pressure_mult;
        pos = gauss(std::hypot(cx - ctx.weak_x, oy - 24000), 6000);
        for (const Unit& e : ctx.enemies)
            if (e.oy < 16000 && dist(cx, cy, e.x, e.y) < 3500) pos += 0.4;
    } else if (card.support) {
        base = (ctx.friend_push > 0 ? 2.4 : 1.9) * invest * pressure_mult * phase;
        if (ctx.has_tank) {
            pos = gauss(std::hypot(cx - ctx.tank_x, oy - (ctx.tank_oy - 3500)), 4200);
        } else {
            pos = gauss(std::hypot(cx - (ctx.weak_x < 9000 ? 4500 : 13500), oy - 4500), 4500);
        }
        if (oy > 17000) pos *= 0.4;
    }
    if (card.cycle && ctx.our >= 9.2 && !card.win) {
        base += 0.8;
        pos = std::max(pos, gauss(std::hypot(cx - 9000, oy - 4000), 6000));
    }
    if (ctx.friend_push > 0 && std::abs(cx - ctx.push_x) < 5000) base *= 1.12;
    if (ctx.our < card.cost + 1.5) base *= 0.5;
    // Never start a speculative attack while a real push is incoming.
    if (ctx.defense_mode) base *= 0.12;
    return base * pos;
}

double spell_score(const CardView& card, int cx, int cy, const Ctx& ctx) {
    if (!card.spell || card.spawn_spell || card.tower_spell) return 0;
    const double radius = card.radius > 0 ? card.radius : 2500;
    double val = 0;
    int hits = 0, troop_hits = 0;
    std::array<double, 3> top{0, 0, 0};
    double dmg = card.dmg;
    if (card.id == 28000009) dmg = 700;
    if (card.id == 28000014) dmg = 400;
    if (card.id == 28000012) dmg = 60;
    if (card.id == 28000005) dmg = 237;
    if (card.id == 28000002) dmg = 0;
    const bool lightning = card.id == 28000007;
    for (const Unit& e : ctx.enemies) {
        if (dist(cx, cy, e.x, e.y) > radius) continue;
        const double frac = std::min(1.0, dmg / std::max(1.0, (double)e.hp));
        double v = e.threat * frac * 0.85;
        if (e.hp <= dmg && dmg > 0) v += e.threat * 0.45;
        if (card.id == 28000005) v += e.threat * 0.55;
        if (card.id == 28000012) v += e.threat * 0.45;
        if (card.id == 28000014 && e.is_building) v += 2.0;
        if (lightning) {
            int idx = 0;
            while (idx < 3 && top[idx] > v) ++idx;
            if (idx < 3) {
                for (int k = 2; k > idx; --k) top[k] = top[k - 1];
                top[idx] = v;
            }
        } else val += v;
        ++hits;
        if (!e.is_building) ++troop_hits;
        if (e.oy < 16000) val += 0.0;  // urgency multiplier applied below
    }
    if (lightning) val = top[0] + top[1] + top[2];
    if (troop_hits >= 3 && !lightning) val += 0.35 * (troop_hits - 2);
    if (card.id == 28000005 || card.id == 28000012) {
        for (const Unit& e : ctx.enemies)
            if (e.oy < 12000 && dist(cx, cy, e.x, e.y) < radius) val += 0.6;
        if (card.id == 28000012 && ctx.obs.own_y(cy) < 6000 && std::abs(cx - 9000) < 4000)
            val += 1.2;
    }
    if (card.id == 28000002) {
        int n = 0;
        for (const Unit& f : ctx.friends)
            if (dist(cx, cy, f.x, f.y) < radius && f.oy > 14000) ++n;
        val += 1.6 * std::min(n, 4);
        if (n == 0) val -= 1.5;
    }
    for (const Unit& e : ctx.enemies)
        if (e.oy < 16000 && dist(cx, cy, e.x, e.y) < radius && troop_hits > 0) { val *= 1.35; break; }
    if (card.crown_dmg > 0) {
        for (const auto& t : ctx.obs.towers) {
            if (t.owner == ctx.obs.owner || !t.position || t.hitpoints.value_or(0) <= 0) continue;
            if (dist(cx, cy, (*t.position)[0], (*t.position)[1]) > radius * 0.95) continue;
            val += card.crown_dmg * (ctx.overtime ? 0.006 : 0.0035);
            const int hp = t.hitpoints.value_or(0);
            if (hp <= card.crown_dmg) val += (t.tower_kind == "king" ? 12.0 : 7.0);
            if (hp < 1800) val += 1.2;
        }
        if (troop_hits == 0 && !ctx.overtime && card.cost >= 3) val -= 2.2;
        if (troop_hits == 0 && ctx.defense_mode) val -= 1.5;
    }
    // Ignore spells that hit only a spawner building while defending.
    if (ctx.defense_mode && troop_hits == 0) val *= 0.3;
    return val;
}

int obs_tick_since_ability(const Ctx& ctx) { return ctx.obs.tick - G.last_ability_tick; }

double ability_score(const cr::Ability& a, const Ctx& ctx) {
    const cr::Entity* src = nullptr;
    for (const auto& e : ctx.obs.entities)
        if (e.entity_id == a.source_entity) { src = &e; break; }
    if (!src || !src->position) return -10;
    const int x = (*src->position)[0], y = (*src->position)[1];
    const double oy = ctx.obs.own_y(y);
    int near_enemy = 0;
    double enemy_w = 0;
    for (const Unit& e : ctx.enemies)
        if (dist(x, y, e.x, e.y) < 6000) { ++near_enemy; enemy_w += e.threat; }
    int near_friend = 0;
    for (const Unit& f : ctx.friends)
        if (dist(x, y, f.x, f.y) < 5000) ++near_friend;
    double score = -10;
    if (near_enemy >= 1) score = 0.4 + 0.4 * enemy_w + 0.2 * near_enemy;
    if (oy > 20000) score += 0.9 + 0.25 * near_friend;
    if (near_enemy >= 3) score += 1.0;
    if (ctx.our < a.elixir_cost.value_or(2) + 2.5) score -= 2.0;
    if (ctx.defense_mode && oy < 13000) score += 0.7;
    score -= 0.45 * a.elixir_cost.value_or(2);
    if (!a.ability_id.empty() && obs_tick_since_ability(ctx) < 100) score -= 3.0;
    return score;
}

// ---------------------------------------------------------------- main decision
cr::Action decide_impl(const cr::Observation& obs) {
    const double elapsed = obs.elapsed_ms.value_or(obs.tick * 50.0);
    const double mult = obs.elixir_multiplier.value_or(1.0);
    if (G.last_tick == 0) { G.last_elapsed = elapsed; G.last_tick = obs.tick; }
    const double dt = clamp(elapsed - G.last_elapsed, 0.0, 1000.0);
    G.enemy_elixir = std::min(10.0, G.enemy_elixir + dt / 2800.0 * mult);
    G.last_elapsed = elapsed;
    G.last_tick = obs.tick;

    for (const auto& ev : obs.events) {
        if (!ev.card_id) continue;
        const bool executed = ev.event_type == "action_executed";
        const bool revealed = ev.event_type == "action_position_revealed";
        if (!executed && !revealed) continue;
        const auto kind = jget<std::string>(ev.data, "kind");
        if (executed && kind != "play_card") continue;
        const auto native = jget<std::string>(ev.data, "native_event_id");
        if (native && std::find(G.seen_events.begin(), G.seen_events.end(), *native) != G.seen_events.end())
            continue;
        if (native) {
            G.seen_events.push_back(*native);
            if (G.seen_events.size() > 64) G.seen_events.erase(G.seen_events.begin());
        }
        if (ev.owner.value_or(-1) != obs.owner) {
            if (executed) {
                const cr::cards::Card* card = cr::cards::find(*ev.card_id);
                double cost = card ? card->base_cost : 3.0;
                if (*ev.card_id == 28000006) cost += 1;
                G.enemy_elixir = std::max(0.0, G.enemy_elixir - cost);
                if (std::find(G.known_enemy_cards.begin(), G.known_enemy_cards.end(), *ev.card_id)
                    == G.known_enemy_cards.end())
                    G.known_enemy_cards.push_back(*ev.card_id);
            }
            if (ev.position && *ev.card_id < 28000000) {  // troop / building play
                bool found = false;
                for (auto& in : G.incoming)
                    if (in.card == *ev.card_id && std::abs(in.tick - ev.tick) < 30) {
                        in.x = (*ev.position)[0]; in.y = (*ev.position)[1]; found = true; break;
                    }
                if (!found) {
                    const cr::cards::Card* card = cr::cards::find(*ev.card_id);
                    G.incoming.push_back({*ev.card_id, (*ev.position)[0], (*ev.position)[1],
                                          ev.tick, card ? (double)card->base_cost : 3.0});
                }
            }
        } else if (executed) {
            G.last_card = *ev.card_id;
            G.last_card_tick = obs.tick;
            G.last_x = ev.position ? (*ev.position)[0] : 9000;
            G.last_y = ev.position ? (*ev.position)[1] : 16000;
            ++G.our_plays;
        }
    }
    if (G.incoming.size() > 24) G.incoming.erase(G.incoming.begin(), G.incoming.begin() + (G.incoming.size() - 24));
    for (const auto& p : obs.pending_actions)
        if (p.kind == "play_card" || p.kind == "activate_ability") return cr::wait();

    Ctx ctx = build_ctx(obs);
    // Drop stale HP guesses for entities that left the board.
    std::map<Id, int> live_hp;
    for (const auto& e : obs.entities) {
        if (e.owner == obs.owner) continue;
        const auto it = G.enemy_hp.find(e.entity_id);
        if (it != G.enemy_hp.end()) live_hp[e.entity_id] = it->second;
    }
    G.enemy_hp.swap(live_hp);

    // Ability buttons: require a real fight and a margin over ordinary plays.
    double best = ctx.defense_mode ? 0.7 : 0.25;
    std::optional<cr::Action> action;
    const auto& me = obs.own_player();
    for (const auto& a : me.abilities) {
        if (!a.available.value_or(false) || !a.elixir_cost || *a.elixir_cost > ctx.our) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), a.source_entity)
            == obs.ability_sources.end()) continue;
        const double s = ability_score(a, ctx);
        if (s > best + 0.6) {
            best = s - 0.6;
            action = cr::activate_ability(a.source_entity, a.ability_id);
            G.last_ability_tick = obs.tick;
            G.last_ability = a.source_entity;
        }
    }

    const double overflow = ctx.our >= 9.7 ? 0.45 : 0.0;
    double threshold = best;
    if (ctx.our >= 9.5 && !action) { best = -0.35; threshold = -0.35; }
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!obs.hand_slots[slot] || !obs.placements[slot]) continue;
        CardView card = make_card(obs, slot);
        if (!card.card || card.cost > ctx.our + 1e-6) continue;
        for (int row = 0; row < cr::rows; ++row) {
            for (int col = 0; col < cr::columns; ++col) {
                if (!obs.is_legal_cell(slot, col, row)) continue;
                const int cx = col * 1000 + 500, cy = row * 1000 + 500;
                double s = card.spell
                    ? spell_score(card, cx, cy, ctx) + offense_score(card, cx, cy, ctx)
                    : defense_score(card, cx, cy, ctx) + offense_score(card, cx, cy, ctx);
                s -= cost_penalty(ctx, card);
                s += overflow;
                if (card.id == G.last_card && obs.tick - G.last_card_tick < 40
                    && std::abs(cx - G.last_x) < 2500 && std::abs(cy - G.last_y) < 2500)
                    s -= 1.5;
                if (ctx.mult >= 2.0) s += 0.15;
                // Cheap cycle is allowed when overflowing, even in defense mode.
                if (s > threshold && s > best) { best = s; action = cr::play(slot, col, row); }
            }
        }
    }
    if (action) G.last_ability = 0;
    return action ? *action : cr::wait();
}

}  // namespace

void init(int seat) {
    G = State{};
    G.seat = seat;
}

cr::Action decide(const cr::Observation& observation) {
    return decide_impl(observation);
}
