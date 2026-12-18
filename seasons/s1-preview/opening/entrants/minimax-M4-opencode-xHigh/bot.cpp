// S1 handwritten C++ bot: heuristic candidate generation + short-horizon
// micro-simulation for placement scoring, opponent elixir / deck tracking.
#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using cr::cards::Stats;

bool debug_on() {
    static const bool on = std::getenv("CRBOT_DEBUG") != nullptr;
    return on;
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kRiver = 16000.0;
constexpr double kBridgeL = 3500.0, kBridgeR = 14500.0, kCenter = 9000.0;
constexpr double kKingY = 3000.0, kPrinY = 6500.0, kEKingY = 29000.0, kEPrinY = 25500.0;
constexpr double kTowerRange = 7500.0, kTowerHit = 0.8, kKingHit = 1.0, kTowerDmg = 173.0;
constexpr double kTowerR = 1000.0, kTroopR = 350.0;
constexpr double kSight = 6000.0;
constexpr double kHorizon = 8.0, kLongHorizon = 13.0, kDt = 0.1;
constexpr double kTerminal = 0.75;  // a body still on the board is worth less than its price

constexpr std::int64_t kDecks[24][8] = {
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

constexpr std::int64_t kS1Cards[] = {
    26000000, 26000001, 26000002, 26000003, 26000004, 26000005, 26000006, 26000007, 26000008,
    26000009, 26000010, 26000011, 26000012, 26000013, 26000014, 26000015, 26000016, 26000017,
    26000018, 26000019, 26000020, 26000021, 26000023, 26000024, 26000025, 26000026, 26000027,
    26000029, 26000030, 26000031, 26000032, 26000033, 26000034, 26000035, 26000036, 26000037,
    26000038, 26000039, 26000040, 26000041, 26000042, 26000043, 26000044, 26000046, 26000047,
    26000048, 26000049, 26000050, 26000051, 26000052, 26000053, 26000054, 26000055, 26000056,
    26000057, 26000058, 26000059, 26000060, 26000061, 26000062, 26000063, 26000064, 26000065,
    26000067, 26000068, 26000072, 26000074, 26000077, 26000080, 26000083, 26000084, 26000085,
    26000087, 26000093, 26000095, 26000102, 26000107, 27000000, 27000001, 27000002, 27000003,
    27000004, 27000006, 27000007, 27000008, 27000009, 27000010, 27000012, 27000013, 28000000,
    28000001, 28000002, 28000003, 28000004, 28000005, 28000007, 28000008, 28000009, 28000010,
    28000011, 28000012, 28000014, 28000015, 28000016, 28000017, 28000018};

enum { kTroop = 0, kBuilding = 1, kSpell = 2 };

struct CardInfo {
    std::int64_t id = 0;
    int form = 0;
    int cost = 0;
    int kind = kTroop;
    int hp = 0, dmg = 0, hit_ms = 1000, range = 0, count = 1, waves = 1;
    double speed = 0;
    bool flying = false, can_air = false, can_ground = true, bld_only = false, splash = false;
    int radius = 0;
    int crown = 0;
    double dps = 0;
    double value = 0;
    double spell_dmg = 0;
    bool is_tank = false, is_wincon = false;
};

struct Unit {
    int id = 0;
    int team = 0;  // 0 = me, 1 = enemy
    double x = 0, y = 0;
    double hp = 0, maxhp = 0, shield = 0;
    bool building = false, tower = false, flying = false, active = true;
    double dmg = 0, hit = 1.0, range = 0, speed = 0;
    bool can_air = false, can_ground = true, bld_only = false, splash = false;
    double splash_r = 0;
    double deploy = 0, cd = 0;
    double radius = kTroopR;
    double value = 0;
    bool alive = true;
};

// ------------------------------------------------------------------ card db
struct NameStats {
    const Stats* st;
    int cost;
};

std::map<std::string, std::vector<NameStats>>& name_table() {
    static std::map<std::string, std::vector<NameStats>> table = [] {
        std::map<std::string, std::vector<NameStats>> t;
        for (auto id : kS1Cards) {
            const auto* card = cr::cards::find(id);
            if (!card) continue;
            for (int form = 0; form <= 2; ++form) {
                const Stats* st = cr::cards::find_stats(id, form);
                if (!st || st->unit.empty()) continue;
                t[std::string(st->unit)].push_back({st, card->base_cost});
            }
        }
        return t;
    }();
    return table;
}

const std::pair<std::string_view, std::int64_t> kAlias[] = {
    {"ElixirGolem1", 26000067},          {"ElixirGolem2", 26000067},
    {"ElixirGolem4", 26000067},          {"Graveyard_rework_Skeleton", 26000010},
    {"Furnace_rework", 27000010},        {"Ram", 26000036},
    {"SkeletonDragon", 26000080},        {"PhoenixEgg", 26000087},
    {"Ghost_EV1_Summon_Left", 26000050}, {"Ghost_EV1_Summon_Right", 26000050},
    {"Witch_EV1_Healing_Skeleton", 26000010}, {"LavaPups", 26000005},
    {"Skeleton", 26000010},              {"Goblin_Stab", 26000002},
    {"Minion", 26000005},                {"SpearGoblin", 26000019},
    {"Barbarian", 26000008},             {"Bat", 26000049},
    {"Recruit", 26000047},               {"RascalBoy", 26000053},
    {"MiniZapMachine", 26000052},        {"YetAnotherBat", 26000049},
};

bool is_charge_unit(std::string_view name) {
    return name == "Prince" || name == "DarkPrince" || name == "DarkPrinceHero" ||
           name == "BattleRam" || name == "BattleRam_EV1" || name == "RamRider" || name == "Ram";
}

const Stats* stats_for_unit(std::string_view name, int maxhp, int* cost_out) {
    auto& table = name_table();
    auto it = table.find(std::string(name));
    const Stats* best = nullptr;
    int best_cost = 0;
    if (it != table.end() && !it->second.empty()) {
        int best_diff = 1 << 30;
        for (const auto& entry : it->second) {
            int hp = entry.st->ranked_hitpoints.value_or(0);
            int diff = hp > 0 ? std::abs(hp - maxhp) : 100000;
            if (diff < best_diff) {
                best_diff = diff;
                best = entry.st;
                best_cost = entry.cost;
            }
        }
    } else {
        for (const auto& alias : kAlias) {
            if (alias.first != name) continue;
            const auto* card = cr::cards::find(alias.second);
            best = cr::cards::find_stats(alias.second, 0);
            best_cost = card ? card->base_cost : 0;
            break;
        }
    }
    if (cost_out) *cost_out = best_cost;
    return best;
}

double unit_value(double hp, double dps, int range, bool building) {
    double v;
    if (dps < 1.0) {
        v = hp / 600.0;
    } else {
        v = std::sqrt(std::max(1.0, hp) * dps) / 210.0;
        if (range >= 2500) v *= 1.25;
        if (building) v *= 0.9;
    }
    return v;
}

// A body is never worth more than the elixir paid for it, and a swarm card is
// worth its cost in total, not per body.
double capped_value(double raw, double cost, int count) {
    if (cost <= 0) return raw;
    double cap = cost / std::max(1, count);
    return std::min(raw, cap);
}

CardInfo make_card(std::int64_t id, int form) {
    CardInfo c;
    c.id = id;
    c.form = form;
    const auto* card = cr::cards::find(id);
    const Stats* st = cr::cards::find_stats(id, form);
    if (!st && form != 0) st = cr::cards::find_stats(id, 0);
    if (card) {
        c.kind = card->kind == cr::cards::Kind::troop ? kTroop
                 : card->kind == cr::cards::Kind::building ? kBuilding : kSpell;
        c.crown = card->ranked_crown_damage;
        c.cost = card->base_cost;
    }
    if (st) {
        c.hp = st->ranked_hitpoints.value_or(0);
        c.dmg = st->ranked_damage.value_or(0);
        c.hit_ms = st->hit_speed_ms.value_or(1000);
        c.range = st->range.value_or(0);
        c.speed = st->move_speed.value_or(0) * 20.0;
        if (id == 26000016 || id == 26000027 || id == 26000036 || id == 26000051)
            c.speed *= 2.0;  // prince / dark prince / battle ram / ram rider charge
        c.count = std::max(1, st->count.value_or(1));
        c.flying = st->flying.value_or(false);
        c.can_air = st->targets_air.value_or(false);
        c.can_ground = st->targets_ground.value_or(false);
        c.bld_only = st->buildings_only.value_or(false);
        c.splash = st->splash.value_or(false);
        c.radius = st->spell_radius.value_or(0);
        c.waves = std::max(1, st->damage_waves.value_or(1));
    }
    if (c.kind == kSpell) {
        if (c.dmg > 0) {
            c.spell_dmg = static_cast<double>(c.dmg) * c.waves;
        } else {
            switch (id) {
                case 28000009: c.spell_dmg = 1200; break;  // poison
                case 28000012: c.spell_dmg = 133; break;   // tornado
                case 28000014: c.spell_dmg = 390; break;   // earthquake
                case 28000007: c.spell_dmg = 1689; break;  // lightning
                default: c.spell_dmg = 0; break;
            }
        }
    } else {
        c.dps = c.hit_ms > 0 ? static_cast<double>(c.dmg) * 1000.0 / c.hit_ms : 0.0;
        double raw = unit_value(c.hp, c.dps, c.range, c.kind == kBuilding);
        c.value = capped_value(raw, c.cost, c.count) * c.count;
        c.is_tank = c.hp >= 2400 && c.kind == kTroop;
        c.is_wincon = c.bld_only && c.kind == kTroop;
    }
    return c;
}

// ------------------------------------------------------------------ opponent tracking
struct Opp {
    double elixir = 6.0;
    std::vector<std::int64_t> history;
    int deck_index = -1;
    bool deck_known = false;
    double collectors = 0;
    int last_tick = 0;
    std::set<std::string> seen_events;
    std::map<std::string, double> ability_cost;
};

Opp g_opp;
bool g_ready = false;

void build_ability_costs() {
    g_opp.ability_cost.clear();
    for (auto id : kS1Cards) {
        for (int form = 1; form <= 2; ++form) {
            const Stats* st = cr::cards::find_stats(id, form);
            if (!st || st->ability.empty()) continue;
            g_opp.ability_cost[std::string(st->ability)] = st->ability_cost.value_or(2);
        }
    }
}

double card_cost_of(std::int64_t id) {
    const auto* card = cr::cards::find(id);
    return card ? card->base_cost : 4.0;
}

void update_deck_guess() {
    if (g_opp.history.empty()) return;
    int best = -1, matches = 0;
    for (int i = 0; i < 24; ++i) {
        bool ok = true;
        for (auto c : g_opp.history) {
            bool found = false;
            for (int j = 0; j < 8; ++j)
                if (kDecks[i][j] == c) found = true;
            if (!found) { ok = false; break; }
        }
        if (ok) { best = i; ++matches; }
    }
    if (matches == 1) {
        g_opp.deck_index = best;
        g_opp.deck_known = true;
    }
}

std::vector<std::int64_t> opp_hand() {
    std::vector<std::int64_t> hand;
    if (!g_opp.deck_known || g_opp.history.size() < 4) return hand;
    std::vector<std::int64_t> last4;
    for (int i = static_cast<int>(g_opp.history.size()) - 1; i >= 0 && last4.size() < 4; --i)
        last4.push_back(g_opp.history[i]);
    for (int j = 0; j < 8; ++j) {
        auto c = kDecks[g_opp.deck_index][j];
        if (std::find(last4.begin(), last4.end(), c) == last4.end()) hand.push_back(c);
    }
    return hand;
}

void update_opp(const cr::Observation& obs) {
    if (!g_ready) {
        build_ability_costs();
        g_ready = true;
    }
    int dt_ticks = obs.tick - g_opp.last_tick;
    if (dt_ticks < 0) dt_ticks = 0;
    g_opp.last_tick = obs.tick;
    double dt = dt_ticks * 0.05;
    double mult = obs.elixir_multiplier.value_or(1.0);
    g_opp.elixir += dt * 0.357 * mult;
    if (g_opp.collectors > 0) g_opp.elixir += dt * 0.115 * g_opp.collectors;

    for (const auto& e : obs.events) {
        if (!e.owner || *e.owner == obs.owner) continue;
        const auto& data = e.data;
        const auto& nid = data.get("native_event_id");
        if (!nid.is_null()) {
            std::string key = nid.as<std::string>();
            if (!g_opp.seen_events.insert(key).second) continue;
        }
        const auto& kind = data.get("kind");
        if (!kind.is_null() && kind.as<std::string>() == "activate_ability") {
            const auto& aid = data.get("ability_id");
            double cost = 2.0;
            if (!aid.is_null()) {
                auto it = g_opp.ability_cost.find(aid.as<std::string>());
                if (it != g_opp.ability_cost.end()) cost = it->second;
            }
            g_opp.elixir -= cost;
            continue;
        }
        if (e.event_type != "action_executed" && e.event_type != "card_revealed") continue;
        std::int64_t cid = e.card_id.value_or(0);
        std::int64_t effective = cid;
        const auto& eff = data.get("effective_card_id");
        if (!eff.is_null()) effective = static_cast<std::int64_t>(eff.number());
        double cost = card_cost_of(effective);
        if (cid == 28000006) cost = card_cost_of(effective) + 1.0;  // mirror
        g_opp.elixir -= cost;
        if (effective != 0) {
            g_opp.history.push_back(effective);
            if (effective == 27000007) g_opp.collectors += 1.0;
        }
    }
    g_opp.elixir = std::clamp(g_opp.elixir, 0.0, 10.0);
    update_deck_guess();
}

// ------------------------------------------------------------------ world
Unit unit_from_card(const CardInfo& c, int team, double x, double y) {
    Unit u;
    u.team = team;
    u.x = x;
    u.y = y;
    u.hp = u.maxhp = c.hp;
    u.building = c.kind == kBuilding;
    u.flying = c.flying;
    u.dmg = c.dmg;
    u.hit = c.hit_ms / 1000.0;
    u.range = c.range;
    u.speed = c.speed;
    u.can_air = c.can_air;
    u.can_ground = c.can_ground;
    u.bld_only = c.bld_only;
    u.splash = c.splash;
    u.splash_r = c.splash ? (c.range <= 1500 ? 1300.0 : 1500.0) : 0.0;
    u.deploy = 1.0;
    u.radius = c.kind == kBuilding ? 600.0 : kTroopR;
    u.value = c.value / std::max(1, c.count);
    return u;
}

void refresh_king_activation(std::vector<Unit>& us) {
    for (int team = 0; team < 2; ++team) {
        bool princess_dead = false;
        double king_hp = -1, king_max = -1;
        for (auto& u : us) {
            if (!u.tower || u.team != team) continue;
            if (u.hp <= 0) princess_dead = true;
            if (u.y == (team == 0 ? kKingY : kEKingY)) {
                king_hp = u.hp;
                king_max = u.maxhp;
            }
        }
        for (auto& u : us) {
            if (!u.tower || u.team != team) continue;
            if (u.y == (team == 0 ? kKingY : kEKingY))
                u.active = princess_dead || (king_hp >= 0 && king_hp < king_max);
        }
    }
}

std::vector<Unit> build_units(const cr::Observation& obs) {
    std::vector<Unit> us;
    us.reserve(obs.entities.size() + obs.towers.size());
    for (const auto& t : obs.towers) {
        Unit u;
        u.id = static_cast<int>(t.entity_id);
        u.team = (t.owner == obs.owner) ? 0 : 1;
        u.tower = true;
        u.building = true;
        u.x = t.position ? (*t.position)[0] : 0;
        u.y = obs.own_y(t.position ? (*t.position)[1] : 0);
        u.hp = u.maxhp = t.hitpoints.value_or(0);
        u.alive = u.hp > 0;
        u.dmg = kTowerDmg;
        u.hit = t.tower_kind == "king" ? kKingHit : kTowerHit;
        u.range = kTowerRange;
        u.can_air = u.can_ground = true;
        u.radius = kTowerR;
        us.push_back(u);
    }
    for (const auto& e : obs.entities) {
        if (e.entity_kind != "character" && e.entity_kind != "building") continue;
        if (!e.position) continue;
        Unit u;
        u.id = static_cast<int>(e.entity_id);
        u.team = (e.owner == obs.owner) ? 0 : 1;
        u.x = (*e.position)[0];
        u.y = obs.own_y((*e.position)[1]);
        u.hp = e.hitpoints.value_or(0);
        u.maxhp = e.max_hitpoints.value_or(u.hp);
        u.shield = e.shield.value_or(0);
        u.building = e.entity_kind == "building";
        u.flying = cr::cards::airborne(e.name);
        int cost = 0;
        const Stats* st = stats_for_unit(e.name, static_cast<int>(u.maxhp), &cost);
        if (st) {
            u.dmg = st->ranked_damage.value_or(0);
            u.hit = st->hit_speed_ms.value_or(1200) / 1000.0;
            u.range = st->range.value_or(1200);
            u.speed = st->move_speed.value_or(0) * 20.0;
            if (is_charge_unit(e.name)) u.speed *= 2.0;
            u.can_air = st->targets_air.value_or(false);
            u.can_ground = st->targets_ground.value_or(false);
            u.bld_only = st->buildings_only.value_or(false);
            u.splash = st->splash.value_or(false);
            u.splash_r = u.splash ? (u.range <= 1500 ? 1300.0 : 1500.0) : 0.0;
        } else {
            u.dmg = std::max(60.0, u.maxhp / 9.0);
            u.hit = 1.2;
            u.range = 1200;
            u.speed = 1200;
            u.can_air = false;
            u.can_ground = true;
        }
        if (u.building) {
            u.speed = 0;
            u.radius = 600;
        }
        double dps = u.hit > 0 ? u.dmg / u.hit : 0.0;
        double raw = unit_value(u.maxhp, dps, static_cast<int>(u.range), u.building);
        int count = st ? std::max(1, st->count.value_or(1)) : 1;
        u.value = capped_value(raw, cost, count);
        if (e.deployment_runtime && e.deployment_runtime->remaining_native_ms)
            u.deploy = *e.deployment_runtime->remaining_native_ms / 1000.0;
        us.push_back(u);
    }
    refresh_king_activation(us);
    return us;
}

// ------------------------------------------------------------------ simulation
void deal_damage(Unit& t, double d) {
    if (!t.alive) return;
    if (t.shield > 0) {
        double s = std::min(t.shield, d);
        t.shield -= s;
        d -= s;
    }
    t.hp -= d;
    if (t.hp <= 0) {
        t.hp = 0;
        t.alive = false;
    }
}

void sim_step(std::vector<Unit>& us, double dt) {
    const int n = static_cast<int>(us.size());
    for (int i = 0; i < n; ++i) {
        Unit& a = us[i];
        if (!a.alive || !a.active) continue;
        if (a.deploy > 0) {
            a.deploy -= dt;
            continue;
        }
        int best = -1;
        double bestd = 1e18;
        for (int j = 0; j < n; ++j) {
            const Unit& b = us[j];
            if (!b.alive || b.team == a.team) continue;
            if (a.bld_only && !b.building) continue;
            if (b.flying && !a.can_air) continue;
            if (!b.flying && !a.can_ground) continue;
            double d = std::hypot(b.x - a.x, b.y - a.y) - b.radius;
            // Troops only react to units inside their sight radius; otherwise they
            // march on the nearest enemy building instead of chasing across lanes.
            if (!b.building && !a.building && d > kSight) continue;
            if (d < bestd) {
                bestd = d;
                best = j;
            }
        }
        if (best < 0) continue;
        Unit& b = us[best];
        if (bestd <= a.range) {
            a.cd -= dt;
            if (a.cd <= 0) {
                a.cd += a.hit;
                if (a.splash) {
                    for (int j = 0; j < n; ++j) {
                        Unit& c = us[j];
                        if (!c.alive || c.team == a.team) continue;
                        if (a.bld_only && !c.building) continue;
                        if (c.flying && !a.can_air) continue;
                        if (!c.flying && !a.can_ground) continue;
                        if (std::hypot(c.x - b.x, c.y - b.y) <= a.splash_r + c.radius)
                            deal_damage(c, a.dmg);
                    }
                } else {
                    deal_damage(b, a.dmg);
                }
            }
        } else {
            double dx = b.x - a.x, dy = b.y - a.y;
            double dist = std::hypot(dx, dy);
            double step = a.speed * dt;
            double need = bestd - a.range;
            if (step > need) step = need;
            if (dist > 1e-6) {
                a.x += dx / dist * step;
                a.y += dy / dist * step;
            }
            if (a.cd > 0) a.cd -= dt;
        }
    }
    refresh_king_activation(us);
}

double state_value(const std::vector<Unit>& us) {
    double v = 0;
    for (const auto& a : us) {
        if (a.tower) {
            double hpv = a.hp / 300.0;
            v += (a.team == 0 ? hpv : -hpv);
            if (a.hp <= 0) v += (a.team == 0 ? -8.0 : 8.0);
            continue;
        }
        if (!a.alive) continue;
        // Terminal discount: a body that is nearly dead, or already deep inside
        // the opponent's half, will not be worth its full price much longer.
        double frac = a.maxhp > 0 ? a.hp / a.maxhp : 0.0;
        double val = a.value * kTerminal * (0.35 + 0.65 * frac);
        double depth = a.team == 0 ? (a.y - kRiver) : (kRiver - a.y);
        if (depth > 0) val *= 1.0 - 0.5 * std::clamp(depth / 20000.0, 0.0, 1.0);
        v += (a.team == 0 ? val : -val);
    }
    return v;
}

double simulate(std::vector<Unit> us, double horizon = kHorizon) {
    const int steps = static_cast<int>(horizon / kDt);
    for (int i = 0; i < steps; ++i) sim_step(us, kDt);
    return state_value(us);
}

// ------------------------------------------------------------------ candidate effects
enum { kFxSpawn = 0, kFxDamage = 1, kFxFreeze = 2, kFxRage = 3, kFxTornado = 4 };

struct Cand {
    int slot = 0;
    double x = 0, y = 0;
    double bonus = 0;
    int fx = kFxSpawn;
    const CardInfo* card = nullptr;
};

void spawn_units(std::vector<Unit>& us, const CardInfo& c, double x, double y, int team) {
    int n = std::max(1, c.count);
    for (int i = 0; i < n; ++i) {
        double ox = 0, oy = 0;
        if (n > 1) {
            double ang = 2.0 * kPi * i / n;
            double r = n <= 3 ? 450.0 : 700.0;
            ox = r * std::cos(ang);
            oy = r * std::sin(ang);
        }
        Unit u = unit_from_card(c, team, x + ox, y + oy);
        us.push_back(u);
    }
}

void apply_effect(std::vector<Unit>& us, const Cand& cand, int target_team = 1) {
    const CardInfo& c = *cand.card;
    switch (cand.fx) {
        case kFxSpawn:
            spawn_units(us, c, cand.x, cand.y, target_team == 1 ? 0 : 1);
            break;
        case kFxDamage:
        case kFxTornado: {
            for (auto& u : us) {
                if (u.team != target_team || !u.alive) continue;
                double d = std::hypot(u.x - cand.x, u.y - cand.y);
                if (d > c.radius + u.radius) continue;
                if (u.flying && !c.can_air) continue;
                if (!u.flying && !c.can_ground) continue;
                if (cand.fx == kFxTornado && !u.tower && d > 1.0) {
                    double pull = std::min(d, 2500.0);
                    u.x += (cand.x - u.x) / d * pull;
                    u.y += (cand.y - u.y) / d * pull;
                }
                if (u.tower) {
                    deal_damage(u, std::min<double>(c.crown, u.hp));
                } else {
                    deal_damage(u, c.spell_dmg);
                }
            }
            break;
        }
        case kFxFreeze:
            for (auto& u : us) {
                if (u.team != target_team || !u.alive || u.tower) continue;
                if (std::hypot(u.x - cand.x, u.y - cand.y) > c.radius + u.radius) continue;
                u.deploy = std::max(u.deploy, 3.5);
            }
            break;
        case kFxRage:
            for (auto& u : us) {
                if (u.team != target_team || !u.alive || u.tower) continue;
                if (std::hypot(u.x - cand.x, u.y - cand.y) > 5000.0 + u.radius) continue;
                u.hit *= 0.7;
                u.speed *= 1.3;
            }
            break;
        default:
            break;
    }
}

double eval_candidate(const std::vector<Unit>& base, const Cand& cand, double horizon = kHorizon) {
    std::vector<Unit> us = base;
    apply_effect(us, cand);
    return simulate(std::move(us), horizon);
}

// ------------------------------------------------------------------ opponent replies
constexpr std::int64_t kGenericDefenders[] = {26000000, 26000014, 27000000, 26000005,
                                              26000015, 26000010, 26000011};

struct Reply {
    CardInfo card;
    double x = 0, y = 0;
    int fx = kFxSpawn;
};

std::vector<Reply> gen_replies(const std::vector<Unit>& us, const std::vector<std::int64_t>& hand,
                               double opp_elixir) {
    std::vector<Reply> out;
    std::vector<std::int64_t> ids;
    if (hand.size() >= 2) {
        ids = hand;
    } else {
        for (auto id : kGenericDefenders) ids.push_back(id);
    }
    std::vector<CardInfo> cards;
    for (auto id : ids) {
        CardInfo ci = make_card(id, 0);
        if (ci.cost > opp_elixir + 0.5) continue;
        cards.push_back(ci);
        if (cards.size() >= 4) break;
    }
    if (cards.empty()) return out;

    // my units that are attacking (or about to): they answer those
    std::vector<const Unit*> targets;
    for (const auto& u : us) {
        if (u.team != 0 || !u.alive || u.tower || u.building) continue;
        if (u.y > 13000 || (u.bld_only && u.y > 9000)) targets.push_back(&u);
    }
    std::sort(targets.begin(), targets.end(),
              [](const Unit* a, const Unit* b) { return a->value > b->value; });
    if (targets.size() > 2) targets.resize(2);

    // their own units that are attacking us: they reinforce those
    std::vector<const Unit*> reinforcing;
    for (const auto& u : us)
        if (u.team == 1 && u.alive && !u.tower && !u.building && u.y < 15500) reinforcing.push_back(&u);
    std::sort(reinforcing.begin(), reinforcing.end(),
              [](const Unit* a, const Unit* b) { return a->value > b->value; });
    if (reinforcing.size() > 2) reinforcing.resize(2);
    (void)reinforcing;  // answering our own defence is not modelled: too pessimistic

    for (const auto& ci : cards) {
        if (ci.kind == kSpell) {
            if (ci.spell_dmg < 150) continue;
            for (const auto* t : targets) out.push_back({ci, t->x, t->y, kFxDamage});
                continue;
        }
        for (const auto* t : targets) {
            out.push_back({ci, t->x, std::clamp(t->y + 900.0, 16800.0, 30000.0), kFxSpawn});
            out.push_back({ci, kCenter, std::clamp(t->y + 1500.0, 18500.0, 26000.0), kFxSpawn});
            if (t->y > 18000.0) out.push_back({ci, t->x, t->y - 900.0, kFxSpawn});
        }
    }
    return out;
}

double eval_with_replies(const std::vector<Unit>& base, const Cand* mine,
                         const std::vector<Reply>& replies, double& v_no, double horizon = kHorizon) {
    std::vector<Unit> us = base;
    if (mine) apply_effect(us, *mine);
    v_no = simulate(us, horizon);
    if (replies.empty()) return v_no;
    double worst = v_no;
    for (const auto& r : replies) {
        std::vector<Unit> copy = us;
        const std::size_t before = copy.size();
        Cand c;
        c.card = &r.card;
        c.x = r.x;
        c.y = r.y;
        c.fx = r.fx;
        apply_effect(copy, c, 0);
        for (std::size_t k = before; k < copy.size(); ++k) copy[k].deploy = 1.8;  // reaction time
        double v = simulate(std::move(copy), horizon);
        if (v < worst) worst = v;
    }
    return worst;
}

// ------------------------------------------------------------------ placement helpers
bool to_cell(const cr::Observation& obs, int slot, double x, double y, int& col, int& row) {
    col = std::clamp(static_cast<int>(x / 1000.0), 0, cr::columns - 1);
    int own_row = std::clamp(static_cast<int>(y / 1000.0), 0, cr::rows - 1);
    int abs_row = obs.own_row(own_row);
    if (obs.is_legal_cell(slot, col, abs_row)) {
        row = abs_row;
        return true;
    }
    int best = -1;
    double bestd = 1e18;
    for (int dr = -2; dr <= 2; ++dr) {
        for (int dc = -2; dc <= 2; ++dc) {
            int c2 = col + dc, r2 = own_row + dr;
            if (c2 < 0 || c2 >= cr::columns || r2 < 0 || r2 >= cr::rows) continue;
            int ar = obs.own_row(r2);
            if (!obs.is_legal_cell(slot, c2, ar)) continue;
            double d = std::hypot((c2 + 0.5) * 1000.0 - x, (r2 + 0.5) * 1000.0 - y);
            if (d < bestd) {
                bestd = d;
                best = r2 * cr::columns + c2;
                row = ar;
            }
        }
    }
    if (best < 0) return false;
    col = best % cr::columns;
    return true;
}

// ------------------------------------------------------------------ decision
struct Threat {
    double x, y, value, score;
};

std::vector<Threat> gather_threats(const std::vector<Unit>& us) {
    std::vector<Threat> out;
    for (const auto& u : us) {
        if (u.team != 1 || !u.alive || u.tower || u.building) continue;
        // Anything on our half, close to the river, or a building-targeter that
        // is already marching towards us counts as a threat to answer.
        if (u.y > 20500 && !(u.bld_only && u.y < 27000)) continue;
        double urgency = 1.0;
        if (u.y < kRiver) urgency = 1.6;
        double near_tower = 1.0;
        if (u.y < 9000) near_tower = 1.5;
        out.push_back({u.x, u.y, u.value, u.value * urgency * near_tower});
    }
    std::sort(out.begin(), out.end(), [](const Threat& a, const Threat& b) { return a.score > b.score; });
    if (out.size() > 5) out.resize(5);
    return out;
}

}  // namespace

void init(int /*seat*/) {
    g_opp = Opp{};
    g_ready = false;
}

cr::Action decide(const cr::Observation& obs) {
    update_opp(obs);

    for (const auto& p : obs.pending_actions)
        if (p.owner == obs.owner) return cr::wait();

    const double elixir = obs.effective_elixir.value_or(0.0);
    const auto& me = obs.own_player();
    std::vector<Unit> units = build_units(obs);

    // ---- abilities
    for (const auto& ab : me.abilities) {
        if (!ab.available.value_or(false)) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ab.source_entity) ==
            obs.ability_sources.end())
            continue;
        double cost = ab.elixir_cost.value_or(0.0);
        if (cost + 0.4 > elixir) continue;
        const Unit* src = nullptr;
        for (const auto& u : units)
            if (u.id == static_cast<int>(ab.source_entity) && u.team == 0) src = &u;
        if (!src || !src->alive) continue;
        bool engaged = false;
        for (const auto& u : units) {
            if (u.team != 1 || !u.alive) continue;
            if (std::hypot(u.x - src->x, u.y - src->y) < src->range + 3000.0) engaged = true;
        }
        if (debug_on())
            std::fprintf(stderr, "[%d] ability %s src=%lld cost=%.1f engaged=%d el=%.1f\n", obs.tick,
                         ab.ability_id.c_str(), static_cast<long long>(ab.source_entity), cost,
                         engaged ? 1 : 0, elixir);
        // Also fire when the unit is already crossing: a shield / turret / chain
        // dash is worth more on the way to the enemy tower than sitting in hand.
        const bool crossing = src->y > 15500.0 && elixir >= cost + 2.0;
        if (engaged || crossing) return cr::activate_ability(ab.source_entity, ab.ability_id);
    }

    // ---- gather playable cards
    std::vector<std::pair<int, CardInfo>> cards;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!obs.hand_slots[slot] || !obs.placements[slot]) continue;
        const auto& pl = *obs.placements[slot];
        double cost = pl.effective_cost.value_or(99.0);
        if (cost > elixir + 1e-6) continue;
        std::int64_t id = pl.effective_card_id.value_or(pl.visible_card_id.value_or(0));
        cards.emplace_back(slot, make_card(id, pl.form_code.value_or(0)));
        cards.back().second.cost = static_cast<int>(std::lround(cost));
    }
    if (cards.empty()) return cr::wait();

    const double horizon = kHorizon;
    const double base_value = simulate(units, horizon);
    const auto threats = gather_threats(units);
    const auto hand = opp_hand();

    // Elixir that would overflow the 10 cap if we idled for the whole horizon:
    // spending it is nearly free, so it is credited to every play.
    const double regen = 0.357 * obs.elixir_multiplier.value_or(1.0);
    const double overflow = std::clamp(elixir + regen * kHorizon - 10.0, 0.0, 3.0);
    const double spend_bonus = 0.9 * overflow;
    const double threshold = 0.35;

    bool enemy_on_my_side = false;
    for (const auto& u : units)
        if (u.team == 1 && u.alive && !u.tower && u.y < kRiver) enemy_on_my_side = true;

    bool enemy_has_building_counter = false;
    for (auto c : hand) {
        const auto* card = cr::cards::find(c);
        if (card && card->kind == cr::cards::Kind::building) enemy_has_building_counter = true;
    }

    // my units that already crossed / are crossing
    std::vector<const Unit*> push;
    for (const auto& u : units)
        if (u.team == 0 && u.alive && !u.tower && !u.building && u.y > 13500) push.push_back(&u);

    Cand best;
    double best_score = -1e18;
    bool have_best = false;

    struct Scored {
        Cand cand;
        double cost;
        double score1;
    };
    std::vector<Scored> all;

    auto consider = [&](const Cand& cand, double cost) {
        double v = eval_candidate(units, cand, horizon);
        all.push_back({cand, cost, (v - base_value) - cost + cand.bonus + spend_bonus});
    };

    for (const auto& entry : cards) {
        const int slot = entry.first;
        const CardInfo& ci = entry.second;
        const double cost = ci.cost;

        if (ci.kind == kSpell) {
            int fx = kFxDamage;
            if (ci.id == 28000005) fx = kFxFreeze;
            else if (ci.id == 28000002) fx = kFxRage;
            else if (ci.id == 28000012) fx = kFxTornado;
            std::vector<Cand> cands;
            int taken = 0;
            for (const auto& u : units) {
                if (u.team != 1 || !u.alive || u.tower) continue;
                if (taken++ >= 6) break;
                int col = 0, row = 0;
                if (!to_cell(obs, slot, u.x, u.y, col, row)) continue;
                cands.push_back({slot, u.x, u.y, 0.0, fx, &ci});
            }
            for (const auto& u : units) {
                if (!u.tower || u.team != 1 || !u.alive) continue;
                int col = 0, row = 0;
                if (!to_cell(obs, slot, u.x, u.y, col, row)) continue;
                cands.push_back({slot, u.x, u.y, 0.0, fx, &ci});
            }
            // centroids of enemy clusters: spells usually want the middle of a group
            for (const auto& u : units) {
                if (u.team != 1 || !u.alive || u.tower) continue;
                double sx = 0, sy = 0, sw = 0;
                for (const auto& v : units) {
                    if (v.team != 1 || !v.alive || v.tower) continue;
                    if (std::hypot(v.x - u.x, v.y - u.y) > ci.radius) continue;
                    sx += v.x * v.value;
                    sy += v.y * v.value;
                    sw += v.value;
                }
                if (sw <= 0) continue;
                int col = 0, row = 0;
                if (!to_cell(obs, slot, sx / sw, sy / sw, col, row)) continue;
                cands.push_back({slot, sx / sw, sy / sw, 0.0, fx, &ci});
            }
            if (fx == kFxRage || fx == kFxFreeze) {
                for (const auto* u : push) {
                    int col = 0, row = 0;
                    if (!to_cell(obs, slot, u->x, u->y, col, row)) continue;
                    cands.push_back({slot, u->x, u->y, 0.0, fx, &ci});
                }
            }
            for (const auto& cand : cands) consider(cand, cost);
            continue;
        }

        std::vector<Cand> cands;
        auto add = [&](double x, double y, double bonus) {
            for (const auto& c : cands)
                if (std::hypot(c.x - x, c.y - y) < 400.0) return;
            int col = 0, row = 0;
            if (!to_cell(obs, slot, x, y, col, row)) return;
            cands.push_back({slot, x, y, bonus, kFxSpawn, &ci});
        };
        // defensive spots around threats
        for (const auto& t : threats) {
            double ty = std::min(t.y, 15500.0);
            add(t.x, ty - 800.0, 0.0);
            add(t.x - 1500.0, ty - 800.0, 0.0);
            add(t.x + 1500.0, ty - 800.0, 0.0);
            add((t.x + kCenter) * 0.5, ty - 1400.0, 0.0);
            add(t.x, ty - 2200.0, 0.0);
            add((t.x + kCenter) * 0.5, ty - 2800.0, 0.0);
            if (ci.range >= 2500) {
                add(t.x, ty - ci.range - 500.0, 0.0);
                add((t.x + kCenter) * 0.5, ty - ci.range - 1500.0, 0.0);
            }
            add(t.x > kCenter ? kBridgeR : kBridgeL, kPrinY + 1200.0, 0.0);
            add(kCenter, 11500.0, 0.0);
        }
        if (ci.kind == kBuilding) {
            add(kCenter, 12500.0, 0.0);
            add(kCenter - 1500.0, 12500.0, 0.0);
            add(kCenter + 1500.0, 12500.0, 0.0);
        }
        // back / investment
        if (ci.is_tank && elixir >= 7.0 && !enemy_on_my_side) add(kCenter, 1800.0, 1.2);
        add(kBridgeL, 2500.0, 0.0);
        add(kBridgeR, 2500.0, 0.0);
        add(kCenter, 1800.0, 0.0);
        // bridge pressure
        double bridge_bonus = 0.0;
        if (ci.is_wincon) {
            if (g_opp.elixir <= 3.5) bridge_bonus += 0.8;
            if (g_opp.deck_known && !enemy_has_building_counter) bridge_bonus += 0.8;
            if (g_opp.deck_known && enemy_has_building_counter && g_opp.elixir >= 4.0)
                bridge_bonus -= 1.0;
        }
        add(kBridgeL, 15500.0, bridge_bonus);
        add(kBridgeR, 15500.0, bridge_bonus);
        add(kBridgeL, 14500.0, bridge_bonus);
        add(kBridgeR, 14500.0, bridge_bonus);
        // support an existing push
        for (const auto* u : push) {
            add(u->x, std::max(9000.0, u->y - 1200.0), 0.8);
            add(u->x, std::max(9000.0, u->y - 2400.0), 0.6);
        }
        for (const auto& cand : cands) consider(cand, cost);
    }

    if (all.empty()) return cr::wait();
    std::sort(all.begin(), all.end(),
              [](const Scored& a, const Scored& b) { return a.score1 > b.score1; });

    // Second ply: let the opponent answer with a card from their hand (or a
    // generic defender when their deck is still unknown) and judge the play by
    // the worst reply instead of by an unopposed rollout.
    double wait_no = base_value;
    const auto wait_replies = gen_replies(units, hand, g_opp.elixir);
    const double wait_worst = eval_with_replies(units, nullptr, wait_replies, wait_no, horizon);
    const double wait_score = 0.6 * wait_worst + 0.4 * wait_no;

    const int top = std::min<int>(6, static_cast<int>(all.size()));
    double dbg_no = 0, dbg_worst = 0;
    for (int i = 0; i < top; ++i) {
        const Scored& s = all[i];
        std::vector<Unit> after = units;
        apply_effect(after, s.cand);
        const auto replies = gen_replies(after, hand, g_opp.elixir);
        double v_no = 0;
        const double v_worst = eval_with_replies(units, &s.cand, replies, v_no, horizon);
        const double score = 0.6 * v_worst + 0.4 * v_no - s.cost + s.cand.bonus + spend_bonus;
        if (score > best_score) {
            best_score = score;
            best = s.cand;
            have_best = true;
            dbg_no = v_no;
            dbg_worst = v_worst;
        }
    }
    if (debug_on() && obs.tick % 200 == 0) {
        double mine = 0, theirs = 0;
        for (const auto& u : units) {
            if (!u.tower) continue;
            if (u.team == 0) mine += u.hp; else theirs += u.hp;
        }
        std::fprintf(stderr, "    tick=%d towers mine=%.0f theirs=%.0f base=%.2f wait=%.2f\n", obs.tick,
                     mine, theirs, base_value, wait_score);
    }

    if (!have_best || best_score < wait_score + threshold) {
        if (debug_on() && obs.tick % 100 == 0)
            std::fprintf(stderr, "[%d] wait el=%.1f opp=%.1f best=%.2f base=%.2f\n", obs.tick,
                         elixir, g_opp.elixir, best_score, wait_score);
        return cr::wait();
    }
    int col = 0, row = 0;
    if (!to_cell(obs, best.slot, best.x, best.y, col, row)) return cr::wait();
    if (debug_on())
        std::fprintf(stderr, "[%d] play %lld @(%d,%d) own=(%.0f,%.0f) fx=%d score=%.2f el=%.1f opp=%.1f no=%.2f worst=%.2f\n",
                     obs.tick, static_cast<long long>(best.card->id), col, row, best.x, best.y,
                     best.fx, best_score, elixir, g_opp.elixir, dbg_no, dbg_worst);
    return cr::play(best.slot, col, row);
}
