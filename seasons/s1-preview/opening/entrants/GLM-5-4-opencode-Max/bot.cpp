// S1 handwritten C++20 bot (CRForge 16.635.8, cr-benchmark.v1).
//
// Architecture (candidate scoring, no search):
//  1. Enemy elixir estimate from public play/ability events (regen 2.8 s per elixir x multiplier).
//  2. Per-lane threat: every enemy unit is converted to "tower damage it could do unopposed"
//     (dps * hp / tower dps), weighted by how close it is; our units reduce it by a coverage
//     fraction that accounts for air targeting and one-shot vulnerability.
//  3. Spell value: elixir-equivalent of kills/damage inside the radius plus tower damage; separate
//     rules for finishing a tower, earthquake vs buildings, tornado pull, rage, goblin barrel.
//  4. Defense: score every troop/building by bulk + dps with matchup modifiers (pull buildings vs
//     building-targeting units, splash vs swarms, high dps vs tanks, air answers), placed behind
//     the threatened tower or set to intercept the main threat when it must be engaged at once.
//  5. Champion/hero abilities when a valid target is nearby and elixir allows.
//  6. Offense: win conditions (fast ones at the bridge, tanks behind the tower), support behind
//     an existing push, siege buildings/collector, always keeping an elixir cushion unless the
//     enemy is tapped out or elixir would cap.
//  7. Endgame: never attack while a lead must be protected late; chip the weakest enemy tower in a
//     tied game because the tiebreak is decided by the lowest-HP surviving tower.
#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using cr::Cell;
using cr::Entity;
using cr::Id;
using cr::Observation;

constexpr int kTowerDps = 125;
constexpr int kCols = 18;

template <class T>
int iv(const std::optional<T>& v, int d) {
    return v ? static_cast<int>(*v) : d;
}

double dist(int ax, int ay, int bx, int by) {
    const double dx = ax - bx, dy = ay - by;
    return std::sqrt(dx * dx + dy * dy);
}

struct CardInfo {
    const cr::cards::Card* card = nullptr;
    Id id = 0;
    std::string_view name;
    int cost = 0, kind = 0;  // 0 troop, 1 building, 2 spell
    int hp = 0, dmg = 0, count = 1, hitSpeed = 1000, speed = 60, range = 500, radius = 0, crownDmg = 0;
    bool targetsAir = false, targetsGround = true, buildingsOnly = false, splash = false, flying = false;
    double dps = 0;
};

CardInfo card_info(Id id, int form) {
    CardInfo c;
    c.id = id;
    c.card = cr::cards::find(id);
    if (c.card) {
        c.name = c.card->name;
        c.cost = c.card->base_cost;
        c.crownDmg = c.card->ranked_crown_damage;
        c.kind = c.card->kind == cr::cards::Kind::troop ? 0
               : (c.card->kind == cr::cards::Kind::building ? 1 : 2);
    }
    const auto* st = cr::cards::find_stats(id, form);
    if (!st) {
        c.kind = 2;
        c.dmg = 300;
        c.radius = 2500;
        c.targetsAir = true;
        return c;
    }
    const auto& s = *st;
    c.count = std::max(1, iv(s.count, 1));
    c.hp = iv(s.ranked_hitpoints, iv(s.base_hitpoints, 0));
    c.dmg = iv(s.ranked_damage, iv(s.base_damage, 0));
    c.hitSpeed = std::max(100, iv(s.hit_speed_ms, 1000));
    c.speed = iv(s.move_speed, 60);
    c.range = iv(s.range, 500);
    c.radius = iv(s.spell_radius, 0);
    if (s.targets_air) c.targetsAir = *s.targets_air;
    if (s.targets_ground) c.targetsGround = *s.targets_ground;
    if (s.buildings_only) c.buildingsOnly = *s.buildings_only;
    if (s.splash) c.splash = *s.splash;
    if (s.flying) c.flying = *s.flying;
    c.dps = double(c.dmg) * 1000.0 / c.hitSpeed * c.count;
    return c;
}

struct UnitInfo {
    int hp = 0, dmg = 0, hitSpeed = 1000, range = 500;
    bool targetsAir = false, targetsGround = true, buildingsOnly = false, splash = false, flying = false;
    double dps = 0;
};

UnitInfo unit_info(const Entity& e) {
    UnitInfo u;
    const auto* st = cr::cards::find_by_unit(e.name);
    if (st) {
        u.hp = iv(st->ranked_hitpoints, iv(st->base_hitpoints, 0));
        u.dmg = iv(st->ranked_damage, iv(st->base_damage, 0));
        u.hitSpeed = std::max(100, iv(st->hit_speed_ms, 1000));
        u.range = iv(st->range, 500);
        if (st->targets_air) u.targetsAir = *st->targets_air;
        if (st->targets_ground) u.targetsGround = *st->targets_ground;
        if (st->buildings_only) u.buildingsOnly = *st->buildings_only;
        if (st->splash) u.splash = *st->splash;
    } else {
        const std::string_view n = e.name;
        auto starts = [&](std::string_view p) { return n.size() >= p.size() && n.substr(0, p.size()) == p; };
        if (starts("Skeleton")) {
            u.hp = 130; u.dmg = 130; u.hitSpeed = 1100;
        } else if (starts("Minion")) {
            u.hp = 368; u.dmg = 171; u.hitSpeed = 1200; u.targetsAir = true;
        } else if (starts("Bat")) {
            u.hp = 130; u.dmg = 130; u.hitSpeed = 1200; u.targetsAir = true;
        } else if (starts("LavaPup")) {
            u.hp = 90; u.dmg = 45; u.hitSpeed = 1000; u.targetsAir = true;
        } else if (starts("SpearGoblin")) {
            u.hp = 212; u.dmg = 130; u.hitSpeed = 1600; u.targetsAir = true;
        } else if (e.hitpoints) {
            u.hp = *e.hitpoints;
            u.dmg = std::max(40, u.hp / 3);
        }
    }
    if (e.hitpoints) u.hp = std::max(u.hp, *e.hitpoints);
    u.flying = cr::cards::airborne(e.name);
    u.dps = double(u.dmg) * 1000.0 / u.hitSpeed;
    return u;
}

struct Unit {
    const Entity* e = nullptr;
    int x = 0, y = 0, hp = 0, lane = 0;
    bool building = false;
    UnitInfo u;
    double threat = 0;
};

struct TowerRef {
    int x = 0, y = 0, hp = 0;  // x absolute, y own-depth
    int ax = 0, ay = 0;        // absolute cell coordinates
    bool alive = false, present = false;
};

struct State {
    double enemyElixir = 6.0;
    int lastTick = -1;
    long long lastSeq = 0;
    int lane = 0;
};
State S;

int laneCol(int lane) { return lane == 0 ? 3 : 14; }

// Own-relative row -> legal absolute cell near the request.
std::optional<Cell> placeNear(const Observation& obs, int slot, int colRel, int rowRel) {
    colRel = std::clamp(colRel, 0, kCols - 1);
    rowRel = std::clamp(rowRel, 0, 31);
    const int r0 = obs.own_row(rowRel);
    if (obs.is_legal_cell(slot, colRel, r0)) return Cell{colRel, r0};
    for (int rad = 1; rad <= 4; ++rad) {
        for (int dc = -rad; dc <= rad; ++dc) {
            for (int dr = -rad; dr <= rad; ++dr) {
                if (std::max(std::abs(dc), std::abs(dr)) != rad) continue;
                const int c = colRel + dc, rr = rowRel + dr;
                if (c < 0 || c >= kCols || rr < 0 || rr >= 32) continue;
                const int ra = obs.own_row(rr);
                if (obs.is_legal_cell(slot, c, ra)) return Cell{c, ra};
            }
        }
    }
    return std::nullopt;
}

struct Opt {
    double score = 0;
    int slot = -1;
    int col = 0, row = 0;  // own-relative
};

cr::Action decideImpl(const Observation& obs) {
    const int me = obs.owner;

    // ---- 1. Enemy elixir estimate from public events ----
    if (S.lastTick >= 0 && obs.tick > S.lastTick) {
        const double mult = obs.elixir_multiplier.value_or(1.0);
        S.enemyElixir = std::min(10.0, S.enemyElixir + (obs.tick - S.lastTick) * 0.05 * mult / 2.8);
    }
    S.lastTick = obs.tick;
    for (const auto& ev : obs.events) {
        if (ev.seq <= S.lastSeq) continue;
        S.lastSeq = ev.seq;
        if (ev.owner.value_or(me) == me) continue;
        const auto& kind = ev.data.get("kind");
        if (kind.is_null()) continue;
        const auto k = kind.as<std::string>();
        if (k == "play_card") {
            if (ev.card_id) {
                if (const auto* c = cr::cards::find(*ev.card_id)) S.enemyElixir -= c->base_cost;
            }
        } else if (k == "activate_ability") {
            const auto& cost = ev.data.get("elixir_cost");
            S.enemyElixir -= cost.is_null() ? 2.0 : cost.number();
        }
        S.enemyElixir = std::clamp(S.enemyElixir, 0.0, 10.0);
    }
    const double elixir = obs.effective_elixir.value_or(0.0);

    // Don't stack actions while one is still queued.
    for (const auto& p : obs.pending_actions) {
        if (p.owner != me) continue;
        const std::string& st = p.status;
        if (st.find("exec") == std::string::npos && st.find("compl") == std::string::npos &&
            st.find("reject") == std::string::npos && st.find("fail") == std::string::npos &&
            st.find("cancel") == std::string::npos) {
            return cr::wait();
        }
    }

    // ---- 2. Towers ----
    TowerRef ownK, ownL, ownR, foeK, foeL, foeR;
    for (const auto& t : obs.towers) {
        if (!t.position) continue;
        TowerRef r;
        r.x = (*t.position)[0];
        r.y = obs.own_y((*t.position)[1]);
        r.ax = r.x / 1000;
        r.ay = (*t.position)[1] / 1000;
        r.hp = t.hitpoints.value_or(0);
        r.alive = r.hp > 0;
        r.present = true;
        const bool mine = t.owner == me;
        const std::string& k = t.tower_kind;
        if (k == "king") {
            (mine ? ownK : foeK) = r;
        } else if (k.find("left") != std::string::npos) {
            (mine ? ownL : foeL) = r;
        } else {
            (mine ? ownR : foeR) = r;
        }
    }

    // Crown state and clock (used by endgame rules).
    int myCrowns = 0, foeCrowns = 0;
    for (const auto& pl : obs.players) {
        if (pl.owner == me) myCrowns = pl.crowns; else foeCrowns = pl.crowns;
    }
    const bool tied = myCrowns == foeCrowns;
    const bool ahead = myCrowns > foeCrowns;
    const int remainingMs = obs.remaining_ms.value_or(180000);

    // ---- 3. Units ----
    std::vector<Unit> foes, ours;
    for (const auto& e : obs.entities) {
        if (!e.position || !e.hitpoints || e.entity_kind == "area" || e.entity_kind == "projectile") continue;
        if (e.name == "PrincessTower" || e.name == "KingTower") continue;
        Unit u;
        u.e = &e;
        u.x = (*e.position)[0];
        u.y = obs.own_y((*e.position)[1]);
        u.hp = *e.hitpoints + e.shield.value_or(0);
        u.building = e.entity_kind == "building";
        u.u = unit_info(e);
        u.lane = u.x < 9000 ? 0 : 1;
        if (e.owner == me) {
            ours.push_back(u);
        } else {
            foes.push_back(u);
        }
    }

    double L[2] = {0, 0}, C[2] = {0, 0};
    bool hasAir[2] = {false, false}, hasGround[2] = {false, false}, hasBo[2] = {false, false};
    bool hasTank[2] = {false, false}, hasHighHit[2] = {false, false};
    int swarm[2] = {0, 0};
    int laneMaxDmg[2] = {0, 0};
    bool laneSplash[2] = {false, false};
    double incoming = 0;
    int nearestFoeY[2] = {99999, 99999};
    bool siegeLane[2] = {false, false};
    for (auto& f : foes) {
        double w = f.y < 17000 ? 1.0 : f.y < 21000 ? 0.5 : f.y < 26000 ? 0.12 : 0.0;
        if (f.building) w = f.u.range >= 9000 ? 1.0 : 0.0;
        f.threat = w * std::min(3500.0, f.u.dps * std::min(f.hp, 8000) / double(kTowerDps));
        L[f.lane] += f.threat;
        if (f.building && f.u.range >= 9000) {
            nearestFoeY[f.lane] = std::min(nearestFoeY[f.lane], f.y);
            siegeLane[f.lane] = true;
        }
        if (f.y < 22000 && !f.building) {
            laneMaxDmg[f.lane] = std::max(laneMaxDmg[f.lane], f.u.dmg);
            if (f.u.splash && f.u.dmg >= 100) laneSplash[f.lane] = true;
            if (f.u.flying) hasAir[f.lane] = true; else hasGround[f.lane] = true;
            if (!f.u.flying && f.u.buildingsOnly) hasBo[f.lane] = true;
            if (f.hp >= 2500) hasTank[f.lane] = true;
            if (f.u.dmg >= 200 && !f.u.splash) hasHighHit[f.lane] = true;
            if (f.hp <= 350) swarm[f.lane]++;
            nearestFoeY[f.lane] = std::min(nearestFoeY[f.lane], f.y);
        }
        if (f.y >= 17000 && f.y < 26000 && !f.building) {
            incoming += f.u.dps * std::min(f.hp, 8000) / double(kTowerDps) * (f.y < 21000 ? 0.5 : 0.3);
        }
    }
    for (const auto& o : ours) {
        if (o.y > 19000) continue;
        if (o.u.buildingsOnly) continue;
        if (o.building && o.u.dps <= 0) continue;
        double frac = o.u.dps / (kTowerDps + o.u.dps) * std::min(1.0, o.hp / 1000.0);
        if (hasAir[o.lane] && !o.u.targetsAir) frac *= 0.1;
        if (o.building && hasBo[o.lane]) frac *= 1.4;
        // Defenders the lane's biggest hit can one-shot contribute little.
        if (o.hp <= laneMaxDmg[o.lane]) frac *= laneSplash[o.lane] ? 0.25 : 0.55;
        C[o.lane] += frac;
    }
    double need[2];
    for (int l = 0; l < 2; ++l) {
        const TowerRef& t = l == 0 ? ownL : ownR;
        const bool low = t.alive && t.hp < 1900;
        need[l] = L[l] * std::max(0.0, 1.0 - 0.7 * C[l]) * (low ? 1.7 : 1.0);
        if (low) need[l] = std::max(need[l], L[l] > 0 ? 500.0 : 0.0);
    }
    const int dl = need[0] >= need[1] ? 0 : 1;
    const bool defend = need[dl] >= 500 && nearestFoeY[dl] < 21500;
    const bool bigThreat = need[dl] >= 1500;

    // Enemy areas (graveyard, poison, rage...) on our side: ongoing spells worth answering.
    std::vector<std::pair<int, int>> foeAreas;  // own-depth x, y
    for (const auto& e : obs.entities) {
        if (e.entity_kind != "area" || e.owner == me || !e.position) continue;
        const int ay = obs.own_y((*e.position)[1]);
        if (ay < 17500) foeAreas.emplace_back((*e.position)[0], ay);
    }

    // ---- 4. Hand ----
    struct Slot {
        int slot;
        CardInfo c;
    };
    std::vector<Slot> hand;
    for (int s = 0; s < cr::hand_size; ++s) {
        if (!obs.hand_slots[s] || !obs.placements[s]) continue;
        const auto& p = *obs.placements[s];
        const Id id = p.effective_card_id.value_or(p.visible_card_id.value_or(0));
        CardInfo c = card_info(id, p.form_code.value_or(0));
        if (p.effective_cost) c.cost = int(std::ceil(*p.effective_cost - 1e-9));
        hand.push_back({s, c});
    }
    auto affordable = [&](const CardInfo& c) { return elixir + 1e-9 >= c.cost; };

    // ---- 5. Finish a tower with a spell ----
    if (need[dl] < 2500) {
        for (const auto& [slot, c] : hand) {
            if (c.kind != 2 || c.crownDmg <= 0 || !affordable(c)) continue;
            for (const TowerRef* t : {&foeL, &foeR}) {
                if (t->alive && t->hp <= c.crownDmg) {
                    if (auto cell = placeNear(obs, slot, t->ax, obs.own_row(t->ay))) return cr::play(slot, (*cell)[0], (*cell)[1]);
                }
            }
            if (foeK.alive && foeK.hp <= c.crownDmg) {
                if (auto cell = placeNear(obs, slot, foeK.ax, obs.own_row(foeK.ay))) return cr::play(slot, (*cell)[0], (*cell)[1]);
            }
            // Set up a kill: tower survives one hit but not two, and we have elixir to spare.
            if (elixir >= c.cost + 5.0) {
                for (const TowerRef* t : {&foeL, &foeR}) {
                    if (t->alive && t->hp <= c.crownDmg + 700) {
                        if (auto cell = placeNear(obs, slot, t->ax, obs.own_row(t->ay))) return cr::play(slot, (*cell)[0], (*cell)[1]);
                    }
                }
            }
            // Tiebreak rule: with equal crowns the lowest-HP surviving tower loses. Late in a tied
            // game, chip the enemy's weakest tower when that flips or widens the margin.
            const int remaining = remainingMs;
            if (tied && c.crownDmg >= 300 && (obs.phase != "normal" || remaining < 40000) && elixir >= c.cost + 1.5 && need[dl] < 1500) {
                int foeLowest = 99999, ownLowest = 99999;
                const TowerRef* target = nullptr;
                for (const TowerRef* t : {&foeL, &foeR, &foeK}) {
                    if (t->alive && t->hp < foeLowest) {
                        foeLowest = t->hp;
                        target = t;
                    }
                }
                for (const TowerRef* t : {&ownL, &ownR, &ownK}) {
                    if (t->alive) ownLowest = std::min(ownLowest, t->hp);
                }
                if (target && foeLowest >= ownLowest && foeLowest - c.crownDmg < ownLowest - 200) {
                    if (auto cell = placeNear(obs, slot, target->ax, obs.own_row(target->ay))) return cr::play(slot, (*cell)[0], (*cell)[1]);
                }
            }
        }
    }

    // ---- 6. Spell evaluation (damage / freeze) ----
    Opt bestSpell;
    bool spellDefensive = false;
    double spellCost = 0;
    for (const auto& [slot, c] : hand) {
        if (c.kind != 2 || !affordable(c)) continue;
        const std::string_view n = c.name;
        if (n == "Rage" || n == "Tornado" || n == "Earthquake" || n == "GoblinBarrel" || n == "Graveyard") continue;
        const bool freeze = n == "Freeze";
        double dmg = c.dmg;
        if (n == "Poison") dmg = 560;
        const int radius = c.radius > 0 ? c.radius : 2500;
        const bool groundOnly = !c.targetsAir;
        for (const auto& f : foes) {
            if (f.y > 24000) continue;
            double v = 0;
            std::vector<double> hits;
            for (const auto& g : foes) {
                if (g.y > 26000) continue;
                if (groundOnly && g.u.flying) continue;
                if (dist(f.x, f.y, g.x, g.y) > radius + 200) continue;
                double ev = g.hp / 1000.0 * 0.6 + g.u.dps / (g.u.buildingsOnly ? 400.0 : 150.0);
                if (g.building) ev += g.hp / 1000.0 * 0.6;
                if (freeze) {
                    hits.push_back(ev * 0.6);
                } else {
                    const double frac = std::min(1.0, dmg / double(std::max(1, g.hp)));
                    hits.push_back(ev * (frac >= 1.0 ? 1.0 : 0.45 * frac));
                }
            }
            if (n == "Lightning" && hits.size() > 3) {
                std::sort(hits.begin(), hits.end(), std::greater<double>());
                hits.resize(3);
            }
            for (double h : hits) v += h;
            for (const TowerRef* t : {&foeL, &foeR, &foeK}) {
                if (!t->alive) continue;
                if (dist(f.x, f.y, t->x, t->y) <= radius + 400) {
                    v += std::min(double(c.crownDmg), double(t->hp)) / 4858.0 * 3.0;
                }
            }
            if (n == "Zap") {
                for (const auto& g : foes) {
                    if (g.e->name.find("Inferno") == std::string::npos || dist(f.x, f.y, g.x, g.y) > radius + 200) continue;
                    for (const auto& o : ours) {
                        if (!o.building && o.hp >= 1500 && dist(o.x, o.y, g.x, g.y) <= 4000) {
                            v += 2.0;
                            break;
                        }
                    }
                }
            }
            if (!freeze) {
                for (const auto& a : foeAreas) {
                    if (dist(f.x, f.y, a.first, a.second) <= radius) {
                        v += 2.5;
                        break;
                    }
                }
            }
            const double threshold = (f.y < 17500) ? c.cost * 1.0 : c.cost * 1.6;
            if (v >= threshold && v / c.cost > bestSpell.score) {
                bestSpell.score = v / c.cost;
                bestSpell.slot = slot;
                bestSpell.col = f.x / 1000;
                bestSpell.row = f.y / 1000;
                spellDefensive = f.y < 17500;
                spellCost = c.cost;
            }
        }
    }
    if (bestSpell.slot >= 0) {
        const bool ok = spellDefensive ? ((!bigThreat || bestSpell.score >= 1.2) && (elixir >= spellCost + 1.5 || bestSpell.score >= 1.8))
                                       : (!defend && elixir >= spellCost + 2.0);
        if (ok) {
            if (auto cell = placeNear(obs, bestSpell.slot, bestSpell.col, bestSpell.row)) {
                return cr::play(bestSpell.slot, (*cell)[0], (*cell)[1]);
            }
        }
    }

    // Earthquake: only against enemy buildings.
    for (const auto& [slot, c] : hand) {
        if (c.kind != 2 || c.name != "Earthquake" || !affordable(c)) continue;
        for (const auto& f : foes) {
            if (!f.building || f.u.range >= 9000) continue;
            double v = 0;
            for (const auto& g : foes) {
                if (g.building && dist(f.x, f.y, g.x, g.y) <= 3500 + 200) v += g.hp / 1000.0 * 1.3;
            }
            if (v >= c.cost * 1.2) {
                if (auto cell = placeNear(obs, slot, f.x / 1000, f.y / 1000)) return cr::play(slot, (*cell)[0], (*cell)[1]);
            }
        }
    }

    // Tornado: pull a big push onto the king tower.
    if (need[dl] >= 1500 && elixir >= 5) {
        for (const auto& [slot, c] : hand) {
            if (c.kind != 2 || c.name != "Tornado") continue;
            int cnt = 0;
            bool tank = false;
            for (const auto& f : foes) {
                if (f.building || f.lane != dl || f.y > 15000) continue;
                if (dist(f.x, f.y, ownK.x, ownK.y) <= 7000) {
                    cnt++;
                    if (f.hp >= 2500) tank = true;
                }
            }
            if (cnt >= 2 || tank) {
                if (auto cell = placeNear(obs, slot, ownK.ax, obs.own_row(ownK.ay))) return cr::play(slot, (*cell)[0], (*cell)[1]);
            }
        }
    }

    // ---- 7. Defense with troops / buildings ----
    if (defend) {
        const bool laneAir = hasAir[dl], laneGround = hasGround[dl], laneBo = hasBo[dl];
        const bool laneSwarm = swarm[dl] >= 4, laneTank = hasTank[dl], laneHigh = hasHighHit[dl];
        const double needVal = need[dl] / kTowerDps;
        int primaryX = 0, primaryY = 99999, primaryHp = 0, primaryRange = 500;
        bool primaryBo = false;
        double primaryThreat = 0;
        for (const auto& f : foes) {
            if (f.lane != dl || f.building) continue;
            if (f.threat > primaryThreat && f.y < 16000) {
                primaryThreat = f.threat;
                primaryX = f.x;
                primaryY = f.y;
                primaryHp = f.hp;
                primaryRange = f.u.range;
                primaryBo = f.u.buildingsOnly;
            }
        }
        const bool lowTower = !(dl == 0 ? ownL : ownR).alive || (dl == 0 ? ownL : ownR).hp < 1900;
        bool intercept = primaryY < 12000 ||
                         (primaryY < 14000 && (lowTower || primaryBo || primaryRange >= 4000 || primaryHp <= 600));
        if (hasAir[dl] && !hasGround[dl]) intercept = false;  // vs air: stay behind the tower
        const int tcol = (dl == 0 ? ownL : ownR).alive ? laneCol(dl) : 8;
        const int trow = (dl == 0 ? ownL : ownR).alive ? 4 : 2;
        Opt best;
        for (const auto& [slot, c] : hand) {
            if (c.kind == 2 || !affordable(c)) continue;
            if (c.kind == 1 && (c.name == "Elixir Collector" || c.range >= 9000)) continue;
            double v;
            int col = tcol, row = trow;
            // Intercept: place between the closest dangerous threat and our tower.
            if (c.kind == 0 && intercept) {
                const int py = primaryY - (c.range >= 4000 ? 3500 : 1200);
                col = primaryX / 1000;
                row = std::clamp(py / 1000, 2, 15);
            }
            if (siegeLane[dl] && c.kind == 0 && !laneAir) {
                col = laneCol(dl);
                row = 15;
            }
            if (c.kind == 1) {
                v = c.hp / 1000.0 * 0.6 + ((c.targetsAir || !laneAir) ? c.dps / 150.0 : 0.0);
                if (laneBo) v += 5.0;
                if (laneAir && !c.targetsAir) v *= 0.3;
                if (laneSwarm && c.splash) v *= 1.4;
                if (c.hp <= laneMaxDmg[dl]) v *= 0.5;
                if (laneBo && !laneAir) {
                    col = 8;
                    row = 6;
                } else {
                    col = tcol;
                    row = 8;
                }
            } else {
                v = c.hp * c.count / 1000.0 * 0.6 + c.dps / 150.0;
                if (laneAir && !c.targetsAir) v *= 0.15;
                if (laneSwarm && c.splash) v *= 1.6;
                if (laneTank && c.dps >= 300) v *= 1.3;
                if (laneTank && c.count >= 3 && c.dps < 200) v *= 0.7;
                if (c.buildingsOnly) v *= 0.45;
                if (c.range >= 4000) v *= 1.1;
                if (laneSwarm && !c.splash && c.count >= 3) v *= 1.1;
                if (c.hp <= laneMaxDmg[dl]) v *= laneSplash[dl] ? 0.25 : 0.55;
                if (laneSplash[dl] && c.hp > laneMaxDmg[dl]) v *= 1.25;  // bulky units shine vs splash
                if (laneHigh && c.count >= 3 && !laneAir) {
                    // Distract a heavy single-target unit on top of it.
                    int bx = 0, by = 0, bn = 0;
                    for (const auto& f : foes) {
                        if (f.lane == dl && !f.building && f.y < 15000 && f.u.dmg >= 200 && !f.u.splash) {
                            bx += f.x; by += f.y; bn++;
                        }
                    }
                    if (bn > 0) {
                        col = bx / bn / 1000;
                        row = by / bn / 1000;
                    }
                } else if (laneSwarm && c.splash && !c.flying && c.range < 3000) {
                    int bx = 0, by = 0, bn = 0;
                    for (const auto& f : foes) {
                        if (f.lane == dl && !f.building && !f.u.flying && f.y < 15000 && f.hp <= 350) {
                            bx += f.x; by += f.y; bn++;
                        }
                    }
                    if (bn >= 3) {
                        col = bx / bn / 1000;
                        row = by / bn / 1000;
                    }
                }
            }
            const double score = std::min(v, needVal * 1.6) / (c.cost + 0.5);
            if (score > best.score) {
                best.score = score;
                best.slot = slot;
                best.col = col;
                best.row = row;
            }
        }
        if (best.slot >= 0 && (best.score >= 0.35 || elixir >= 9.5)) {
            if (auto cell = placeNear(obs, best.slot, best.col, best.row)) return cr::play(best.slot, (*cell)[0], (*cell)[1]);
        }
    }

    // ---- 8. Champion / hero abilities (any time a valid target is close and elixir allows) ----
    {
        for (const auto& ab : obs.own_player().abilities) {
            if (!ab.available.value_or(false)) continue;
            if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ab.source_entity) == obs.ability_sources.end()) continue;
            if (ab.ability_id.find("MightyMiner") != std::string::npos) continue;
            const double cost = ab.elixir_cost.value_or(0.0);
            const double reserve = bigThreat ? 0.5 : (cost <= 1.0 ? 1.0 : cost <= 2.0 ? 1.5 : 2.0);
            if (elixir < cost + reserve) continue;
            const Entity* src = nullptr;
            for (const auto& e : obs.entities) {
                if (e.entity_id == ab.source_entity && e.position) { src = &e; break; }
            }
            if (!src) continue;
            const int sx = (*src->position)[0], sy = obs.own_y((*src->position)[1]);
            bool near = false;
            for (const auto& f : foes) {
                if (f.building && f.u.range < 9000) continue;
                if (dist(sx, sy, f.x, f.y) <= 6500) { near = true; break; }
            }
            if (!near) {
                for (const TowerRef* t : {&foeL, &foeR, &foeK}) {
                    if (t->alive && dist(sx, sy, t->x, t->y) <= 6500) { near = true; break; }
                }
            }
            if (!near) continue;
            return cr::activate_ability(ab.source_entity, ab.ability_id);
        }
    }

    // ---- 9. Offense (never while an unanswered threat is on the board, unless elixir would overflow) ----
    if (!defend || (elixir >= 9.5 && need[dl] < 1500)) {
        int cur = S.lane, other = 1 - S.lane;
        const int hl = foeL.alive ? foeL.hp : -1, hr = foeR.alive ? foeR.hp : -1;
        const int c0 = cur == 0 ? hl : hr, o0 = other == 0 ? hl : hr;
        if (o0 < 0 && c0 >= 0) cur = other;
        else if (c0 >= 0 && o0 < c0 - 700) cur = other;
        S.lane = cur;
        const int lane = cur;
        const bool enemyLow = S.enemyElixir <= 3.5;
        bool ownTank = false;
        bool ownPush = false;
        int tankX = 0, tankRow = 0;
        for (const auto& o : ours) {
            if (o.building || o.lane != lane || o.y >= 21000) continue;
            if (o.u.buildingsOnly && o.hp >= 1200) {
                ownTank = true;
                tankX = o.x;
                tankRow = o.y / 1000;
            } else if (o.hp >= 1500 && o.y >= 6000) {
                ownPush = true;
                if (!ownTank) {
                    tankX = o.x;
                    tankRow = o.y / 1000;
                }
            }
        }
        // Protect a lead late in regulation: make the opponent spend first.
        const bool coast = ahead && obs.phase != "overtime" && remainingMs < 45000 && !enemyLow;
        bool winconSoon = false;
        for (const auto& [slot, c] : hand) {
            if ((c.kind == 0 && c.buildingsOnly) || c.name == "GoblinBarrel" || c.name == "Graveyard" ||
                (c.kind == 1 && c.range >= 9000)) {
                winconSoon = true;
            }
        }
        const bool full = elixir >= 9.75;
        Opt best;
        for (const auto& [slot, c] : hand) {
            if (c.kind == 2 || !affordable(c)) continue;
            double s = 0;
            int col = laneCol(lane), row = 4;
            const std::string_view n = c.name;
            if (n == "Miner") {
                s = 5.5 + (enemyLow ? 2.0 : 0) + (full ? 1.5 : 0);
                row = 25;
                for (const auto& f : foes) {
                    if (f.building && f.u.range < 9000 && f.y > 16000) {
                        col = f.x / 1000;
                        row = f.y / 1000;
                        s += 1.0;
                        break;
                    }
                }
                if (elixir < 7.5 && !enemyLow) s -= 4.0;
            } else if (c.kind == 1) {
                if (n == "Elixir Collector") {
                    s = full ? 5.0 : 0.0;
                    col = 8; row = 7;
                } else if (c.range >= 9000) {
                    s = ((elixir >= 8.5 || enemyLow) ? 6.0 : 0.0) + (full ? 1.0 : 0);
                    col = laneCol(lane); row = 14;
                } else {
                    s = full ? 3.0 : 0.0;
                    col = 8; row = 6;
                }
            } else if (c.buildingsOnly) {
                const bool fast = c.speed >= 90 || c.hp * c.count < 3000;
                s = (fast ? 6.5 : 8.0) + (full ? 1.5 : 0) + (enemyLow ? 3.0 : 0) + (ownTank ? -2.0 : 0);
                if (c.flying) s += enemyLow ? 1.0 : -1.5;
                if (incoming > 1500) s -= 2.0;
                if (fast) {
                    row = 15;
                } else {
                    row = 4;
                    if (c.speed <= 45 && elixir >= 9.0) { col = 8; row = 5; }
                }
                if (elixir < 7.5 && !enemyLow) s -= 4.0;
            } else {
                s = 0;
                if (ownTank) s += 5.0 + (c.range >= 4000 ? 1.0 : 0) + (c.targetsAir ? 0.5 : 0);
                else if (ownPush) s += 4.0 + (c.targetsAir ? 0.5 : 0);
                if (full) s += 3.0;
                if (enemyLow && c.dps >= 300) s += 1.5;
                if (winconSoon && !full) s -= 3.0;
                if (c.cost <= 2 && !winconSoon && elixir >= 9.6) s += 2.0;
                if (ownTank || ownPush) {
                    col = tankX / 1000;
                    row = std::max(1, tankRow - 2);
                }
                if (incoming > 1500) s -= 4.0;
            }
            if (coast && !(n == "Miner")) s -= 4.0;
            // Never dump elixir on offense: keep a cushion for defense unless the enemy is tapped out
            // or we are about to overflow.
            if (elixir < 9.7 && elixir < c.cost + (enemyLow ? 1.0 : 2.5)) s -= 6.0;
            if (s > best.score) {
                best.score = s;
                best.slot = slot;
                best.col = col;
                best.row = row;
            }
        }
        if (best.slot >= 0 && best.score >= 5.0) {
            if (auto cell = placeNear(obs, best.slot, best.col, best.row)) return cr::play(best.slot, (*cell)[0], (*cell)[1]);
        }
        // Goblin barrel / graveyard: tower-targeting pseudo win conditions.
        for (const auto& [slot, c] : hand) {
            if (c.kind != 2 || !affordable(c)) continue;
            bool gba = c.name == "GoblinBarrel", gy = c.name == "Graveyard";
            if (!gba && !gy) continue;
            double s = gba ? 6.0 : 7.0;
            if (enemyLow) s += 2.0;
            if (gy && ownTank) s += 2.0;
            if (gy && !ownTank && !enemyLow) s -= 4.0;
            if (elixir < (gy ? 9.0 : 7.5) && !enemyLow) s -= 4.0;
            if (s >= 5.0) {
                const TowerRef& t = lane == 0 ? foeL : foeR;
                const TowerRef& kt = foeK;
                const int cx = t.alive ? t.ax : kt.ax, cy = t.alive ? t.ay : kt.ay;
                if (auto cell = placeNear(obs, slot, cx, obs.own_row(cy))) return cr::play(slot, (*cell)[0], (*cell)[1]);
            }
        }
        // Rage on a committed push.
        for (const auto& [slot, c] : hand) {
            if (c.kind != 2 || c.name != "Rage" || !affordable(c)) continue;
            int bx = 0, by = 0, bn = 0;
            double dps = 0;
            for (const auto& o : ours) {
                if (o.building || o.y < 12000) continue;
                bx += o.x; by += o.y; bn++;
                dps += o.u.dps;
            }
            if (bn >= 3 || (bn >= 2 && dps >= 500)) {
                if (auto cell = placeNear(obs, slot, bx / bn / 1000, by / bn / 1000)) return cr::play(slot, (*cell)[0], (*cell)[1]);
            }
        }
    }
    return cr::wait();
}

}  // namespace

void init(int /*seat*/) {
    S = State{};
}

cr::Action decide(const cr::Observation& obs) {
    try {
        return decideImpl(obs);
    } catch (...) {
        return cr::wait();
    }
}
