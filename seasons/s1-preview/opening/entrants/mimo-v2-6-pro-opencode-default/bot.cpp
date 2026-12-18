// S1 hand-written C++20 bot.
//
// Architecture:
//   1. World model   : towers / units / threat scoring, enemy elixir estimation.
//   2. Defense       : pull buildings, counter-picks (anti-air / splash / chump),
//                      placement rules per threat type.
//   3. Offense       : win-condition detection (tank back / fast bridge / direct
//                      tower harass), counter-push support.
//   4. Spells        : cluster value, tower chip, finishers, end-game cycling.
//   5. Resource play : elixir leak prevention, abilities, overtime / tiebreak rules.

#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

using cr::Cell;
using cr::Id;
using cr::Point;

constexpr int kBoardW = 18000;
constexpr int kBoardH = 32000;
constexpr int kRiverRelY = 16000;
constexpr int kBridgeRelY = 15500;

inline int iabs(int v) { return v < 0 ? -v : v; }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------------------------------------------------------------------------
// Static card knowledge
// ---------------------------------------------------------------------------

struct CardInfo {
    bool valid = false;
    Id id = 0;
    int slot = -1;
    double cost = 0;
    int form = 0;
    bool is_spell = false;
    bool is_building = false;
    bool buildings_only = false;  // win condition: ignores troops
    bool can_hit_air = false;
    bool splash = false;
    bool flying = false;
    int dps = 0;          // total for all bodies
    int hp = 0;           // total for all bodies
    int dmg = 0;          // per hit / per spell tick
    int range = 0;
    int speed = 0;
    int spell_radius = 0;
    int crown_damage = 0; // spell damage vs crown towers
    int count = 1;
    bool win_condition = false;
    bool small_spell = false;
    bool medium_spell = false;
    bool heavy_spell = false;
};

int dps_of(const cr::cards::Stats& st, int count) {
    int dmg = st.ranked_damage.value_or(st.base_damage.value_or(0));
    int hit = st.hit_speed_ms.value_or(1000);
    if (hit <= 0) hit = 1000;
    return static_cast<int>(1LL * dmg * 1000 / hit) * std::max(1, count);
}

CardInfo make_card_info(const cr::Observation& obs, int slot) {
    CardInfo ci;
    if (slot < 0 || slot >= cr::hand_size || !obs.hand_slots[slot]) return ci;
    const auto& pl = obs.placements[slot];
    if (!pl || !pl->visible_card_id) return ci;

    ci.valid = true;
    ci.slot = slot;
    ci.id = *pl->visible_card_id;
    ci.form = pl->form_code.value_or(0);
    const auto* base = cr::cards::find(ci.id);
    const auto* st = cr::cards::find_stats(ci.id, ci.form);
    ci.cost = pl->effective_cost.value_or(base ? base->base_cost : 3);

    if (base) {
        ci.is_spell = base->kind == cr::cards::Kind::spell;
        ci.is_building = base->kind == cr::cards::Kind::building;
        ci.crown_damage = base->ranked_crown_damage;
    }
    if (st) {
        ci.count = std::max(1, st->count.value_or(1));
        ci.can_hit_air = st->targets_air.value_or(false);
        ci.splash = st->splash.value_or(false);
        ci.flying = st->flying.value_or(false);
        ci.buildings_only = st->buildings_only.value_or(false);
        ci.range = st->range.value_or(0);
        ci.speed = st->move_speed.value_or(0);
        ci.dmg = st->ranked_damage.value_or(st->base_damage.value_or(0));
        ci.spell_radius = st->spell_radius.value_or(0);
        ci.hp = st->ranked_hitpoints.value_or(st->base_hitpoints.value_or(0)) * ci.count;
        ci.dps = dps_of(*st, ci.count);
    }
    if (ci.is_spell) {
        ci.small_spell = ci.cost <= 2.0;
        ci.medium_spell = ci.cost > 2.0 && ci.cost <= 4.0;
        ci.heavy_spell = ci.cost > 4.0;
        ci.buildings_only = false;
    }
    // Win conditions: buildings-only troops and direct tower harass spells / siege.
    ci.win_condition = ci.buildings_only ||
                       ci.id == 28000004 /*GoblinBarrel*/ || ci.id == 28000010 /*Graveyard*/ ||
                       ci.id == 26000032 /*Miner*/ || ci.id == 27000008 /*Xbow*/ ||
                       ci.id == 27000002 /*Mortar*/ || ci.id == 27000013 /*GoblinDrill*/;
    return ci;
}

// ---------------------------------------------------------------------------
// Dynamic units
// ---------------------------------------------------------------------------

struct Unit {
    Id eid = 0;
    int owner = 0;
    std::string name;
    bool air = false;
    bool buildings_only = false;
    bool can_hit_air = true;
    bool splash = false;
    bool is_building = false;
    bool deploying = false;
    int hp = 0;
    int max_hp = 0;
    int dps = 0;
    int range = 0;
    int speed = 0;
    int rel_x = 0;
    int rel_y = 0;
};

Unit make_unit(const cr::Observation& obs, const cr::Entity& e) {
    Unit u;
    u.eid = e.entity_id;
    u.owner = e.owner;
    u.name = e.name;
    u.is_building = e.entity_kind == "building";
    u.air = cr::cards::airborne(e.name);
    if (e.position) {
        u.rel_x = (*e.position)[0];
        u.rel_y = obs.own_y((*e.position)[1]);
    }
    u.hp = e.hitpoints.value_or(0) + e.shield.value_or(0);
    u.max_hp = e.max_hitpoints.value_or(u.hp);
    if (e.deployment_runtime) {
        const auto& d = *e.deployment_runtime;
        u.deploying = !d.complete.value_or(true) && d.phase == "deploying";
    }
    const auto* st = cr::cards::find_by_unit(e.name);
    if (st) {
        u.buildings_only = st->buildings_only.value_or(false);
        u.can_hit_air = st->targets_air.value_or(false);
        u.splash = st->splash.value_or(false);
        u.dps = dps_of(*st, std::max(1, st->count.value_or(1)));
        u.range = st->range.value_or(600);
        u.speed = st->move_speed.value_or(60);
    } else {
        // Spawned / shared-name bodies: modest generic values.
        u.dps = 200;
        u.range = 600;
        u.speed = 60;
    }
    return u;
}

struct TowerV {
    Id eid = 0;
    int owner = 0;
    int rel_x = 0;
    int rel_y = 0;
    int hp = 0;
    int max_hp = 1;
    bool alive = false;
    bool king = false;
};

// ---------------------------------------------------------------------------
// Match state
// ---------------------------------------------------------------------------

struct MatchState {
    int seat = 0;
    int last_tick = 0;
    double enemy_elixir = 5.0;
    std::map<std::tuple<int, int, Id>, bool> seen_enemy_plays;
    int last_attack_lane = 0;  // 0 left, 1 right
    int debug_budget = 0;
};

MatchState g;

int lane_of_x(int rel_x) { return rel_x < 9000 ? 0 : 1; }

// ---------------------------------------------------------------------------
// World snapshot built every decision
// ---------------------------------------------------------------------------

struct World {
    std::vector<Unit> mine;
    std::vector<Unit> enemy;
    std::vector<TowerV> my_towers;
    std::vector<TowerV> enemy_towers;
    double elixir = 0;
    double enemy_elixir = 0;
    int elapsed_ms = 0;
    int remaining_ms = 0;
    int multiplier_step = 0;  // 1 single, 2 double, 3 triple
    bool overtime = false;
    bool tiebreak = false;
    bool normal = true;
    int my_crowns = 0;
    int enemy_crowns = 0;

    // Aggregates
    double threat_score = 0;      // total incoming pressure
    int threat_lane = 0;
    double lane_threat[2] = {0, 0};
    bool tower_under_attack = false;
    bool my_tower_chip = false;
    double my_battle_value = 0;   // surviving push value on enemy side
    double enemy_elixir_est = 0;
};

const TowerV* tower_by(const std::vector<TowerV>& v, bool king, int lane) {
    const TowerV* best = nullptr;
    for (const auto& t : v) {
        if (t.king != king) continue;
        if (!king && lane_of_x(t.rel_x) != lane) continue;
        if (!best || t.hp > best->hp) best = &t;
    }
    return best;
}

const TowerV* my_lowest_tower(const World& w) {
    const TowerV* best = nullptr;
    for (const auto& t : w.my_towers) {
        if (!t.alive) continue;
        if (!best || t.hp < best->hp) best = &t;
    }
    return best;
}

const TowerV* enemy_lowest_tower(const World& w) {
    const TowerV* best = nullptr;
    for (const auto& t : w.enemy_towers) {
        if (!t.alive) continue;
        if (!best || t.hp < best->hp) best = &t;
    }
    return best;
}

World build_world(const cr::Observation& obs) {
    World w;
    w.elixir = obs.effective_elixir.value_or(0.0);
    w.enemy_elixir_est = g.enemy_elixir;
    w.elapsed_ms = obs.tick * 50;
    w.remaining_ms = obs.remaining_ms.value_or(180000);
    w.overtime = obs.phase == "overtime" || obs.phase == "sudden_death";
    w.tiebreak = obs.phase == "tiebreak" || obs.phase == "tiebreaker";
    w.normal = !w.overtime && !w.tiebreak;
    double mult = obs.elixir_multiplier.value_or(1.0);
    w.multiplier_step = mult >= 2.9 ? 3 : (mult >= 1.9 ? 2 : 1);

    for (const auto& t : obs.towers) {
        TowerV tv;
        tv.eid = t.entity_id;
        tv.owner = t.owner;
        tv.rel_x = t.position ? (*t.position)[0] : 0;
        tv.rel_y = t.position ? obs.own_y((*t.position)[1]) : 0;
        tv.hp = t.hitpoints.value_or(0);
        tv.max_hp = std::max(1, t.max_hitpoints.value_or(1));
        tv.alive = t.active.value_or(true) && tv.hp > 0;
        tv.king = t.tower_kind == "king";
        if (t.owner == obs.owner) {
            w.my_towers.push_back(tv);
        } else {
            w.enemy_towers.push_back(tv);
        }
    }

    for (const auto& e : obs.entities) {
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (!e.position) continue;
        Unit u = make_unit(obs, e);
        if (u.owner == obs.owner) w.mine.push_back(u);
        else w.enemy.push_back(u);
    }

    const auto& p = obs.own_player();
    w.my_crowns = p.crowns;
    for (const auto& op : obs.players)
        if (op.owner != obs.owner) w.enemy_crowns = op.crowns;

    // Threat aggregation.
    for (const auto& u : w.enemy) {
        if (u.deploying) continue;
        double urgency = u.dps * 0.02 + u.hp * 0.0006;
        if (u.buildings_only) urgency *= 1.9;
        if (u.air) urgency *= 1.15;
        if (u.rel_y < kRiverRelY) urgency *= 1.9;          // already on our side
        if (u.rel_y < 11000) urgency *= 1.6;               // deep in our territory
        int lane = lane_of_x(u.rel_x);
        w.lane_threat[lane] += urgency;
        w.threat_score += urgency;
        if (u.rel_y < 9000) w.tower_under_attack = true;   // near princess line
    }
    // Spell areas (poison / graveyard ...) grinding a low tower force a race.
    for (const auto& e : obs.entities) {
        if (e.entity_kind != "area" || e.owner == obs.owner || !e.position) continue;
        int ax = (*e.position)[0];
        int ay = obs.own_y((*e.position)[1]);
        for (const auto& t : w.my_towers) {
            if (!t.alive) continue;
            int dx = ax - t.rel_x, dy = ay - t.rel_y;
            if (dx * dx + dy * dy < 4500LL * 4500) {
                w.tower_under_attack = true;
                if (t.hp < t.max_hp * 0.35) w.my_tower_chip = true;
            }
        }
    }
    w.threat_lane = w.lane_threat[1] > w.lane_threat[0] ? 1 : 0;

    for (const auto& u : w.mine) {
        if (u.deploying) continue;
        if (u.rel_y > kRiverRelY) {
            w.my_battle_value += u.hp * 0.001 + u.dps * 0.01;
        }
    }
    return w;
}

// ---------------------------------------------------------------------------
// Geometry helpers
// ---------------------------------------------------------------------------

Cell to_abs(const cr::Observation& obs, int col, int rel_row) {
    return Cell{clampi(col, 0, cr::columns - 1), obs.own_row(clampi(rel_row, 0, cr::rows - 1))};
}

// Nearest legal cell (absolute) to a desired absolute cell.
std::optional<Cell> nearest_legal(const cr::Observation& obs, int slot, int want_col, int want_rel_row) {
    const auto cells = obs.legal_cells(slot);
    if (cells.empty()) return std::nullopt;
    Cell want = to_abs(obs, want_col, want_rel_row);
    Cell best = cells[0];
    long long best_d = (1LL << 62);
    for (const auto& c : cells) {
        long long dx = c[0] - want[0];
        long long dy = c[1] - want[1];
        long long d = dx * dx + 2 * dy * dy;  // rows matter a bit more
        if (d < best_d) {
            best_d = d;
            best = c;
        }
    }
    return best;
}

// Threat-aware placement targets ---------------------------------------------

struct PlaceTarget {
    int col;
    int rel_row;
};

// Pull / defensive building spot for a given lane (classic 4-3 style pull).
PlaceTarget pull_spot(int lane) {
    return lane == 0 ? PlaceTarget{4, 11} : PlaceTarget{13, 11};
}

PlaceTarget lane_back(int lane) {  // behind princess tower, for tanks
    return lane == 0 ? PlaceTarget{2, 2} : PlaceTarget{15, 2};
}

PlaceTarget lane_bridge(int lane) {  // bridge drop for fast pressure
    return lane == 0 ? PlaceTarget{3, 15} : PlaceTarget{14, 15};
}

PlaceTarget lane_mid(int lane, int rel_row) {
    return lane == 0 ? PlaceTarget{4, rel_row} : PlaceTarget{13, rel_row};
}

// ---------------------------------------------------------------------------
// Spell value
// ---------------------------------------------------------------------------

struct SpellEval {
    double value = 0;
    int col = 0;
    int rel_row = 0;
};

// Estimate damage a spell does to a unit body.
double spell_damage_to(const CardInfo& sp, const Unit& u) {
    double dmg = sp.dmg;
    if (sp.id == 28000011 /*Log*/ || sp.id == 28000015 /*BarbLog*/) {
        // knock-back spells: full to small ground units, weak to big ones
        if (u.max_hp > 2000) dmg *= 0.55;
    }
    if (sp.id == 28000012 /*Tornado*/) dmg = 0;  // control only
    if (sp.id == 28000002 /*Rage*/ || sp.id == 28000005 /*Freeze*/) dmg = 0;
    return dmg;
}

bool spell_can_hit(const CardInfo& sp, const Unit& u) {
    if (sp.id == 28000014 /*Earthquake*/) return u.is_building;  // buildings only in practice
    if (sp.id == 28000011 /*Log*/ || sp.id == 28000015 /*BarbLog*/) return !u.air;
    if (sp.id == 28000010 /*Graveyard*/ || sp.id == 28000004 /*GoblinBarrel*/) return false; // spawn spells
    return sp.can_hit_air || !u.air;
}

SpellEval evaluate_spell(const cr::Observation& obs, const World& w, const CardInfo& sp) {
    SpellEval best;
    best.value = -1e18;
    if (!sp.is_spell || sp.spell_radius <= 0) return best;

    const double radius = sp.spell_radius;
    const double radius2 = radius * radius;

    std::vector<PlaceTarget> candidates;
    for (const auto& u : w.enemy) candidates.push_back({u.rel_x / 1000, u.rel_y / 1000});
    for (const auto& t : w.enemy_towers) {
        if (t.alive) candidates.push_back({t.rel_x / 1000, t.rel_y / 1000});
    }
    // Coarse mid-cell candidates between enemy clusters and towers.
    for (const auto& u : w.enemy) {
        for (const auto& t : w.enemy_towers) {
            if (!t.alive) continue;
            candidates.push_back({(u.rel_x + t.rel_x) / 2000, (u.rel_y + t.rel_y) / 2000});
        }
    }

    for (const auto& c : candidates) {
        double cx = c.col * 1000.0 + 500.0;
        double cy = c.rel_row * 1000.0 + 500.0;
        double value = 0;
        int hits = 0;
        for (const auto& u : w.enemy) {
            double dx = u.rel_x - cx;
            double dy = u.rel_y - cy;
            if (dx * dx + dy * dy > radius2) continue;
            if (!spell_can_hit(sp, u)) continue;
            double dmg = spell_damage_to(sp, u);
            if (dmg <= 0) {
                // Control spells: value by neutralizing dangerous units.
                if (sp.id == 28000012 && u.rel_y < kRiverRelY && !u.buildings_only) value += 0.7;
                if (sp.id == 28000005 && u.rel_y < 12000) value += 1.2;
                continue;
            }
            double eff = std::min<double>(dmg, u.hp);
            double unit_value = eff / 700.0;
            if (dmg >= u.hp) unit_value = std::max(unit_value, 0.9) + 0.35;  // kill bonus
            if (u.buildings_only) unit_value *= 1.25;
            if (u.dps > 300) unit_value *= 1.15;
            if (u.rel_y < 11000) unit_value *= 1.35;  // protecting our tower
            value += unit_value;
            ++hits;
        }
        if (sp.id == 28000007 /*Lightning*/ && hits > 3) value *= 3.0 / hits;
        if (sp.splash && hits >= 3) value *= 1.18;

        // Tower damage component.
        for (const auto& t : w.enemy_towers) {
            if (!t.alive) continue;
            double dx = t.rel_x - cx;
            double dy = t.rel_y - cy;
            if (dx * dx + dy * dy > radius2) continue;
            if (t.hp <= sp.crown_damage) {
                value += 25.0;  // finishing a tower outright
                continue;
            }
            double chip = sp.crown_damage / 700.0;
            double tw = 1.0;
            if (w.tiebreak || (w.overtime && w.remaining_ms < 45000)) tw = 5.0;
            else if (w.my_tower_chip || (w.normal && w.remaining_ms < 35000)) tw = 3.0;
            else if (t.hp < t.max_hp * 0.3) tw = 2.2;
            value += chip * tw * (t.king ? 0.35 : 1.0);
        }

        if (value > best.value) {
            best.value = value;
            best.col = c.col;
            best.rel_row = c.rel_row;
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Threat model
// ---------------------------------------------------------------------------

struct Threat {
    const Unit* u = nullptr;
    double score = 0;
    int tower_lane = 0;   // which of our princess towers it pressures
    double eta_ms = 0;
    bool tower_touched = false;
};

double unit_eta(const Unit& u, int target_rel_x, int target_rel_y) {
    double dx = u.rel_x - target_rel_x;
    double dy = u.rel_y - target_rel_y;
    double dist = std::sqrt(dx * dx + dy * dy);
    if (u.rel_y > kRiverRelY && target_rel_y < kRiverRelY) {
        // ground path via bridge
        if (!u.air) dist += 2200;
    }
    double speed = std::max(30, u.speed) * 20.0;  // arena units per second
    return dist / speed * 1000.0;
}

std::vector<Threat> build_threats(const World& w) {
    std::vector<Threat> out;
    for (const auto& u : w.enemy) {
        if (u.deploying) continue;
        Threat t;
        t.u = &u;
        int lane = lane_of_x(u.rel_x);
        const TowerV* tw = tower_by(w.my_towers, false, lane);
        if (!tw) tw = tower_by(w.my_towers, true, 0);
        if (!tw) continue;
        t.tower_lane = lane;
        t.eta_ms = unit_eta(u, tw->rel_x, tw->rel_y);
        double d_tower = std::abs(u.rel_x - tw->rel_x) + std::abs(u.rel_y - tw->rel_y);
        t.tower_touched = d_tower < u.range + 1800;
        double s = u.dps * 1.0 + u.hp * 0.05;
        if (u.buildings_only) s *= 1.8;
        if (u.air) s *= 1.15;
        s *= (1.0 + clampd((14000.0 - u.rel_y) / 12000.0, 0.0, 2.2));
        if (t.tower_touched) s *= 2.2;
        if (d_tower < 8000) s *= 1.35;
        t.score = s;
        out.push_back(t);
    }
    std::sort(out.begin(), out.end(), [](const Threat& a, const Threat& b) { return a.score > b.score; });
    return out;
}

// ---------------------------------------------------------------------------
// Defense evaluation
// ---------------------------------------------------------------------------

struct Cand {
    bool ok = false;
    int slot = -1;
    Cell cell{0, 0};
    double score = -1e18;
};

// Best position + value for defending against the current threats.
Cand best_defense(const cr::Observation& obs, const World& w, const std::vector<Threat>& threats) {
    Cand best;
    if (threats.empty()) return best;

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        CardInfo ci = make_card_info(obs, slot);
        if (!ci.valid || ci.is_spell) continue;

        for (const auto& th : threats) {
            const Unit& e = *th.u;
            // Can this card contribute at all?
            bool can_damage = (ci.can_hit_air || !e.air) && !ci.is_building;
            bool can_distract = ci.is_building && e.buildings_only;
            bool can_bodyblock = !ci.is_building && !ci.flying && !e.buildings_only && !e.air;
            if (!can_damage && !can_distract && !can_bodyblock) continue;

            std::vector<PlaceTarget> spots;
            if (ci.is_building) {
                spots.push_back(pull_spot(th.tower_lane));
                spots.push_back(PlaceTarget{8, 10});
                spots.push_back(PlaceTarget{9, 10});
                spots.push_back(lane_mid(th.tower_lane, 13));
            } else if (!ci.can_hit_air && e.air) {
                continue;
            } else if (ci.range >= 4000 || ci.flying) {
                // ranged / air support: behind the engagement line
                int row = clampi(e.rel_y / 1000 - 3, 4, 14);
                spots.push_back(lane_mid(th.tower_lane, row));
                spots.push_back(PlaceTarget{e.rel_x / 1000, clampi(e.rel_y / 1000 - 2, 3, 15)});
            } else {
                // melee: drop right on / slightly behind the threat
                int row = clampi(e.rel_y / 1000 - 1, 2, 16);
                spots.push_back(PlaceTarget{e.rel_x / 1000, row});
                spots.push_back(PlaceTarget{e.rel_x / 1000, clampi(e.rel_y / 1000 + 1, 2, 16)});
            }
            // splash vs clusters: aim at cluster centroid
            if (ci.splash) {
                double sx = 0, sy = 0;
                int n = 0;
                for (const auto& o : w.enemy) {
                    double dx = o.rel_x - e.rel_x;
                    double dy = o.rel_y - e.rel_y;
                    if (dx * dx + dy * dy < 4500.0 * 4500.0) {
                        sx += o.rel_x;
                        sy += o.rel_y;
                        ++n;
                    }
                }
                if (n > 0) spots.push_back(PlaceTarget{int(sx / n / 1000), int(sy / n / 1000)});
            }

            for (const auto& sp : spots) {
                auto cell = nearest_legal(obs, slot, sp.col, sp.rel_row);
                if (!cell) continue;
                double px = (*cell)[0] * 1000.0 + 500.0;
                double py = obs.own_y((*cell)[1] * 1000.0 + 500.0);

                double value = 0;
                int cluster = 0;
                for (const auto& o : w.enemy) {
                    double dx = o.rel_x - px;
                    double dy = o.rel_y - py;
                    double reach = ci.range + (ci.is_building ? 1200 : 1600);
                    if (dx * dx + dy * dy > reach * reach) continue;
                    if (!ci.can_hit_air && o.air) continue;
                    ++cluster;
                    double dmg_potential = std::min<double>(o.hp, ci.dps * 5.0);
                    double wgt = 1.0 + (o.buildings_only ? 1.2 : 0.0) + (o.rel_y < 12000 ? 1.0 : 0.0);
                    if (o.dps > 300) wgt += 0.4;
                    value += dmg_potential / 700.0 * wgt;
                }
                if (ci.splash && cluster >= 3) value *= 1.45;
                else if (ci.splash && cluster == 2) value *= 1.15;

                if (can_distract) {
                    double dx = e.rel_x - px;
                    double dy = e.rel_y - py;
                    double pull = 1.0 - clampd((std::sqrt(dx * dx + dy * dy) - 1500) / 6000.0, 0.0, 1.0);
                    value += 2.0 * pull + 1.0;
                }
                if (can_bodyblock && cluster > 0) value += 0.7;

                // Per-threat urgency: close / heavy threats justify heavier spending.
                double urg = clampd(th.score / 900.0, 0.7, 2.6);
                value *= urg;
                value -= ci.cost * 0.45;

                if (value > best.score) {
                    best.ok = true;
                    best.slot = slot;
                    best.cell = *cell;
                    best.score = value;
                }
            }
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Offense
// ---------------------------------------------------------------------------

int choose_attack_lane(const World& w) {
    // Prefer the lane whose enemy princess tower is weaker; otherwise split
    // away from the incoming threat; alternate on ties.
    const TowerV* lt = nullptr;
    const TowerV* rt = nullptr;
    for (const auto& t : w.enemy_towers) {
        if (t.king) continue;
        if (lane_of_x(t.rel_x) == 0) lt = &t;
        else rt = &t;
    }
    double lv = lt && lt->alive ? lt->hp : -1;
    double rv = rt && rt->alive ? rt->hp : -1;
    if (lv < 0 && rv < 0) return 0;
    if (lv < 0) return 1;
    if (rv < 0) return 0;
    if (lv < rv - 600) return 0;
    if (rv < lv - 600) return 1;
    // Equal-ish: attack opposite the threat lane to split pressure.
    if (w.threat_score > 30) return 1 - w.threat_lane;
    return g.last_attack_lane;
}

Cand best_offense(const cr::Observation& obs, const World& w, bool pressured, bool turtle) {
    Cand best;
    int lane = choose_attack_lane(w);

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        CardInfo ci = make_card_info(obs, slot);
        if (!ci.valid || ci.is_spell) continue;

        double score = -1e18;
        PlaceTarget spot{0, 0};
        bool want = false;

        if (ci.win_condition) {
            // Timing: commit when solvent, or when we must race.
            bool harass = ci.id == 26000032 /*Miner*/ || ci.id == 28000004 /*GoblinBarrel*/ ||
                          ci.id == 28000010 /*Graveyard*/;
            bool commit = false;
            double need = ci.buildings_only ? 7.5 : 5.0;
            if (w.elixir >= need) commit = true;
            if (w.elixir >= 9.6) commit = true;
            if (w.multiplier_step >= 2 && w.elixir >= 5.5) commit = true;
            if (pressured && w.elixir < 8.0) commit = false;  // keep elixir for defense
            if (w.tiebreak) commit = false;
            if (turtle && !harass) commit = false;  // protect the lead, chip only
            if (commit) {
                want = true;
                if (ci.id == 26000032 /*Miner*/) {
                    const TowerV* t = tower_by(w.enemy_towers, false, lane);
                    if (t) spot = PlaceTarget{t->rel_x / 1000, t->rel_y / 1000 + 1};
                } else if (ci.id == 28000004 /*GoblinBarrel*/ || ci.id == 28000010 /*Graveyard*/) {
                    const TowerV* t = tower_by(w.enemy_towers, false, lane);
                    if (t) spot = PlaceTarget{t->rel_x / 1000, t->rel_y / 1000};
                } else if (ci.buildings_only &&
                           (ci.speed >= 90 || ci.id == 26000036 /*BattleRam*/ ||
                            ci.id == 26000051 /*RamRider*/ || ci.id == 26000056 /*SkeletonBalloon*/)) {
                    spot = lane_bridge(lane);       // fast pressure: hog / ram / hogs / wallbreakers
                } else if (ci.buildings_only) {
                    spot = lane_back(lane);         // slow tanks: giant / golem / hound
                } else {
                    spot = lane_bridge(lane);       // siege buildings
                }
                score = 3.0 + (w.elixir - need) * 0.35 + (w.multiplier_step - 1) * 1.2;
                if (pressured) score -= 2.0;
            }
        } else if (!ci.is_building) {
            // Support the counter-push: play behind our most advanced troop.
            const Unit* front = nullptr;
            for (const auto& u : w.mine) {
                if (u.deploying) continue;
                if (!front || u.rel_y > front->rel_y) front = &u;
            }
            if (front && front->rel_y > 13500 && w.elixir >= 4.0 && !pressured) {
                want = true;
                int row = clampi(front->rel_y / 1000 - 3, 3, 15);
                spot = PlaceTarget{front->rel_x / 1000, row};
                score = 2.2 + ci.dps / 700.0 + (w.elixir - 4.0) * 0.25;
                if (ci.hp > 3000) score += 0.8;  // tanky bridge support
            } else if (w.elixir >= 9.2 && !pressured) {
                // Leak prevention: develop cheap support at the back.
                want = true;
                spot = lane_back(lane);
                score = 1.4 - ci.cost * 0.12;
            }
        } else if (ci.is_building) {
            // Proactive buildings (huts / collector) when elixir is rich.
            if (w.elixir >= 8.5 && !pressured && ci.id != 27000008 && ci.id != 27000002) {
                want = true;
                spot = PlaceTarget{5, 6};
                score = 1.3 + (w.elixir - 8.5) * 0.3;
            } else if (w.elixir >= 9.5 && (ci.id == 27000008 || ci.id == 27000002)) {
                want = true;
                spot = lane_bridge(lane);
                score = 1.2;
            }
        }

        if (!want) continue;
        auto cell = nearest_legal(obs, slot, spot.col, spot.rel_row);
        if (!cell) continue;
        if (score > best.score) {
            best.ok = true;
            best.slot = slot;
            best.cell = *cell;
            best.score = score;
        }
    }
    if (best.ok) g.last_attack_lane = lane;
    return best;
}

// Cheap cycle play to prevent elixir leaking at 10.
Cand cycle_play(const cr::Observation& obs, const World& w) {
    Cand best;
    best.score = -1e18;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        CardInfo ci = make_card_info(obs, slot);
        if (!ci.valid) continue;
        double score = -ci.cost;  // cheapest first
        PlaceTarget spot{0, 0};
        if (ci.is_spell) {
            continue;  // spells are handled elsewhere; don't waste
        }
        spot = ci.is_building ? PlaceTarget{5, 7} : lane_back(1 - w.threat_lane);
        auto cell = nearest_legal(obs, slot, spot.col, spot.rel_row);
        if (!cell) continue;
        if (score > best.score) {
            best.ok = true;
            best.slot = slot;
            best.cell = *cell;
            best.score = score;
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Abilities
// ---------------------------------------------------------------------------

std::optional<cr::Action> maybe_ability(const cr::Observation& obs, const World& w, bool engaged) {
    const auto& p = obs.own_player();
    for (const auto& ab : p.abilities) {
        if (ab.available.has_value() && !*ab.available) continue;
        if (ab.phase == "cooldown" || ab.phase == "unavailable") continue;
        double cost = ab.elixir_cost.value_or(0.0);
        if (cost > w.elixir) continue;
        // Hard legality gate: the referee only accepts sources listed in
        // action_mask.ability_sources (a runtime state alone is not enough).
        bool allowed = false;
        for (Id src : obs.ability_sources)
            if (src == ab.source_entity) allowed = true;
        if (!allowed) continue;
        bool src_mine = false;
        for (const auto& u : w.mine)
            if (u.eid == ab.source_entity) src_mine = true;
        if (!src_mine) continue;
        // Use when the source is in combat and we can keep an elixir reserve.
        if (engaged && w.elixir >= cost + 2.5) {
            return cr::activate_ability(ab.source_entity, ab.ability_id);
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Match bookkeeping
// ---------------------------------------------------------------------------

void update_state(const cr::Observation& obs) {
    int dt = 0;
    if (g.last_tick > 0 && obs.tick > g.last_tick) dt = (obs.tick - g.last_tick) * 50;
    g.last_tick = obs.tick;

    double mult = obs.elixir_multiplier.value_or(1.0);
    g.enemy_elixir = clampd(g.enemy_elixir + dt / 2800.0 * mult, 0.0, 10.0);

    for (const auto& ev : obs.events) {
        if (!ev.owner || *ev.owner == obs.owner) continue;
        if (ev.event_type != "action_executed") continue;
        if (!ev.card_id) continue;
        auto key = std::make_tuple(ev.tick, (int)*ev.owner, *ev.card_id);
        if (g.seen_enemy_plays.count(key)) continue;
        g.seen_enemy_plays[key] = true;
        const auto* card = cr::cards::find(*ev.card_id);
        double cost = card ? card->base_cost : 3;
        g.enemy_elixir = clampd(g.enemy_elixir - cost, -2.0, 10.0);
    }
    if (g.seen_enemy_plays.size() > 400) g.seen_enemy_plays.clear();
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------

void init(int seat) {
    g = MatchState{};
    g.seat = seat;
}

cr::Action decide(const cr::Observation& obs) {
    update_state(obs);
    World w = build_world(obs);
    const std::vector<Threat> threats = build_threats(w);

    // Diagnostics kept cheap; a single line per decision would blow stderr budget.
    bool emergency = w.tower_under_attack || w.my_tower_chip ||
                     (!threats.empty() && threats[0].eta_ms < 6000.0 && threats[0].score > 700);
    bool big_threat = !threats.empty() && (threats[0].eta_ms < 12000.0 || threats[0].u->rel_y < kRiverRelY);

    // 1) Defense first.
    Cand def = best_defense(obs, w, threats);
    if (def.ok && ((emergency && def.score > -1.0) || def.score > 1.0)) {
        return cr::play(def.slot, def.cell[0], def.cell[1]);
    }

    // 2) Spell opportunities (value casts, tower chip, finishes).
    Cand best_sp;
    best_sp.score = -1e18;
    bool race = w.tiebreak || w.my_tower_chip ||
                (w.normal && w.remaining_ms < 32000) ||
                (w.overtime && w.remaining_ms < 45000);
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        CardInfo ci = make_card_info(obs, slot);
        if (!ci.valid || !ci.is_spell) continue;
        SpellEval se = evaluate_spell(obs, w, ci);
        if (se.value <= -1e17) continue;
        double thr = ci.cost * 0.85;
        if (race) thr *= 0.45;
        if (se.value < thr) continue;
        auto cell = nearest_legal(obs, slot, se.col, se.rel_row);
        if (!cell) continue;
        double score = se.value - ci.cost * 0.5;
        if (score > best_sp.score) {
            best_sp.ok = true;
            best_sp.slot = slot;
            best_sp.cell = *cell;
            best_sp.score = score;
        }
    }
    if (best_sp.ok && best_sp.score > 0.35) {
        return cr::play(best_sp.slot, best_sp.cell[0], best_sp.cell[1]);
    }

    // 3) Defense fallback: anything that mitigates an active threat.
    if (def.ok && def.score > -0.5 && (w.tower_under_attack || big_threat)) {
        return cr::play(def.slot, def.cell[0], def.cell[1]);
    }

    // 4) Offense / counter-push / development.
    //    When clearly ahead late in the game, stop investing into new pushes
    //    and just defend / chip (protect the lead).
    int my_hp = 0, en_hp = 0;
    for (const auto& t : w.my_towers) my_hp += t.alive ? t.hp : 0;
    for (const auto& t : w.enemy_towers) en_hp += t.alive ? t.hp : 0;
    bool late = (w.normal && w.remaining_ms < 45000) || w.overtime || w.tiebreak;
    bool ahead = (w.my_crowns > w.enemy_crowns) ||
                 (w.my_crowns == w.enemy_crowns && my_hp > en_hp + 1200);
    bool turtle = late && ahead && !w.tiebreak;
    Cand off = best_offense(obs, w, emergency || big_threat, turtle);
    if (off.ok && off.score > 0.2) {
        return cr::play(off.slot, off.cell[0], off.cell[1]);
    }

    // 5) Abilities when our unit is genuinely fighting a real threat.
    bool engaged = false;
    for (const auto& u : w.mine) {
        for (const auto& e : w.enemy) {
            double dx = u.rel_x - e.rel_x;
            double dy = u.rel_y - e.rel_y;
            if (dx * dx + dy * dy < 4200.0 * 4200.0 && (e.dps > 150 || e.max_hp > 800)) {
                engaged = true;
                break;
            }
        }
        if (engaged) break;
    }
    if (auto act = maybe_ability(obs, w, engaged)) return *act;

    // 6) Leak prevention: never sit on a full bar.
    if (w.elixir >= 8.5) {
        Cand cyc = cycle_play(obs, w);
        if (cyc.ok) return cr::play(cyc.slot, cyc.cell[0], cyc.cell[1]);
    }

    return cr::wait();
}
