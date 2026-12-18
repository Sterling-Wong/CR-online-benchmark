// S1 code-track bot: heuristic threat/counter engine with opponent card counting.
#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace {

using cr::Id;
constexpr int NC = 18, NR = 32;

// ---------------- card ids ----------------
constexpr Id KNIGHT = 26000000, ARCHER = 26000001, GOBLINS = 26000002, GIANT = 26000003,
             PEKKA = 26000004, MINIONS = 26000005, BALLOON = 26000006, WITCH = 26000007,
             BARBARIANS = 26000008, GOLEM = 26000009, SKELETONS = 26000010, VALKYRIE = 26000011,
             SKARMY = 26000012, BOMBER = 26000013, MUSKETEER = 26000014, BABYD = 26000015,
             PRINCE = 26000016, WIZARD = 26000017, MINIPEKKA = 26000018, SPEARGOBS = 26000019,
             GSKEL = 26000020, HOG = 26000021, ICEWIZ = 26000023, RG = 26000024,
             SKWARR = 26000025, PRINCESS = 26000026, DARKPRINCE = 26000027, LAVAHOUND = 26000029,
             ICESPIRIT = 26000030, FIRESPIRIT = 26000031, MINER = 26000032, SPARKY = 26000033,
             BOWLER = 26000034, LUMBERJACK = 26000035, BATTLERAM = 26000036, INFERNO_D = 26000037,
             ICEGOLEM = 26000038, MEGAMINION = 26000039, DARTGOB = 26000040, GOBGANG = 26000041,
             EWIZ = 26000042, EBARBS = 26000043, HUNTER = 26000044, BANDIT = 26000046,
             RECRUITS = 26000047, NIGHTWITCH = 26000048, BATS = 26000049, GHOST = 26000050,
             RAMRIDER = 26000051, ZAPPIES = 26000052, RASCALS = 26000053, CANNONCART = 26000054,
             MEGAKNIGHT = 26000055, SKBALLOON = 26000056, FLYMACHINE = 26000057,
             WALLBREAKERS = 26000058, ROYALHOGS = 26000059, GOBGIANT = 26000060,
             FISHERMAN = 26000061, MAGICARCHER = 26000062, EDRAKE = 26000063,
             FIRECRACKER = 26000064, MIGHTYMINER = 26000065, ELIXGOLEM = 26000067,
             BATTLEHEALER = 26000068, AQ = 26000072, GK = 26000074, MONK = 26000077,
             SKDRAGONS = 26000080, MOTHERWITCH = 26000083, ESPIRIT = 26000084,
             EGIANT = 26000085, PHOENIX = 26000087, LITTLEPRINCE = 26000093,
             GOBDEMOLISHER = 26000095, BERSERKER = 26000102, MINIONGIANT = 26000107;
constexpr Id CANNON = 27000000, GOBHUT = 27000001, MORTAR = 27000002, INFTOWER = 27000003,
             BOMBTOWER = 27000004, TESLA = 27000006, COLLECTOR = 27000007, XBOW = 27000008,
             TOMBSTONE = 27000009, FURNACE = 27000010, GOBCAGE = 27000012, GOBDRILL = 27000013;
constexpr Id FIREBALL = 28000000, ARROWS = 28000001, RAGE = 28000002, ROCKET = 28000003,
             GOBBARREL = 28000004, FREEZE = 28000005, LIGHTNING = 28000007, ZAP = 28000008,
             POISON = 28000009, GRAVEYARD = 28000010, LOG = 28000011, TORNADO = 28000012,
             EARTHQUAKE = 28000014, BARBLOG = 28000015, HEALSPIRIT = 28000016,
             SNOWBALL = 28000017, ROYALDELIVERY = 28000018, MIRROR = 28000006;

// 24 official S1 decks (public season data) for opponent deck identification.
constexpr Id DECKS[24][8] = {
    {28000001, 26000046, 26000036, 26000042, 27000010, 26000020, 28000016, 26000035},
    {28000001, 26000013, 26000043, 26000009, 26000018, 26000048, 26000087, 28000008},
    {27000000, 28000000, 26000021, 26000038, 26000030, 26000014, 26000010, 28000011},
    {27000000, 26000040, 28000004, 26000030, 26000026, 26000012, 26000011, 26000058},
    {28000001, 26000034, 26000003, 28000017, 28000010, 26000025, 26000007, 26000052},
    {26000015, 26000006, 26000008, 28000000, 26000029, 26000039, 27000009, 28000008},
    {28000015, 26000049, 27000000, 28000000, 26000023, 26000000, 26000107, 26000010},
    {26000072, 27000000, 28000014, 26000030, 28000018, 26000059, 26000010, 28000011},
    {26000047, 26000074, 27000012, 26000059, 28000001, 28000015, 26000057, 26000052},
    {28000015, 26000054, 28000000, 26000041, 26000023, 27000002, 26000053, 26000056},
    {28000015, 27000010, 27000001, 28000010, 26000023, 26000000, 28000009, 26000010},
    {26000001, 26000084, 28000000, 26000000, 26000010, 27000006, 28000011, 27000008},
    {26000004, 26000050, 26000062, 26000051, 26000046, 26000083, 28000017, 28000007},
    {28000015, 27000000, 28000014, 26000084, 26000064, 26000021, 26000065, 26000010},
    {26000031, 28000017, 26000095, 27000013, 26000000, 28000009, 26000010, 27000006},
    {26000032, 26000058, 26000049, 26000011, 27000004, 28000009, 28000011, 26000019},
    {28000015, 26000084, 28000000, 26000061, 26000044, 26000050, 26000024, 26000010},
    {28000015, 26000102, 26000063, 26000043, 27000007, 26000009, 26000080, 28000012},
    {26000060, 26000033, 26000027, 26000042, 26000039, 28000008, 28000002, 28000016},
    {26000015, 28000015, 26000034, 26000085, 26000042, 27000001, 28000007, 28000012},
    {26000055, 28000008, 26000016, 26000093, 26000032, 26000005, 26000002, 28000001},
    {28000004, 26000030, 26000000, 26000026, 26000041, 27000003, 28000003, 28000011},
    {26000035, 26000037, 26000006, 26000034, 26000015, 28000005, 28000012, 28000017},
    {26000067, 26000068, 26000063, 26000017, 26000077, 26000080, 28000002, 28000012},
};

// ---------------- match state ----------------
int g_seat = 0;
double g_opp_elixir = 6.0;
int g_opp_last_tick = 0;
std::vector<Id> g_revealed;                 // opponent cards seen
std::deque<Id> g_opp_recent;                // last 4 opponent plays
int g_opp_deck = -1;                        // identified deck index
std::vector<std::string> g_seen_events;     // native_event_id dedup
int g_last_lane = -1;                       // our last attack lane
int g_last_barrel_tick = -1000;
int g_last_push_tick = -1000;

void reset_state() {
    g_opp_elixir = 6.0;
    g_opp_last_tick = 0;
    g_revealed.clear();
    g_opp_recent.clear();
    g_opp_deck = -1;
    g_seen_events.clear();
    g_last_lane = -1;
    g_last_barrel_tick = -1000;
    g_last_push_tick = -1000;
}

// ---------------- small helpers ----------------
int dist2(int x1, int y1, int x2, int y2) {
    int dx = x1 - x2, dy = y1 - y2;
    return dx * dx + dy * dy;
}
int dist(int x1, int y1, int x2, int y2) {
    return static_cast<int>(std::sqrt(static_cast<double>(dist2(x1, y1, x2, y2))));
}
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

bool is_defensive_building(Id id) {
    return id == CANNON || id == TESLA || id == INFTOWER || id == BOMBTOWER ||
           id == TOMBSTONE || id == GOBCAGE;
}
bool is_siege(Id id) { return id == XBOW || id == MORTAR; }
bool is_spawn_building(Id id) { return id == GOBHUT || id == FURNACE; }
bool is_win_condition(Id id) {
    switch (id) {
        case HOG: case GIANT: case GOLEM: case BALLOON: case RG: case BATTLERAM:
        case RAMRIDER: case GOBGIANT: case EGIANT: case ELIXGOLEM: case ICEGOLEM:
        case WALLBREAKERS: case ROYALHOGS: case SKBALLOON: case LAVAHOUND:
        case MINER: case GOBDRILL: case GOBBARREL: case GRAVEYARD: case MORTAR:
        case XBOW: case MINIONGIANT:
            return true;
        default:
            return false;
    }
}
bool is_tank(Id id) {
    switch (id) {
        case GIANT: case GOLEM: case PEKKA: case MEGAKNIGHT: case GSKEL: case RG:
        case GOBGIANT: case EGIANT: case ELIXGOLEM: case ICEGOLEM: case LAVAHOUND:
        case KNIGHT: case VALKYRIE: case DARKPRINCE: case BOWLER: case RECRUITS:
        case RASCALS: case MONK: case BATTLEHEALER: case MINIONGIANT:
            return true;
        default:
            return false;
    }
}
bool is_swarm(Id id) {
    switch (id) {
        case SKELETONS: case SKARMY: case BATS: case GOBLINS: case GOBGANG:
        case SPEARGOBS: case MINIONS: case SKWARR: case RECRUITS: case ROYALHOGS:
        case WALLBREAKERS: case BARBARIANS: case EBARBS:
            return true;
        default:
            return false;
    }
}
bool is_support(Id id) {  // ranged / splash / air backing a push
    switch (id) {
        case MUSKETEER: case WIZARD: case BABYD: case ARCHER: case PRINCESS:
        case DARTGOB: case BOMBER: case ICEWIZ: case EWIZ: case HUNTER:
        case MAGICARCHER: case FIRECRACKER: case MEGAMINION: case MINIONS:
        case EDRAKE: case SKDRAGONS: case INFERNO_D: case WITCH: case NIGHTWITCH:
        case MOTHERWITCH: case BOWLER: case GOBDEMOLISHER: case FLYMACHINE:
        case ZAPPIES: case LITTLEPRINCE: case AQ: case PHOENIX: case BATTLEHEALER:
        case HEALSPIRIT: case MINIONGIANT: case CANNONCART: case SPARKY:
            return true;
        default:
            return false;
    }
}

// ---------------- unit view ----------------
struct U {
    Id eid = 0;
    int owner = 0;
    std::string name;
    int x = 0, y = 0, oy = 0;  // oy: depth from OUR baseline
    int hp = 0, maxhp = 0, shield = 0;
    bool air = false, bonly = false, splash = false, isbld = false;
    bool ta = false, tg = false;  // targets air / ground
    double dps = 0;
    int speed = 0;   // arena units per tick
    int range = 0;
    int count = 1;
    bool deploying = false;
};

std::vector<U> g_enemies, g_mates;
std::vector<const cr::Tower*> g_my_towers, g_opp_towers;
const cr::Tower* g_my_king = nullptr;
const cr::Tower* g_opp_king = nullptr;
const cr::Tower* g_my_pr[2] = {nullptr, nullptr};   // [left, right]
const cr::Tower* g_opp_pr[2] = {nullptr, nullptr};

U make_unit(const cr::Entity& e, int seat) {
    U u;
    u.eid = e.entity_id;
    u.owner = e.owner;
    u.name = e.name;
    if (e.position) { u.x = (*e.position)[0]; u.y = (*e.position)[1]; }
    u.oy = seat == 0 ? u.y : NR * 1000 - u.y;
    u.hp = e.hitpoints.value_or(0);
    u.maxhp = e.max_hitpoints.value_or(u.hp);
    u.shield = e.shield.value_or(0);
    u.isbld = e.entity_kind == "building";
    u.air = cr::cards::airborne(e.name);
    if (e.deployment_runtime) u.deploying = !e.deployment_runtime->complete.value_or(true);
    const cr::cards::Stats* st = cr::cards::find_by_unit(e.name);
    if (st) {
        u.count = st->count.value_or(1);
        u.bonly = st->buildings_only.value_or(false);
        u.splash = st->splash.value_or(false);
        u.ta = st->targets_air.value_or(false);
        u.tg = st->targets_ground.value_or(true);
        u.range = st->range.value_or(1000);
        u.speed = st->move_speed.value_or(0);
        double dmg = st->ranked_damage.value_or(0);
        double spd = st->hit_speed_ms.value_or(1200);
        u.dps = dmg * u.count * 1000.0 / std::max(1.0, spd);
        if (u.name.find("Inferno") != std::string::npos) u.dps *= 3.0;  // ramp approximation
        if (u.name == "ZapMachine") u.dps *= 1.2;
    } else {
        // spawned bodies (Skeleton, LavaPups, ...): rough defaults
        u.ta = true; u.tg = !u.air;
        u.range = 1000;
        u.speed = u.air ? 90 : 60;
        u.dps = 120;
        if (u.name == "LavaPups") { u.dps = 60; }
    }
    if (u.isbld) u.speed = 0;
    return u;
}

void build_views(const cr::Observation& obs) {
    g_enemies.clear(); g_mates.clear();
    g_my_towers.clear(); g_opp_towers.clear();
    g_my_king = g_opp_king = nullptr;
    g_my_pr[0] = g_my_pr[1] = g_opp_pr[0] = g_opp_pr[1] = nullptr;
    for (const auto& t : obs.towers) {
        bool mine = t.owner == g_seat;
        bool alive = t.active.value_or(false) && t.hitpoints.value_or(0) > 0;
        if (!alive) continue;
        if (mine) g_my_towers.push_back(&t); else g_opp_towers.push_back(&t);
        if (t.tower_kind == "king") {
            if (mine) g_my_king = &t; else g_opp_king = &t;
        } else if (t.tower_kind == "princess_left") {
            if (mine) g_my_pr[0] = &t; else g_opp_pr[0] = &t;
        } else if (t.tower_kind == "princess_right") {
            if (mine) g_my_pr[1] = &t; else g_opp_pr[1] = &t;
        }
    }
    for (const auto& e : obs.entities) {
        if (!e.position) continue;
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (e.hitpoints.value_or(0) <= 0) continue;
        U u = make_unit(e, g_seat);
        if (e.owner == g_seat) g_mates.push_back(u); else g_enemies.push_back(u);
    }
}

// tower helpers
const cr::Tower* nearest_tower(const std::vector<const cr::Tower*>& ts, int x, int y) {
    const cr::Tower* best = nullptr; int bd = 1 << 30;
    for (auto* t : ts) {
        if (!t->position) continue;
        int d = dist2(x, y, (*t->position)[0], (*t->position)[1]);
        if (d < bd) { bd = d; best = t; }
    }
    return best;
}
int tower_hp(const cr::Tower* t) { return t ? t->hitpoints.value_or(0) : 0; }

// ---------------- opponent model ----------------
void update_opp(const cr::Observation& obs) {
    double mult = obs.elixir_multiplier.value_or(1.0);
    int dt = obs.tick - g_opp_last_tick;
    if (dt > 0) {
        g_opp_elixir = std::min(10.0, g_opp_elixir + dt * mult / 56.0);
        g_opp_last_tick = obs.tick;
    }
    int opp = 1 - g_seat;
    for (const auto& ev : obs.events) {
        if (ev.owner.value_or(-1) != opp) continue;
        std::string nid;
        if (!ev.data.is_null()) {
            const auto& j = ev.data.get("native_event_id");
            if (!j.is_null()) nid = j.as<std::string>();
        }
        if (!nid.empty()) {
            if (std::find(g_seen_events.begin(), g_seen_events.end(), nid) != g_seen_events.end())
                continue;
            g_seen_events.push_back(nid);
        }
        Id cid = ev.card_id.value_or(0);
        if (cid == 0) continue;
        if (ev.event_type != "action_executed" && ev.event_type != "card_revealed") continue;
        double cost = 4.0;
        Id real = cid;
        if (!ev.data.is_null()) {
            const auto& ec = ev.data.get("effective_card_id");
            if (!ec.is_null()) real = static_cast<Id>(ec.number());
        }
        if (cid == MIRROR) {
            cost = 5.0;
        } else {
            const cr::cards::Card* c = cr::cards::find(real);
            if (c) cost = c->base_cost;
        }
        g_opp_elixir = std::max(0.0, g_opp_elixir - cost);
        g_opp_recent.push_back(real);
        while (g_opp_recent.size() > 4) g_opp_recent.pop_front();
        if (std::find(g_revealed.begin(), g_revealed.end(), real) == g_revealed.end())
            g_revealed.push_back(real);
    }
    // deck identification
    if (g_opp_deck < 0 && g_revealed.size() >= 3) {
        int match = -1, n = 0;
        for (int d = 0; d < 24; ++d) {
            bool ok = true;
            for (Id r : g_revealed) {
                bool found = false;
                for (int k = 0; k < 8; ++k) if (DECKS[d][k] == r) { found = true; break; }
                if (!found) { ok = false; break; }
            }
            if (ok) { match = d; ++n; }
        }
        if (n == 1) g_opp_deck = match;
    }
}

bool opp_has_in_hand(Id id) {
    if (g_opp_deck < 0) return false;
    for (int k = 0; k < 8; ++k) {
        if (DECKS[g_opp_deck][k] != id) continue;
        bool recent = false;
        for (Id r : g_opp_recent) if (r == id) { recent = true; break; }
        if (!recent) return true;
    }
    return false;
}

// ---------------- placement helpers ----------------
// Find a legal cell near (col,row); returns false if none within radius.
bool cell_near(const cr::Observation& obs, int slot, int col, int row, int radius,
               int& oc, int& orow) {
    col = clampi(col, 0, NC - 1); row = clampi(row, 0, NR - 1);
    if (obs.is_legal_cell(slot, col, row)) { oc = col; orow = row; return true; }
    for (int r = 1; r <= radius; ++r) {
        for (int dc = -r; dc <= r; ++dc) {
            for (int dr = -r; dr <= r; ++dr) {
                if (std::max(std::abs(dc), std::abs(dr)) != r) continue;
                int c = col + dc, rr = row + dr;
                if (c < 0 || c >= NC || rr < 0 || rr >= NR) continue;
                if (obs.is_legal_cell(slot, c, rr)) { oc = c; orow = rr; return true; }
            }
        }
    }
    return false;
}

int own_row_to_abs(int r) { return g_seat == 0 ? r : NR - 1 - r; }

// bridge cell for a lane (0=left x3500, 1=right x14500)
void bridge_cell(int lane, int& col, int& row) {
    col = lane == 0 ? 3 : 14;
    row = own_row_to_abs(15);
}

// ---------------- threat assessment ----------------
struct Threat {
    const U* u;
    double score;
    int ttt;          // ticks to reach our nearest tower (approx)
    bool on_our_side;
};

std::vector<Threat> g_threats;
double g_lane_pressure[2] = {0, 0};

double unit_value(const U& u) {
    return (u.hp + u.shield) * (0.5 + u.dps / 300.0);
}

void assess_threats() {
    g_threats.clear();
    g_lane_pressure[0] = g_lane_pressure[1] = 0;
    for (const auto& u : g_enemies) {
        if (u.isbld) {
            // enemy siege buildings threaten our towers from their side
            if (u.range >= 10000) {
                Threat th; th.u = &u; th.ttt = 0; th.on_our_side = false;
                th.score = 60.0 + u.dps / 10.0;
                g_threats.push_back(th);
            }
            continue;
        }
        const cr::Tower* t = nearest_tower(g_my_towers, u.x, u.y);
        if (!t || !t->position) continue;
        int tx = (*t->position)[0], ty = (*t->position)[1];
        int d = dist(u.x, u.y, tx, ty);
        bool ours = u.oy < 16000;
        int eff_d = d;
        if (!ours && !u.air) {
            // must cross a bridge first
            int bx = u.x < 9000 ? 3500 : 14500;
            int by = 16000;
            eff_d = dist(u.x, u.y, bx, by) + dist(bx, by, tx, ty);
        }
        int spd = std::max(20, u.speed);
        int ttt = eff_d / spd;
        if (u.range > 0 && d <= u.range + 500) ttt = 0;
        double sc = unit_value(u) / 1000.0 * 12.0 / (1.0 + ttt / 70.0);
        if (u.bonly) sc *= 1.6;
        if (u.range >= 8000) sc *= 1.6;   // princess-style long-range snipers
        if (ours) sc *= 1.5;
        if (u.deploying) sc *= 0.8;
        Threat th; th.u = &u; th.score = sc; th.ttt = ttt; th.on_our_side = ours;
        g_threats.push_back(th);
        // incoming lane pressure (enemy-half units heading our way)
        if (!ours && ttt < 400) {
            int l = u.x < 9000 ? 0 : 1;
            g_lane_pressure[l] += unit_value(u) / 1000.0 * 12.0 / (1.0 + ttt / 200.0);
        }
    }
    std::sort(g_threats.begin(), g_threats.end(),
              [](const Threat& a, const Threat& b) { return a.score > b.score; });
}

double total_threat() {
    double s = 0;
    for (const auto& t : g_threats) if (t.on_our_side || t.ttt < 80) s += t.score;
    return s;
}

// is this threat already being handled by our units/towers?
bool threat_covered(const U& u) {
    int covered = 0;
    for (const auto& m : g_mates) {
        if (m.isbld || m.deploying) continue;
        if (u.air && !m.ta) continue;
        if (!u.air && !m.tg) continue;
        if (dist(m.x, m.y, u.x, u.y) < 3000) ++covered;
    }
    return covered >= 2;
}

// ---------------- hand info ----------------
struct HandCard {
    int slot = -1;
    Id id = 0;
    double cost = 0;
    int form = 0;
    const cr::cards::Card* card = nullptr;
    const cr::cards::Stats* st = nullptr;
};
std::vector<HandCard> g_hand;

void read_hand(const cr::Observation& obs) {
    g_hand.clear();
    for (int s = 0; s < cr::hand_size; ++s) {
        if (!obs.hand_slots[s] || !obs.placements[s]) continue;
        const auto& p = *obs.placements[s];
        HandCard h;
        h.slot = s;
        h.id = p.effective_card_id.value_or(p.visible_card_id.value_or(0));
        if (h.id == 0) continue;
        h.cost = p.effective_cost.value_or(0);
        h.form = p.form_code.value_or(0);
        h.card = cr::cards::find(h.id);
        h.st = cr::cards::find_stats(h.id, h.form);
        if (!h.card) continue;
        g_hand.push_back(h);
    }
}

bool can_hit(const HandCard& h, const U& target) {
    if (!h.st) return false;
    if (h.card->kind == cr::cards::Kind::spell) return false;
    if (h.st->buildings_only.value_or(false)) return false;
    if (target.air && !h.st->targets_air.value_or(false)) return false;
    if (!target.air && !h.st->targets_ground.value_or(true)) return false;
    return true;
}

// ---------------- action candidates ----------------
struct Cand {
    double score = -1e9;
    int slot = -1;
    int col = 0, row = 0;
    bool ability = false;
    Id source = 0;
    std::string ability_id;
};

bool better(const Cand& a, const Cand& b) { return a.score > b.score; }

// pick legal cell for a defensive troop near a threat, with tower support & lead
bool defense_cell(const cr::Observation& obs, const HandCard& h, const U& t,
                  int& col, int& row) {
    // lead the target: it moves toward our towers while we deploy
    const cr::Tower* tw = nearest_tower(g_my_towers, t.x, t.y);
    int tx = t.x, ty = t.y;
    if (tw && tw->position) { tx = (*tw->position)[0]; ty = (*tw->position)[1]; }
    int lead = t.speed * 12;
    int dx = tx - t.x, dy = ty - t.y;
    int dl = std::max(1, dist(t.x, t.y, tx, ty));
    int px = t.x + dx * lead / dl;
    int py = t.y + dy * lead / dl;
    // pull toward center so both princess towers can help (kill zone)
    if (!t.air) px = px + (9000 - px) / 2;
    // depth: meet fast/building-targeting pushes forward, sit deep vs slow walks
    int oy = g_seat == 0 ? py : NR * 1000 - py;
    int max_oy = (t.bonly || t.speed >= 100 || t.air) ? 14000 : 11000;
    if (t.oy >= 16000 && !t.bonly && t.speed < 100) max_oy = 10000;
    if (oy > max_oy) {
        py = g_seat == 0 ? max_oy : NR * 1000 - max_oy;
    }
    int c = clampi(px / 1000, 0, NC - 1);
    int r = clampi(py / 1000, 0, NR - 1);
    if (cell_near(obs, h.slot, c, r, 4, col, row)) return true;
    // fallback: anywhere on our side near the threat's lane
    int fb_r = own_row_to_abs(11);
    int fb_c = t.x < 9000 ? 5 : 12;
    return cell_near(obs, h.slot, fb_c, fb_r, 6, col, row);
}

double counter_quality(const HandCard& h, const U& t) {
    if (!h.st) return 0;
    double my_dps = h.st->ranked_damage.value_or(0) * h.st->count.value_or(1) *
                    1000.0 / std::max(1.0, static_cast<double>(h.st->hit_speed_ms.value_or(1200)));
    if (my_dps <= 0) return 0.05;
    double ehp = t.hp + t.shield;
    double kill_t = ehp / my_dps;                       // seconds to kill threat
    double their_dps = t.dps;
    bool they_hit_us = (t.bonly ? false : (h.st->flying.value_or(false) ? t.ta : t.tg));
    // our deployed body hp (per unit x count)
    double my_ehp = h.st->ranked_hitpoints.value_or(500) * h.st->count.value_or(1);
    double die_t = they_hit_us ? my_ehp / std::max(1.0, their_dps) : 1e9;
    double q = die_t / (die_t + kill_t * 2.0);          // survive-vs-kill balance
    if (!they_hit_us) q += 0.25;
    if (h.st->splash.value_or(false)) {
        int near = 0;
        for (const auto& e : g_enemies)
            if (!e.isbld && dist(e.x, e.y, t.x, t.y) < 2500) ++near;
        if (near >= 3) q += 0.25;
    }
    if (t.splash && h.st->count.value_or(1) >= 5) q -= 0.35;
    if (h.st->range.value_or(0) >= 3500 && t.range <= 2000) q += 0.12;
    if (kill_t > 12.0) q *= 0.5;                        // too slow to matter
    // avoid feeding expensive swarms into a held cheap spell
    if ((h.id == SKARMY || h.id == BATS || h.id == GOBGANG) &&
        (opp_has_in_hand(ZAP) || opp_has_in_hand(LOG) || opp_has_in_hand(ARROWS)))
        q *= 0.6;
    return clampi(static_cast<int>(q * 100), 0, 150) / 100.0;
}

// ---------------- spell helpers ----------------
struct Cluster {
    int x = 0, y = 0;
    int n = 0;
    double hp_sum = 0;
    double kill_hp = 0;
    double value = 0;
    bool has_tower = false;
    const U* top = nullptr;
};

Cluster best_cluster(const std::vector<U>& units, int radius, double dmg, bool ground_only,
                     int side) {
    // side: 0 = our half (oy<16000), 1 = enemy half, 2 = anywhere
    Cluster best;
    for (const auto& c : units) {
        if (c.isbld) continue;
        if (ground_only && c.air) continue;
        if (side == 0 && c.oy >= 16000) continue;
        if (side == 1 && c.oy < 16000) continue;
        Cluster cl; cl.x = c.x; cl.y = c.y;
        for (const auto& u : units) {
            if (u.isbld) continue;
            if (ground_only && u.air) continue;
            if (dist(u.x, u.y, c.x, c.y) > radius) continue;
            cl.n++;
            cl.hp_sum += u.hp + u.shield;
            if (u.hp + u.shield <= dmg) cl.kill_hp += u.hp + u.shield;
            cl.value += unit_value(u);
            if (!cl.top || unit_value(u) > unit_value(*cl.top)) cl.top = &u;
        }
        if (cl.n > best.n || (cl.n == best.n && cl.value > best.value)) best = cl;
    }
    return best;
}

// ---------------- main decide ----------------
}  // namespace

void init(int seat) {
    g_seat = seat;
    reset_state();
}

cr::Action decide(const cr::Observation& obs) {
    g_seat = obs.owner;
    if (!obs.pending_actions.empty()) return cr::wait();
    update_opp(obs);
    build_views(obs);
    read_hand(obs);
    assess_threats();

    const double E = obs.effective_elixir.value_or(0.0);
    const bool overtime = obs.phase == "overtime";
    const bool tiebreak = obs.phase == "tiebreaker";
    const bool late = obs.tick > 6000;
    const double mult = obs.elixir_multiplier.value_or(1.0);
    const cr::Player& me = obs.own_player();
    const cr::Player& opp = obs.players[1 - g_seat];

    Cand best;

    auto consider_play = [&](const HandCard& h, int col, int row, double score) {
        if (score <= best.score) return;
        if (h.cost > E) return;
        int c, r;
        if (!cell_near(obs, h.slot, col, row, 3, c, r)) return;
        best.score = score; best.slot = h.slot; best.col = c; best.row = r;
        best.ability = false;
    };

    // ---------- tiebreaker: lowest tower drains; race or stall ----------
    if (tiebreak) {
        int my_min = 1 << 30, opp_min = 1 << 30;
        const cr::Tower* opp_low = nullptr;
        for (auto* t : g_my_towers) my_min = std::min(my_min, tower_hp(t));
        for (auto* t : g_opp_towers) {
            if (tower_hp(t) < opp_min) { opp_min = tower_hp(t); opp_low = t; }
        }
        if (opp_min >= my_min && opp_low && opp_low->position) {
            // we win the drain race if we hold; still chip with spells when possible
            for (const auto& h : g_hand) {
                if (h.card->kind != cr::cards::Kind::spell) continue;
                int cd = h.card->ranked_crown_damage;
                if (cd > 0 && opp_min <= cd && h.cost <= E) {
                    int c = (*opp_low->position)[0] / 1000, r = (*opp_low->position)[1] / 1000;
                    consider_play(h, c, r, 5000);
                }
            }
            if (best.score > 0) return cr::play(best.slot, best.col, best.row);
            return cr::wait();
        }
        // otherwise fall through: attack the lowest tower aggressively
    }

    // ---------- 1. tower finish with spell ----------
    for (const auto& h : g_hand) {
        if (h.card->kind != cr::cards::Kind::spell || h.cost > E) continue;
        int cd = h.card->ranked_crown_damage;
        if (cd <= 0) continue;
        for (auto* t : g_opp_towers) {
            if (!t->position) continue;
            if (tower_hp(t) <= cd) {
                double sc = 3000 + (overtime || tiebreak ? 2000 : 0);
                if (t->tower_kind == "king") sc += 3000;
                consider_play(h, (*t->position)[0] / 1000, (*t->position)[1] / 1000, sc);
            }
        }
    }
    if (best.score >= 3000) return cr::play(best.slot, best.col, best.row);

    // ---------- 2. emergency / value defense ----------
    double threat_sum = total_threat();
    bool emergency = false;
    for (const auto& th : g_threats) {
        if (th.on_our_side && (th.ttt < 60 || th.score > 50)) { emergency = true; break; }
        if (th.u->isbld && th.u->range >= 10000) { emergency = true; break; }
    }

    // defensive spells first (cheap swarm clears)
    for (const auto& h : g_hand) {
        if (h.card->kind != cr::cards::Kind::spell || h.cost > E) continue;
        Id id = h.id;
        double dmg = h.st ? h.st->ranked_damage.value_or(0) : 0;
        int radius = h.st ? h.st->spell_radius.value_or(2500) : 2500;
        if (id == LOG || id == BARBLOG) {
            Cluster cl = best_cluster(g_enemies, 2200, dmg, true, 0);
            if (cl.n >= 2 && cl.kill_hp >= 350) {
                int py = g_seat == 0 ? cl.y - 1600 : cl.y + 1600;
                consider_play(h, cl.x / 1000, clampi(py / 1000, 0, NR - 1),
                              120 + cl.kill_hp / 8.0);
            }
        } else if (id == ZAP || id == ARROWS || id == SNOWBALL) {
            Cluster cl = best_cluster(g_enemies, radius, dmg, false, 0);
            if (cl.n >= 2 && cl.kill_hp >= 250) {
                consider_play(h, cl.x / 1000, cl.y / 1000, 110 + cl.kill_hp / 8.0);
            }
            // reset inferno / sparky locked on our units
            if (id == ZAP) {
                for (const auto& e : g_enemies) {
                    if (e.name.find("Inferno") != std::string::npos || e.name == "ZapMachine") {
                        if (e.oy < 17000)
                            consider_play(h, e.x / 1000, e.y / 1000, 150);
                    }
                }
            }
        } else if (id == FIREBALL || id == ROYALDELIVERY) {
            Cluster cl = best_cluster(g_enemies, radius, dmg, false, 0);
            if (cl.n >= 2 && cl.hp_sum >= 1400) {
                consider_play(h, cl.x / 1000, cl.y / 1000, 100 + cl.value / 40.0);
            }
        } else if (id == FREEZE) {
            for (const auto& th : g_threats) {
                if (!th.on_our_side) continue;
                const cr::Tower* t = nearest_tower(g_my_towers, th.u->x, th.u->y);
                if (t && t->position &&
                    dist(th.u->x, th.u->y, (*t->position)[0], (*t->position)[1]) < 3000 &&
                    threat_sum > 80) {
                    consider_play(h, th.u->x / 1000, th.u->y / 1000, 200 + threat_sum);
                }
            }
        } else if (id == TORNADO) {
            // pull a cluster away from our princess toward the center kill zone
            for (const auto& th : g_threats) {
                if (!th.on_our_side || th.u->bonly) continue;
                const cr::Tower* t = nearest_tower(g_my_towers, th.u->x, th.u->y);
                if (t && t->position && t->tower_kind != "king" &&
                    dist(th.u->x, th.u->y, (*t->position)[0], (*t->position)[1]) < 4000 &&
                    threat_sum > 60) {
                    int px = 9000, py = g_seat == 0 ? 9500 : NR * 1000 - 9500;
                    consider_play(h, px / 1000, py / 1000, 130 + threat_sum / 2);
                }
            }
        } else if (id == ROCKET || id == LIGHTNING) {
            Cluster cl = best_cluster(g_enemies, radius, dmg, false, 0);
            if (cl.n >= 3 && cl.hp_sum >= 3000) {
                consider_play(h, cl.x / 1000, cl.y / 1000, 120 + cl.value / 50.0);
            }
        } else if (id == POISON) {
            Cluster cl = best_cluster(g_enemies, radius, 9999, false, 0);
            if (cl.n >= 3 && cl.hp_sum >= 2000) {
                consider_play(h, cl.x / 1000, cl.y / 1000, 90 + cl.value / 60.0);
            } else if (cl.n >= 3 && cl.hp_sum >= 300) {
                const cr::Tower* t = nearest_tower(g_my_towers, cl.x, cl.y);
                if (t && t->position &&
                    dist(cl.x, cl.y, (*t->position)[0], (*t->position)[1]) < 5000)
                    consider_play(h, cl.x / 1000, cl.y / 1000, 125 + cl.value / 40.0);
            }
        }
    }

    // defensive troops / buildings
    for (const auto& th : g_threats) {
        if (th.score < 6) break;
        if (threat_covered(*th.u) && th.score < 60) continue;
        const U& t = *th.u;
        for (const auto& h : g_hand) {
            if (h.cost > E) continue;
            if (h.card->kind == cr::cards::Kind::spell) continue;
            if (is_siege(h.id) || h.id == COLLECTOR || is_spawn_building(h.id)) continue;
            if (is_defensive_building(h.id)) {
                if (t.bonly || th.score > 60) {
                    int c = 8, r = own_row_to_abs(11);
                    double sc = th.score * 1.5 + (t.bonly ? 50 : 0);
                    consider_play(h, c, r, sc);
                }
                continue;
            }
            if (!can_hit(h, t)) continue;
            double q = counter_quality(h, t);
            if (q <= 0.05) continue;
            double sc = th.score * q * 1.8 / (1.0 + h.cost * 0.10);
            if (h.form == 1) sc *= 1.15;
            int c, r;
            if (defense_cell(obs, h, t, c, r)) {
                // tower support bonus
                const cr::Tower* tw = nearest_tower(g_my_towers, c * 1000 + 500, r * 1000 + 500);
                if (tw && tw->position &&
                    dist(c * 1000 + 500, r * 1000 + 500, (*tw->position)[0], (*tw->position)[1]) < 6500)
                    sc += 12;
                consider_play(h, c, r, sc);
            }
        }
    }

    // ---------- 2b. pre-defense vs pushes forming on the enemy half ----------
    double max_pressure = std::max(g_lane_pressure[0], g_lane_pressure[1]);
    if (max_pressure > 25.0 && !emergency) {
        int pl = g_lane_pressure[0] >= g_lane_pressure[1] ? 0 : 1;
        int lane_def = 0;
        for (const auto& m : g_mates)
            if (m.oy > 7000 && m.oy < 14500 && (m.x < 9000) == (pl == 0)) ++lane_def;
        const U* inc = nullptr;
        for (const auto& e : g_enemies) {
            if (e.isbld || e.oy < 16000) continue;
            if ((e.x < 9000) != (pl == 0)) continue;
            if (!inc || unit_value(e) > unit_value(*inc)) inc = &e;
        }
        if (lane_def < 2 && inc) {
            for (const auto& h : g_hand) {
                if (h.cost > E - 1.5) continue;
                if (is_defensive_building(h.id)) {
                    bool has_bonly = false;
                    for (const auto& e : g_enemies)
                        if (!e.isbld && e.oy >= 15000 && e.bonly) { has_bonly = true; break; }
                    consider_play(h, 8, own_row_to_abs(11),
                                  30 + max_pressure * 0.5 + (has_bonly ? 30 : 0));
                } else if (h.card->kind == cr::cards::Kind::troop && can_hit(h, *inc) &&
                           !is_win_condition(h.id) && h.cost <= 5) {
                    double q = counter_quality(h, *inc);
                    int c = pl == 0 ? 5 : 12;
                    consider_play(h, c, own_row_to_abs(11), (40 + max_pressure * 0.6) * q);
                }
            }
        }
    }

    // ---------- 3. abilities: scored candidate (defense can override) ----------
    // ability_sources is the authoritative legality mask (not the `available` flag).
    for (Id src_id : obs.ability_sources) {
        const cr::Ability* ab = nullptr;
        for (const auto& a : me.abilities)
            if (a.source_entity == src_id) { ab = &a; break; }
        if (!ab) continue;
        double cost = ab->elixir_cost.value_or(0);
        if (cost > E) continue;
        const U* src = nullptr;
        for (const auto& m : g_mates) if (m.eid == src_id) { src = &m; break; }
        bool engaged = false;
        double near_val = 0;
        if (src) {
            for (const auto& e : g_enemies) {
                if (e.isbld) continue;
                if (dist(src->x, src->y, e.x, e.y) < 6500) { engaged = true; near_val += unit_value(e); }
            }
            const cr::Tower* ot = nearest_tower(g_opp_towers, src->x, src->y);
            bool at_tower = ot && ot->position &&
                            dist(src->x, src->y, (*ot->position)[0], (*ot->position)[1]) < 5500;
            bool hurt = src->hp < src->maxhp * 0.6;
            engaged = engaged || at_tower || hurt || src->oy > 17000;
            if (engaged) {
                double sc = 135 + near_val / 50.0 + (at_tower ? 50 : 0) + (hurt ? 35 : 0);
                if (emergency && src->oy < 16000) sc += 55;
                const std::string& aid = ab->ability_id;
                if (aid == "MightyMinerLaneSwitch" && src->oy <= 16000) continue;
                if (aid == "BalloonHero_Ability" && !at_tower) continue;
                if (sc > best.score) {
                    best.score = sc; best.ability = true;
                    best.source = src_id; best.ability_id = aid;
                }
            }
        }
    }

    // ---------- 4. offensive spells ----------
    // support our push: hit defenders near our units on enemy half
    const U* push = nullptr;
    bool opp_pr_alive = g_opp_pr[0] || g_opp_pr[1];
    for (const auto& m : g_mates) {
        if (m.isbld || m.oy < 15000) continue;
        if (m.hp < 800 && !m.bonly) continue;  // spawned chips are not a push anchor
        if (opp_pr_alive && g_opp_king && g_opp_king->position &&
            dist(m.x, m.y, (*g_opp_king->position)[0], (*g_opp_king->position)[1]) < 5500)
            continue;  // dying at the king tower is not a push
        if (!push || m.oy > push->oy) push = &m;
    }
    for (const auto& h : g_hand) {
        if (h.card->kind != cr::cards::Kind::spell || h.cost > E) continue;
        Id id = h.id;
        double dmg = h.st ? h.st->ranked_damage.value_or(0) : 0;
        int radius = h.st ? h.st->spell_radius.value_or(2500) : 2500;
        if (id == GOBBARREL) {
            const cr::Tower* t = nullptr;
            for (int l = 0; l < 2; ++l) {
                const cr::Tower* cand = g_opp_pr[l];
                if (!cand) continue;
                if (!t || tower_hp(cand) < tower_hp(t)) t = cand;
            }
            if (t && t->position && obs.tick - g_last_barrel_tick > 120 &&
                !emergency && max_pressure < 60) {
                double sc = 70;
                if (g_opp_deck >= 0 && !opp_has_in_hand(LOG) && !opp_has_in_hand(ARROWS) &&
                    !opp_has_in_hand(ZAP))
                    sc += 45;
                if (opp_has_in_hand(LOG) || opp_has_in_hand(ARROWS) || opp_has_in_hand(ZAP))
                    sc -= 40;
                if (push && push->oy > 18000) sc += 30;
                if (E >= 8) sc += 20;
                consider_play(h, (*t->position)[0] / 1000, (*t->position)[1] / 1000, sc);
            }
        } else if (id == GRAVEYARD) {
            const cr::Tower* t = nullptr;
            for (int l = 0; l < 2; ++l) {
                const cr::Tower* cand = g_opp_pr[l];
                if (!cand) continue;
                if (!t || tower_hp(cand) < tower_hp(t)) t = cand;
            }
            if (!t) t = g_opp_king;
            if (t && t->position && !emergency && max_pressure < 60) {
                bool tank_ready = push && push->oy > 18000 && push->hp > 1000;
                bool chip = E >= 9 && !opp_has_in_hand(POISON);
                if (tank_ready || chip) {
                    double sc = tank_ready ? 160 : 80;
                    if (opp_has_in_hand(POISON)) sc -= 60;
                    consider_play(h, (*t->position)[0] / 1000, (*t->position)[1] / 1000, sc);
                }
            }
        } else if (id == MINER || id == GOBDRILL) {
            // handled as troops below (they are troop-kind win conditions)
        } else if (id == FIREBALL || id == ROCKET || id == LIGHTNING || id == LOG ||
                   id == ZAP || id == ARROWS || id == SNOWBALL || id == BARBLOG ||
                   id == POISON || id == EARTHQUAKE) {
            if (!push) continue;
            Cluster cl = best_cluster(g_enemies, radius, dmg, id == LOG || id == BARBLOG, 1);
            if (cl.n == 0) continue;
            if (dist(cl.x, cl.y, push->x, push->y) > 6500) continue;
            double sc = 0;
            if (id == ZAP) {
                for (const auto& e : g_enemies) {
                    if ((e.name.find("Inferno") != std::string::npos || e.name == "ZapMachine") &&
                        dist(e.x, e.y, push->x, push->y) < 5000)
                        sc = std::max(sc, 160.0);
                }
                if (cl.n >= 3 && cl.kill_hp >= 300) sc = std::max(sc, 100 + cl.kill_hp / 10.0);
            } else if (id == LOG || id == BARBLOG) {
                if (cl.n >= 2 && cl.kill_hp >= 300) sc = 110 + cl.kill_hp / 8.0;
            } else if (id == FIREBALL) {
                if (cl.n >= 2 && cl.hp_sum >= 1000) sc = 110 + cl.value / 45.0;
            } else if (id == ROCKET) {
                if (cl.n >= 2 && cl.hp_sum >= 2200) sc = 120 + cl.value / 50.0;
            } else if (id == LIGHTNING) {
                if (cl.top && cl.top->hp >= 1100 && cl.n >= 2) sc = 130 + cl.value / 50.0;
            } else if (id == ARROWS || id == SNOWBALL) {
                if (cl.n >= 2 && cl.kill_hp >= 250) sc = 100 + cl.kill_hp / 9.0;
            } else if (id == POISON) {
                if (cl.n >= 2 && cl.hp_sum >= 1200) sc = 95 + cl.value / 60.0;
            } else if (id == EARTHQUAKE) {
                for (const auto& e : g_enemies) {
                    if (e.isbld && dist(e.x, e.y, push->x, push->y) < 6000)
                        sc = std::max(sc, 140.0);
                }
            }
            if (sc > 0) {
                int py = cl.y;
                if (id == LOG || id == BARBLOG) py = g_seat == 0 ? cl.y - 1600 : cl.y + 1600;
                consider_play(h, cl.x / 1000, clampi(py / 1000, 0, NR - 1), sc);
            }
        } else if (id == FREEZE) {
            if (push && push->oy > 19000) {
                const cr::Tower* t = nearest_tower(g_opp_towers, push->x, push->y);
                if (t && t->position &&
                    dist(push->x, push->y, (*t->position)[0], (*t->position)[1]) < 4500) {
                    int near_def = 0;
                    for (const auto& e : g_enemies)
                        if (!e.isbld && dist(e.x, e.y, push->x, push->y) < 3500) ++near_def;
                    if (near_def >= 1 || push->hp < push->maxhp * 0.5)
                        consider_play(h, (*t->position)[0] / 1000, (*t->position)[1] / 1000,
                                      170 + near_def * 20);
                }
            }
        } else if (id == RAGE) {
            int n = 0; int sx = 0, sy = 0;
            for (const auto& m : g_mates) {
                if (m.isbld || m.oy < 16000) continue;
                if (push && dist(m.x, m.y, push->x, push->y) < 4000) { n++; sx += m.x; sy += m.y; }
            }
            if (n >= 2) consider_play(h, (sx / n) / 1000, (sy / n) / 1000, 120 + n * 15);
        } else if (id == TORNADO) {
            // group defenders onto our splash push
            if (push) {
                Cluster cl = best_cluster(g_enemies, 5000, 0, false, 1);
                if (cl.n >= 3 && dist(cl.x, cl.y, push->x, push->y) < 5500)
                    consider_play(h, push->x / 1000, push->y / 1000, 110);
            }
        }
    }

    // overtime / tiebreak: spell chip on the lowest tower (sudden death)
    if ((overtime || tiebreak) && !emergency && max_pressure < 30) {
        const cr::Tower* low = nullptr;
        for (auto* t : g_opp_towers)
            if (!low || tower_hp(t) < tower_hp(low)) low = t;
        if (low && low->position) {
            for (const auto& h : g_hand) {
                if (h.card->kind != cr::cards::Kind::spell || h.cost > E - 1.5) continue;
                int cd = h.card->ranked_crown_damage;
                if (cd <= 0) continue;
                double sc = 55 + (tower_hp(low) <= cd * 2 ? 35 : 0);
                consider_play(h, (*low->position)[0] / 1000, (*low->position)[1] / 1000, sc);
            }
        }
    }

    // punish enemy stacks forming at the river on their side
    for (const auto& h : g_hand) {
        if (h.card->kind != cr::cards::Kind::spell || h.cost > E) continue;
        Id id = h.id;
        if (id != FIREBALL && id != POISON && id != ROCKET && id != LIGHTNING &&
            id != LOG && id != BARBLOG && id != ARROWS)
            continue;
        double dmg = h.st ? h.st->ranked_damage.value_or(0) : 0;
        int radius = h.st ? h.st->spell_radius.value_or(2500) : 2500;
        Cluster cl = best_cluster(g_enemies, radius, dmg, id == LOG || id == BARBLOG, 1);
        if (cl.n < 3) continue;
        bool small_spell = (id == ARROWS || id == ZAP || id == SNOWBALL || id == LOG || id == BARBLOG);
        if (small_spell ? (cl.kill_hp < 400) : (cl.hp_sum < 1200)) continue;
        int oy = g_seat == 0 ? cl.y : NR * 1000 - cl.y;
        if (oy < 16000 || oy > 19500) continue;
        consider_play(h, cl.x / 1000, cl.y / 1000, 80 + cl.value / 60.0);
    }

    // ---------- 5. offense: pushes & support ----------
    // choose lane
    auto lane_score = [&](int l) {
        double s = 0;
        const cr::Tower* t = g_opp_pr[l];
        if (!t) s += 3000;                       // princess down -> king exposed
        else s += (4858 - tower_hp(t)) * 0.8;
        for (const auto& m : g_mates) {
            if (m.isbld) continue;
            bool in_lane = (m.x < 9000) == (l == 0);
            if (in_lane && m.oy > 14000) s += 700;
        }
        for (const auto& e : g_enemies) {
            bool in_lane = (e.x < 9000) == (l == 0);
            if (!in_lane) continue;
            if (e.isbld && e.oy > 16000) s -= 1200;
            else if (!e.isbld && e.oy > 15000) s -= 350;
        }
        if (g_last_lane >= 0 && g_last_lane != l) s += 250;
        return s;
    };
    int lane = lane_score(0) >= lane_score(1) ? 0 : 1;

    bool counterpush = false;
    for (const auto& m : g_mates) {
        if (!m.isbld && m.oy > 12000 && m.oy < 17000 && m.hp > 600) { counterpush = true; break; }
    }
    bool opp_poor = g_opp_elixir <= 3.5;
    bool leading = me.crowns > opp.crowns;
    bool behind = me.crowns < opp.crowns;
    bool normal_end = obs.phase == "normal" && obs.tick > 3000;
    bool push_ok = !emergency && max_pressure < 45 &&
                   (E >= 9.0 || (E >= 6.5 && opp_poor) || counterpush ||
                    (mult >= 2.0 && E >= 7.5) || late || (push && E >= 6.0) ||
                    (behind && E >= 6.0) || (E >= 7.5 && max_pressure < 15));
    if (leading && normal_end && !counterpush && E < 9.5) push_ok = false;

    // support an existing push
    if (push && push->oy > 15500 && push->hp > 1000 && E >= 4.0 && !emergency) {
        for (const auto& h : g_hand) {
            if (h.card->kind != cr::cards::Kind::troop || h.cost > E - 1.5) continue;
            if (!is_support(h.id) && !is_tank(h.id)) continue;
            if (is_win_condition(h.id) && h.st && h.st->buildings_only.value_or(false)) continue;
            int oy = clampi(push->oy - 2500, 2000, 15000);
            int c = clampi(push->x / 1000 + (push->x < 9000 ? 1 : -1), 0, NC - 1);
            int r = own_row_to_abs(oy / 1000);
            double sc = 80 + push->oy / 400.0;
            if (h.st && h.st->targets_air.value_or(false)) sc += 10;
            consider_play(h, c, r, sc);
        }
    }

    // support a tank building up on our half
    if (!emergency && E >= 6.0) {
        const U* tank = nullptr;
        for (const auto& m : g_mates) {
            if (m.isbld || !m.bonly || m.hp < 2000) continue;
            if (m.oy < 3000 || m.oy > 15000) continue;
            if (!tank || m.oy > tank->oy) tank = &m;
        }
        if (tank) {
            for (const auto& h : g_hand) {
                if (h.card->kind != cr::cards::Kind::troop || h.cost > E - 2.0) continue;
                if (!is_support(h.id)) continue;
                int oy = clampi(tank->oy - 2200, 1000, 14000);
                int c = clampi(tank->x / 1000, 0, NC - 1);
                int r = own_row_to_abs(oy / 1000);
                consider_play(h, c, r, 75 + tank->oy / 500.0);
            }
        }
    }

    // start a new push with a win condition
    bool opp_bld_in_hand = false;
    if (g_opp_deck >= 0) {
        for (int k = 0; k < 8; ++k) {
            Id c = DECKS[g_opp_deck][k];
            if (is_defensive_building(c) && opp_has_in_hand(c)) { opp_bld_in_hand = true; break; }
        }
    }
    if (push_ok) {
        for (const auto& h : g_hand) {
            if (h.cost > E) continue;
            Id id = h.id;
            if (h.card->kind == cr::cards::Kind::building) {
                if (is_siege(id) && !emergency && E >= 7) {
                    int c = lane == 0 ? 3 : 14;
                    bool placed = false;
                    for (int dr : {15, 14, 13}) {
                        int r = own_row_to_abs(dr);
                        if (obs.is_legal_cell(h.slot, c, r)) {
                            consider_play(h, c, r, 95 + lane_score(lane) / 60.0);
                            placed = true;
                            break;
                        }
                    }
                    if (!placed) {
                        for (int dc : {-1, 1}) {
                            int r = own_row_to_abs(15);
                            if (obs.is_legal_cell(h.slot, c + dc, r)) {
                                consider_play(h, c + dc, r, 85 + lane_score(lane) / 60.0);
                                placed = true;
                                break;
                            }
                        }
                    }
                    if (!placed) {
                        int r = own_row_to_abs(15);
                        consider_play(h, c, r, 80 + lane_score(lane) / 60.0);
                    }
                }
                continue;
            }
            if (h.card->kind != cr::cards::Kind::troop) continue;
            if (!is_win_condition(id)) continue;
            double sc = 90 + lane_score(lane) / 60.0;
            if (opp_poor) sc += 35;
            if (counterpush) sc += 25;
            if (overtime) sc += 25;
            if (h.form == 1) sc *= 1.2;
            if (h.st && h.st->buildings_only.value_or(false)) {
                sc += opp_bld_in_hand ? -45 : 25;
            }
            int c, r;
            if (id == MINER || id == GOBDRILL) {
                const cr::Tower* t = g_opp_pr[lane] ? g_opp_pr[lane] : g_opp_king;
                if (!t || !t->position) continue;
                c = (*t->position)[0] / 1000; r = (*t->position)[1] / 1000;
                sc += 20;
            } else if (id == GOLEM || id == LAVAHOUND || id == ELIXGOLEM || id == EGIANT) {
                c = lane == 0 ? 3 : 14; r = own_row_to_abs(1);
                if (E < 9.5 && !late && !opp_poor) sc -= 40;
            } else {
                bridge_cell(lane, c, r);
                if (id == BALLOON || id == SKBALLOON) {
                    // air: can place a bit forward
                    r = own_row_to_abs(15);
                }
            }
            if (id == HOG || id == BATTLERAM || id == RAMRIDER || id == WALLBREAKERS ||
                id == ROYALHOGS) {
                if (obs.tick - g_last_push_tick < 60) sc -= 50;
            }
            consider_play(h, c, r, sc);
        }
    }

    // ---------- 6. buildings / collector / cycle / leak ----------
    bool have_collector = false;
    for (const auto& m : g_mates) if (m.isbld && m.name.find("ElixirCollector") != std::string::npos) have_collector = true;
    for (const auto& h : g_hand) {
        if (h.cost > E) continue;
        Id id = h.id;
        if (id == COLLECTOR && !have_collector && !emergency && E >= 8 && obs.tick < 5600) {
            consider_play(h, 8, own_row_to_abs(2), 85);
        } else if (is_spawn_building(id) && !emergency && E >= 7) {
            int sl = lane;
            for (const auto& m : g_mates)
                if (m.isbld && m.oy > 6000 && m.oy < 11000 && (m.x < 9000) == (sl == 0)) {
                    sl = 1 - sl;
                    break;
                }
            consider_play(h, sl == 0 ? 3 : 14, own_row_to_abs(8), 72);
        } else if (is_defensive_building(id) && emergency) {
            consider_play(h, 8, own_row_to_abs(11), 60 + threat_sum);
        }
    }

    // leak prevention / cycling: at high elixir play cheapest useful card in the back
    if (E >= 9.2 && !emergency) {
        const HandCard* cheap = nullptr;
        for (const auto& h : g_hand) {
            if (h.card->kind == cr::cards::Kind::building && !is_spawn_building(h.id) && h.id != COLLECTOR)
                continue;
            if (!cheap || h.cost < cheap->cost) cheap = &h;
        }
        if (cheap) {
            int c = 8, r = own_row_to_abs(1);
            double sc = 35;
            if (cheap->card->kind == cr::cards::Kind::spell) {
                // cycle spell onto enemy tower for chip
                const cr::Tower* t = g_opp_pr[lane] ? g_opp_pr[lane] : g_opp_king;
                if (t && t->position) { c = (*t->position)[0] / 1000; r = (*t->position)[1] / 1000; }
                sc = 32;
            } else if (is_support(cheap->id)) {
                c = lane == 0 ? 3 : 14; r = own_row_to_abs(3);
                sc = 38;
            }
            consider_play(*cheap, c, r, sc);
        }
    }

    if (best.slot >= 0 && !best.ability) {
        // remember attack lane / timing for win-condition plays
        for (const auto& h : g_hand) {
            if (h.slot == best.slot && is_win_condition(h.id)) {
                g_last_lane = lane;
                g_last_push_tick = obs.tick;
                if (h.id == GOBBARREL) g_last_barrel_tick = obs.tick;
            }
        }
        return cr::play(best.slot, best.col, best.row);
    }
    if (best.ability) return cr::activate_ability(best.source, best.ability_id);
    return cr::wait();
}