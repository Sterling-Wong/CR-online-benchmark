// Expert extends the official Strong policy frozen at 7c3b6ca.
#include "cards.hpp"
#include "cr_arena.hpp"
#include "forecast.hpp"
#include "spells.hpp"
#include "assault.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace {
// Update estimates only when a card or its placement becomes public.
struct Strategy {
    cr::Id sequence = 0;
    std::set<std::string> paid, located;
    double enemy_elixir = 6, side[2] = {};
    double bridge_plays = 0, rear_plays = 0;
    bool pressured() const {
        return bridge_plays + rear_plays >= 1.6 && bridge_plays >= (bridge_plays + rear_plays) * 0.55;
    }
    int tick = 0, enemy_plays = 0, remote_plays = 0;
    std::map<cr::Id, int> last_seen;
    bool just_spent(cr::Id id) const {
        const auto it = last_seen.find(id);
        return it != last_seen.end() && enemy_plays - it->second < 4;
    }
    void update(const cr::Observation &observation) {
        int elapsed = observation.tick - tick;
        tick = observation.tick;
        enemy_elixir =
            std::min(10., enemy_elixir + elapsed * observation.elixir_multiplier.value_or(1.) / 56.);
        const double decay = std::pow(.9988, elapsed);
        bridge_plays *= decay;
        rear_plays *= decay;
        for (auto &weight : side)
            weight *= decay;
        for (const auto &e : observation.events) {
            if (e.seq <= sequence)
                continue;
            sequence = e.seq;
            if (!e.card_id)
                continue;
            bool new_play = e.event_type == "action_executed" || e.event_type == "card_revealed";
            const auto *c = cr::cards::find(*e.card_id);
            if (!c)
                continue;
            if (e.owner == observation.owner && new_play &&
                (*e.card_id == cr::cards::Miner.id || *e.card_id == cr::cards::GoblinBarrel.id ||
                 *e.card_id == cr::cards::GoblinDrill.id || *e.card_id == cr::cards::Graveyard.id))
                ++remote_plays;
            if (e.owner != 1 - observation.owner)
                continue;
            const auto& native = e.data.get("native_event_id");
            if (new_play && (native.is_null() || paid.insert(native.as<std::string>()).second)) {
                last_seen[*e.card_id] = ++enemy_plays;
                double cost = std::max(1, c->base_cost);
                const auto &visible = e.data.get("effective_cost");
                if (!visible.is_null())
                    cost = visible.number();
                enemy_elixir = std::max(0., enemy_elixir - cost);
            }
            if (e.position && (new_play || e.event_type == "action_position_revealed") &&
                c->kind == cr::cards::Kind::troop && *e.card_id != cr::cards::Miner.id &&
                std::abs((*e.position)[0] - 9000) > 1800 &&
                (native.is_null() || located.insert(native.as<std::string>()).second)) {
                side[(*e.position)[0] > 9000] += 1.;
                const auto y = (*e.position)[1] / 1000.;
                const double enemy_depth = observation.owner == 0 ? 32. - y : y;
                if (enemy_depth >= 11.5)
                    ++bridge_plays;
                else
                    ++rear_plays;
            }
        }
    }
} memory;

// Assign a single affordable answer to a fast threat we have actually seen.
// Opposing plays are alternatives, so reserve for the most expensive answer,
// never the sum. An existing engagement immediately releases the whole hand.
struct Cover {
    int slot = -1;
    double cost = 0.;
};

Cover coverage(const cr::Observation& obs) {
    using namespace cr::cards;
    Cover result;
    if (obs.phase != "normal" || obs.remaining_ms.value_or(0) < 20000 ||
        obs.effective_elixir.value_or(0.) >= 9.5)
        return result;
    for (const auto& u : obs.entities)
        if (u.owner != obs.owner && u.position && u.entity_kind == "character" && obs.own_y((*u.position)[1]) < 17500)
            return result;
    for (const auto& [id, at] : memory.last_seen) {
        const auto* core = find(id);
        if (!core || memory.enemy_plays - at < 4 || memory.enemy_elixir + .5 < core->base_cost)
            continue;
        const bool barrel = id == GoblinBarrel.id;
        const bool air = id == Balloon.id || id == SkeletonBalloon.id;
        if (!barrel && !air && id != HogRider.id && id != RoyalHogs.id && id != BattleRam.id &&
            id != RamRider.id && id != Wallbreakers.id)
            continue;
        Cover reply;
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto& p = obs.placements[i];
            if (!p || !obs.hand_slots[i])
                continue;
            const auto* c = find(p->effective_card_id.value_or(p->visible_card_id.value_or(0)));
            if (!c)
                continue;
            const double cost = p->effective_cost.value_or(c->base_cost);
            if (cost > 5. || (reply.slot >= 0 && cost >= reply.cost))
                continue;
            const bool pull = c->kind == Kind::building && c->id != GoblinDrill.id &&
                              c->id != Mortar.id && c->id != Xbow.id && c->id != ElixirCollector.id;
            const auto& s = c->stats;
            const double rate = s.ranked_damage.value_or(0) * s.count.value_or(1) * 1000. /
                                std::max(500, s.hit_speed_ms.value_or(1200));
            const bool guard = c->kind == Kind::troop && !s.buildings_only.value_or(false) &&
                               cost >= 2. && c->id != Miner.id && rate >= 270. &&
                               (!air || s.targets_air.value_or(false));
            if (barrel ? (c->id == Log.id || c->id == BarbLog.id || c->id == Arrows.id)
                       : (pull || guard))
                reply = {i, cost};
        }
        if (reply.cost > result.cost)
            result = reply;
    }
    return result;
}

// Price both bridges against an affordable interception. A hypothetical
// defender exists for this comparison only and never enters the ledger.
const cr::cards::Card* interception(const assault::Choice& attack) {
    using namespace cr::cards;
    const bool air = attack.stats->flying.value_or(false);
    const bool runner = attack.stats->buildings_only.value_or(false);
    const bool swarm = attack.stats->count.value_or(1) >= 3;
    auto eligible = [&](const Card& card) {
        return memory.enemy_elixir + .7 >= card.base_cost && !memory.just_spent(card.id);
    };
    const Card* reply = nullptr;
    double best = 0.;
    for (const auto& [id, seen] : memory.last_seen) {
        const auto* c = find(id);
        if (!c || !eligible(*c) || c->kind == Kind::spell)
            continue;
        const auto& s = c->stats;
        const bool building = c->kind == Kind::building;
        if (building && (!runner || id == GoblinDrill.id || id == ElixirCollector.id))
            continue;
        if (!building && (s.buildings_only.value_or(false) || (air && !s.targets_air.value_or(false))))
            continue;
        const double rate = s.ranked_damage.value_or(0) * s.count.value_or(1) * 1000. /
                            std::max(800, s.hit_speed_ms.value_or(1200));
        double grade = rate / 250. + std::min(1., s.ranked_hitpoints.value_or(0) / 1400.);
        if (swarm && s.splash.value_or(false))
            grade += 1.5;
        if (building)
            grade += 2.;
        grade -= .32 * c->base_cost;
        if (grade > best) {
            best = grade;
            reply = c;
        }
    }
    if (reply || memory.last_seen.size() >= 8)
        return reply;
    const auto& fallback = air ? Musketeer : runner ? Cannon : swarm ? Valkyrie : Knight;
    return eligible(fallback) ? &fallback : nullptr;
}

std::optional<cr::Action> contest(const cr::Observation& obs, bool preferred) {
    using namespace cr::cards;
    const double bank = obs.effective_elixir.value_or(0.);
    if (bank < 6. || obs.phase != "normal" || obs.remaining_ms.value_or(0) < 20000 ||
        obs.entities.size() > 12 || std::ranges::any_of(obs.players, [](const auto& p) { return p.crowns > 0; }))
        return std::nullopt;
    for (const auto& e : obs.entities)
        if (e.owner != obs.owner && e.position && obs.own_y((*e.position)[1]) < 17500)
            return std::nullopt;
    std::vector<assault::Choice> choices;
    for (int i = 0; i < cr::hand_size; ++i) {
        const auto option = assault::option(obs, i);
        if (option && option->card->kind == Kind::troop && option->card->id != Miner.id)
            choices.push_back(*option);
    }
    if (choices.size() < 2)
        return std::nullopt;

    // This search uses native movement (20 ticks per second).
    // The legacy contact model expresses speed as units / 60.
    constexpr double pace = 60. / 50.;
    auto arrival = combat::observe(obs);
    combat::advance(arrival, 3, pace);
    const double idle = combat::value(arrival, 16, pace);
    double best = bank > 9.35 ? -100. : 0.;
    std::optional<cr::Action> move;

    for (const auto& a : choices) {
        const auto& c = *a.card;
        const auto& s = *a.stats;
        const auto* answer = interception(a);
        const bool rush = s.buildings_only.value_or(false) && c.id != IceGolemite.id;
        const bool heavy = rush && s.move_speed.value_or(60) <= 60 && a.cost >= 5.;
        for (bool right : {preferred, !preferred}) {
            const auto col = [right](int x) { return right ? 17 - x : x; };
            for (bool rear : {false, true}) {
                if (rear && rush && !heavy)
                    continue;
                const int x = col(rear && heavy ? 8 : !rear && c.id == HogRider.id ? 1 : 3);
                const int y = rear ? (heavy ? 0 : 8) : 14;
                if (!obs.is_legal_cell(a.slot, x, obs.own_row(y)))
                    continue;
                auto line = arrival;
                combat::deploy(line, s, c.id, x + .5, y + .5, a.cost, false);
                combat::advance(line, 2, pace);
                const double open = combat::value(line, 14, pace) - idle;
                double gain = open;
                if (answer && !rear) {
                    const bool building = answer->kind == Kind::building;
                    const bool ranged = answer->stats.range.value_or(0) >= 3500;
                    const int dx = building ? 8 : ranged ? 5 : 3;
                    const double dy = building ? 22.5 : ranged ? 24.5 : 20.5;
                    combat::deploy(line, answer->stats, answer->id, col(dx) + .5, dy,
                                   answer->base_cost, building, false);
                    const double defended = combat::value(std::move(line), 14, pace) - idle + 2.12 * answer->base_cost;
                    gain -= .72 * std::max(0., open - defended);
                }
                const double reserve = (memory.enemy_elixir < 3. ? 1. : 3.) - .5 * obs.elixir_multiplier.value_or(1.);
                const double shortfall = std::max(0., reserve + a.cost - bank);
                const double score = std::clamp(gain, -20., 25.) - 2.12 * a.cost - 2.5 * shortfall +
                                     (right == preferred ? .45 : 0.) + (rush ? 1.5 : 0.) +
                                     (rear && heavy ? 3. : 0.) + (a.cost <= 1. ? 1. : 0.);
                if (score > best) {
                    best = score;
                    move = cr::play(a.slot, x, obs.own_row(y));
                }
            }
        }
    }
    return move;
}

assault::Rotation rotation;
assault::Plan plan;
assault::Wave wave;

double depth(int owner, int y) { return owner == 0 ? y / 1000.0 : cr::rows - y / 1000.0; }
const cr::Tower *choose_tower(const cr::Observation &obs, bool right,
                              const std::array<double, 2> &pushing) {
    const cr::Tower *target = nullptr;
    bool open_lane = false;
    for (const auto &t : obs.towers)
        if (t.owner != obs.owner && t.tower_kind != "king" && !t.active.value_or(false))
            open_lane = true;
    for (const auto &tower : obs.towers) {
        if (tower.owner == obs.owner || !tower.active.value_or(false) || !tower.position)
            continue;
        auto priority = [&](const cr::Tower &t) {
            const bool king = t.tower_kind == "king";
            const bool finish_king =
                king && open_lane && t.hitpoints.value_or(7728) < 2700 && pushing[0] + pushing[1] > 3.2;
            return std::tuple(king && !finish_king,
                              t.hitpoints.value_or(5000) - (finish_king ? 4500. : 0.) -
                                  (((*t.position)[0] > 9000) == right ? 1200.0 : 0.) -
                                  std::min(3., pushing[(*t.position)[0] > 9000]) * 100.);
        };
        if (!target || priority(tower) < priority(*target))
            target = &tower;
    }
    return target;
}

std::pair<const cr::Entity *, double> nearest_threat(const cr::Observation &obs, double boundary) {
    const cr::Entity *threat = nullptr;
    double nearest = boundary;
    for (const auto &unit : obs.entities) {
        if (unit.owner == obs.owner || unit.entity_kind != "character" || !unit.position)
            continue;
        const double ahead = depth(obs.owner, (*unit.position)[1]);
        if (ahead < nearest) {
            nearest = ahead;
            threat = &unit;
        }
    }

    return {threat, nearest};
}

std::optional<cr::Action> choose_ability(const cr::Observation &obs, const cr::Tower *target) {
    std::optional<cr::Action> ability;
    for (const auto &a : obs.own_player().abilities) {
        if (!a.available.value_or(true) || a.remaining_cooldown_ms.value_or(0) > 0 ||
            a.charges.value_or(1) < 1 || a.elixir_cost.value_or(0.) > obs.effective_elixir.value_or(0.) ||
            std::ranges::find(obs.ability_sources, a.source_entity) == obs.ability_sources.end())
            continue;
        for (const auto &u : obs.entities)
            if (u.owner == obs.owner && u.entity_id == a.source_entity && u.position) {
                const bool close = std::hypot((*target->position)[0] - (*u.position)[0],
                                              (*target->position)[1] - (*u.position)[1]) < 5500;
                int count = 0;
                for (const auto &e : obs.entities)
                    if (e.owner != obs.owner && e.position && e.entity_kind == "character" &&
                        std::hypot((*e.position)[0] - (*u.position)[0],
                                   (*e.position)[1] - (*u.position)[1]) <= 4200)
                        ++count;
                bool trigger = close || count >= 2;
                if (a.ability_id == "MightyMinerLaneSwitch")
                    trigger = !close && count >= 2;
                if (a.ability_id == "MiniPekkHeroAbility")
                    trigger = true;
                if (trigger) {
                    ability = cr::activate_ability(a.source_entity, a.ability_id);

                    break;
                }
            }
    }
    return ability;
}

std::pair<const cr::Entity *, double> splash_target(const cr::Observation &obs,
                                                    const cr::cards::Stats &stats, double cost) {
    const cr::Entity *cluster = nullptr;
    double cluster_score = 0;
    const double radius = stats.spell_radius.value_or(2250);
    for (const auto &anchor : obs.entities) {
        if (anchor.owner == obs.owner || anchor.entity_kind != "character" || !anchor.position ||
            depth(obs.owner, (*anchor.position)[1]) > 22.0)
            continue;
        int count = 0;
        double material = 0.;
        for (const auto &e : obs.entities) {
            if (e.owner == obs.owner || e.entity_kind != "character" || !e.position)
                continue;
            if (cr::cards::airborne(e.name) && !stats.targets_air.value_or(true))
                continue;
            if (std::hypot((*e.position)[0] - (*anchor.position)[0],
                           (*e.position)[1] - (*anchor.position)[1]) <= radius) {
                ++count;
                material += std::min(750, e.hitpoints.value_or(400));
            }
        }
        if (count >= 3 && material >= cost * 320) {
            double worth = count + std::min(4., material / 650.);
            if (worth > cluster_score) {
                cluster_score = worth;
                cluster = &anchor;
            }
        }
    }

    return {cluster, cluster_score};
}

// A cycle deck needs a way to convert a safe hand into tower pressure.
// Keep this choice separate from the material score of surviving defenders.
std::optional<cr::Action> pressure(const cr::Observation &obs, const cr::Tower &target,
                                   double elixir, bool supported, double cover) {
    using namespace cr::cards;
    const bool right = (*target.position)[0] > 9000;
    bool defended = false;
    for (const auto &unit : obs.entities) {
        if (unit.owner == obs.owner || !unit.position)
            continue;
        const double y = depth(obs.owner, (*unit.position)[1]);
        if (unit.entity_kind == "character" && y < 16.5)
            return std::nullopt;
        if (unit.entity_kind == "building" && y < 24.)
            defended = true;
    }
    const double reserve = obs.elixir_multiplier.value_or(1.) > 1 ? 1.5 : 2.5;
    const bool opening = supported || memory.enemy_elixir < 4.;
    int priority = 0;
    std::optional<cr::Action> choice;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto &p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto *card = find(id);
        if (!card)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (elixir < cost + std::max(cover, opening ? .5 : reserve))
            continue;
        auto play = [&](int order, int x, int row) {
            const int col = right ? 17 - x : x;
            if (order > priority && obs.is_legal_cell(slot, col, obs.own_row(row))) {
                choice = cr::play(slot, col, obs.own_row(row));
                priority = order;
            }
        };
        if (id == GoblinBarrel.id)
            play(memory.just_spent(Log.id) ? 9 : 5, 3, 25);
        else if (id == GoblinDrill.id)
            play(6, 3, 23);
        else if (id == Miner.id)
            play(5, 1, 27);
        else if (!defended || opening || elixir >= 9.) {
            if (id == HogRider.id || id == SkeletonBalloon.id)
                play(7, 1, 14);
            else if (id == RoyalHogs.id)
                play(7, 2, 14);
            else if (id == Wallbreakers.id)
                play(4, 3, 14);
            else if (id == Xbow.id || id == Mortar.id)
                play(3, 2, 12);
        }
    }
    return choice;
}

} // namespace

void init(int /*seat*/) { memory = {}; plan = {}; wave = {}; rotation = {}; }

cr::Action decide(const cr::Observation &obs) {
    using namespace cr::cards;
    memory.update(obs);
    wave.update(obs);
    if (auto next = rotation.follow(obs))
        return *next;
    if (auto next = plan.follow(obs))
        return *next;
    if (!obs.pending_actions.empty())
        return cr::wait();
    const bool pressured = memory.pressured();
    const double elixir = obs.effective_elixir.value_or(0.);
    bool right = obs.owner == 1;
    const double revealed = memory.side[0] + memory.side[1];
    const int favored_lane = memory.side[1] > memory.side[0];
    if (revealed >= 2.2 && memory.side[favored_lane] > revealed * .69)
        right = !favored_lane;
    const auto &deck = obs.own_player().deck;
    const auto has = [&](cr::Id id) { return std::ranges::find(deck, id) != deck.end(); };
    const bool siege_deck = has(Xbow.id) || has(Mortar.id);
    const bool heavy = has(Golem.id) || has(LavaHound.id) || has(GoblinGiant.id) || has(ElixirGolem.id);
    const bool cycle_deck = has(HogRider.id) || has(Wallbreakers.id) || has(GoblinBarrel.id);
    const cr::Entity *active_siege = nullptr;
    if (siege_deck)
        for (const auto &e : obs.entities)
            if (e.owner == obs.owner && e.position && e.entity_kind == "building" &&
                (e.name == Xbow.stats.unit || e.name == Mortar.stats.unit) &&
                depth(obs.owner, (*e.position)[1]) > 10)
                active_siege = &e;
    const cr::Entity *frontliner = nullptr, *sparky = nullptr;
    bool escort = false;
    std::array<double, 2> pushing{};
    for (const auto &e : obs.entities)
        if (e.owner == obs.owner && e.position && e.entity_kind == "character") {
            if (e.name == ZapMachine.stats.unit)
                sparky = &e;
            if (depth(obs.owner, (*e.position)[1]) > 10) {
                pushing[(*e.position)[0] > 9000] += std::min(2.5, e.hitpoints.value_or(500) / 600.);
                if (e.max_hitpoints.value_or(0) > 1350)
                    frontliner = &e;
            }
        }
    if (frontliner)
        for (const auto &e : obs.entities)
            if (e.owner == obs.owner && e.entity_id != frontliner->entity_id && e.position &&
                e.entity_kind == "character" &&
                std::hypot((*e.position)[0] - (*frontliner->position)[0],
                           (*e.position)[1] - (*frontliner->position)[1]) < 4000)
                escort = true;
    const auto *target = choose_tower(obs, right, pushing);
    if (!target)
        return cr::wait();
    const auto [threat, nearest] = nearest_threat(obs, pressured ? 15.1 : 12.);
    const auto ability = choose_ability(obs, target);
    const bool immediate = nearest < 12.;
    const bool finish = std::ranges::any_of(obs.placements, [&](const auto &placement) {
        if (!placement || placement->effective_cost.value_or(0.) > elixir)
            return false;
        const auto *card = find(placement->effective_card_id.value_or(placement->visible_card_id.value_or(0)));
        return card && card->ranked_crown_damage > 0 && std::ranges::any_of(obs.towers, [&](const auto &tower) {
            return tower.owner != obs.owner && tower.active.value_or(false) && tower.hitpoints &&
                   *tower.hitpoints > 0 && *tower.hitpoints <= card->ranked_crown_damage;
        });
    });
    if (!finish && !ability && !active_siege && has(IceGolemite.id))
        if (auto lure = assault::draw_across(obs))
            return *lure;
    Cover cover;
    if (!threat && !finish && !ability && !active_siege && target->tower_kind != "king") {
        cover = coverage(obs);
        std::optional<cr::Observation> attack;
        if (cover.slot >= 0) {
            // Filter new attacks only. Keep the original public budget for
            // pacing and never spend elixir which has not yet regenerated.
            cover.cost = std::max(0., cover.cost - .5 * obs.elixir_multiplier.value_or(1.));
            attack.emplace(obs);
            attack->hand_slots[cover.slot] = false;
            attack->effective_elixir = std::max(0., elixir - cover.cost);
        }
        const auto& available = attack ? *attack : obs;
        if (auto order = wave.join(available, memory.enemy_elixir))
            return *order;
        if (auto order = rotation.begin(available, (*target->position)[0] > 9000, memory.enemy_elixir))
            return *order;
        if (auto order = plan.start(available, (*target->position)[0] > 9000, memory.enemy_elixir))
            return *order;
        if (cycle_deck || siege_deck || has(GoblinDrill.id) || has(RoyalHogs.id)) {
            const bool escort_ready = pushing[(*target->position)[0] > 9000] > 1.5;
            if (auto play = pressure(available, *target, elixir, escort_ready, cover.cost))
                return *play;
        }
        // Price a new push only when no existing attack needs its support.
        if (!frontliner && !sparky)
            if (auto order = contest(available, (*target->position)[0] > 9000))
                return *order;
    }
    if (!immediate && !finish && !ability && obs.tick % (pressured ? 10 : 15) != 0)
        return cr::wait();
    if (!immediate && !finish && !pressured && !threat && !ability &&
        obs.tick % (obs.elixir_multiplier.value_or(1) > 1 ? 10 : 20) != 0)
        return cr::wait();
    // Compare the proposed play with waiting for the same short horizon.
    // On crowded boards use the static rules to bound decision time.
    const auto field = combat::observe(obs);
    const bool search = field.size() < 36;
    const double idle = search ? combat::value(field, 16) : 0.;
    double best = 0;
    cr::Action action = cr::wait();
    const double reserve = (obs.elixir_multiplier.value_or(1) > 1 ? 5.5 : 7.) -
                           (pressured && memory.enemy_elixir < 4 ? .65 : 0.);
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto &placement = obs.placements[slot];
        if (!placement || !obs.hand_slots[slot])
            continue;
        const auto id = placement->effective_card_id.value_or(placement->visible_card_id.value_or(0));
        const auto *card = cr::cards::find(id);
        if (!card)
            continue;
        const double cost = placement->effective_cost.value_or(card->base_cost);
        if (slot == cover.slot || cost + cover.cost > elixir)
            continue;
        const auto *variant = find_stats(id, placement->form_code.value_or(0));
        const auto &stats = variant ? *variant : card->stats;
        const double tower_x = (*target->position)[0] / 1000.0;
        const double tower_y = depth(obs.owner, (*target->position)[1]);
        double x = tower_x, y = 9;
        double value = elixir >= reserve ? 3.0 - slot * .3 - cost * 0.04 : -1.;
        bool answers_threat = false;
        const bool rear_cycle = !pressured && !threat && !frontliner && card->kind == Kind::troop &&
                                cost <= 2. && !stats.buildings_only.value_or(false) &&
                                stats.ranked_hitpoints.value_or(0) < 1000;
        if (card->kind == cr::cards::Kind::spell && id != cr::cards::GoblinBarrel.id &&
                   id != cr::cards::Graveyard.id) {
            if (const auto spell = expert::spell_cast(obs, slot, *card, stats, cost)) {
                const double gain = spell->value >= 90. ? spell->value : 7. + 4. * spell->value;
                if (gain > best && (gain >= 90. || !search ||
                    expert::saves_material(field, idle, *card, stats, spell->cell[0] + .5,
                                           obs.own_row(spell->cell[1]) + .5, cost))) {
                    best = gain;
                    action = cr::play(slot, spell->cell[0], spell->cell[1]);
                }
                continue;
            }
            if (expert::rolling(id))
                continue;
            if (!stats.splash.value_or(false))
                continue;
            const auto [cluster, cluster_score] = splash_target(obs, stats, cost);
            if (!cluster)
                continue;
            x = (*cluster->position)[0] / 1000.;
            y = depth(obs.owner, (*cluster->position)[1]);
            value = 16. + cluster_score - cost * .15;
        } else if (card->kind == cr::cards::Kind::building && id != cr::cards::GoblinDrill.id) {
            if (threat) {
                x = (*threat->position)[0] < 9000 ? 8.5 : 9.5;
                y = 10.;
                value = 12.5;
                answers_threat = true;
            } else if ((id == Mortar.id || id == Xbow.id) && elixir >= 7.7) {
                x = tower_x;
                y = 14.5;
                value = 5.6;
            } else if ((id == GoblinHut.id || id == FirespiritHut.id || id == ElixirCollector.id) &&
                       elixir >= 8.8) {
                x = tower_x < 9. ? 6.5 : 11.5;
                y = id == ElixirCollector.id ? 4.5 : 8.5;
                value = 4.7;
            } else
                continue;
        } else if (threat && id != Miner.id && !stats.buildings_only.value_or(false) &&
                   card->kind == cr::cards::Kind::troop) {
            x = (*threat->position)[0] / 1000.0;
            y = std::max(3.0, nearest - 2);
            const bool can_hit = !cr::cards::airborne(threat->name) || stats.targets_air.value_or(false);
            answers_threat = can_hit;
            value = can_hit ? 12. - cost * .5 - slot * .1 : -1.;
            if (pressured && can_hit) {
                const auto *victim = combat::profile(threat->name).stats;
                if (victim && !victim->targets_air.value_or(false) && stats.flying.value_or(false))
                    value += 1.4;
                if (victim && victim->splash.value_or(false) && stats.count.value_or(1) >= 3)
                    value -= 1.3;
                if (stats.splash.value_or(false) && obs.entities.size() >= 12)
                    value += .8;
            }
            if (can_hit && cost <= 2 && !stats.flying.value_or(false) && nearest > 9 && nearest < 14) {
                x = x < 9 ? 9.5 : 8.5;
                y = 10.5;
            }
            if (can_hit && stats.range.value_or(0) > 3500) {
                y = std::max(3., nearest - 3.7);
                x += x < 9 ? 1.4 : -1.4;
            }
        } else if (id == cr::cards::Miner.id || id == cr::cards::GoblinDrill.id ||
                   card->kind == cr::cards::Kind::spell) {
            y = tower_y + (memory.remote_plays % 2 ? .7 : -.7);
            x = tower_x + (memory.remote_plays % 2 ? -1.4 : 1.4);
            if (!threat && frontliner)
                value += 1.3;
            if ((id == GoblinBarrel.id || id == GoblinDrill.id) && memory.just_spent(Log.id) &&
                elixir >= 6)
                value += 1.2;
            if (id == Graveyard.id && frontliner && elixir >= 6.8)
                value += 1.5;
        } else if (!threat) {
            if (placement->form_code.value_or(0) > 0)
                value += .55;
            if (heavy && stats.base_hitpoints.value_or(0) > 850 && !frontliner)
                y = 3.5;
            if (cycle_deck && memory.enemy_elixir < 5.5 && stats.buildings_only.value_or(false)) {
                y = 14.5;
                value += 1.0;
            }
            if (pressured) {
                const bool finisher =
                    stats.buildings_only.value_or(false) || id == Assassin.id || id == RamRider.id;
                if (finisher && elixir >= reserve) {
                    y = 14.5;
                    value += 1.6;
                    if (memory.enemy_elixir < 4.5)
                        value += .9;
                } else if (!stats.buildings_only.value_or(false) && !frontliner && elixir >= 8.8) {
                    y = stats.range.value_or(1000) > 3000 ? 9.5 : 13.5;
                }
            }
            if (frontliner && !escort && !stats.buildings_only.value_or(false) && cost <= 5) {
                double forward = depth(obs.owner, (*frontliner->position)[1]);
                if (forward >= 9 && elixir >= 5.) {
                    x = (*frontliner->position)[0] / 1000.;
                    y = std::clamp(forward - 1.8, 4., 14.5);
                    value = 4. + 1.0 + cost * .2;
                }
            }
            if (active_siege && !stats.buildings_only.value_or(false) && elixir >= 5.3) {
                for (const auto &e : obs.entities)
                    if (e.owner != obs.owner && e.position && e.entity_kind == "character" &&
                        std::hypot((*e.position)[0] - (*active_siege->position)[0],
                                   (*e.position)[1] - (*active_siege->position)[1]) < 5000 &&
                        (!airborne(e.name) || stats.targets_air.value_or(false))) {
                        x = (*active_siege->position)[0] / 1000.;
                        y = std::min(14.5, depth(obs.owner, (*active_siege->position)[1]) + 1.5);
                        value = 8. - cost * .22;
                        break;
                    }
            }
            if (stats.buildings_only.value_or(false) && memory.just_spent(Cannon.id) &&
                memory.enemy_elixir < 5.5 && elixir >= 6.5)
                value += .85;
            if (id == ZapMachine.id && !sparky && elixir >= 7.7) {
                y = 3.5;
                value = 5.9;
            }
            if (sparky && id == GoblinGiant.id) {
                x = (*sparky->position)[0] / 1000.;
                y = std::min(14.5, depth(obs.owner, (*sparky->position)[1]) + 3.0);
                value = 7.5;
            }
        }
        const double response_elixir = elixir - cost + .6 * obs.elixir_multiplier.value_or(1.);
        if (immediate && cost >= 4. && response_elixir < 3. && !answers_threat)
            continue;
        const auto cells = obs.legal_cells(slot);
        auto distance = [=](cr::Cell c) {
            double cy = obs.owner == 0 ? c[1] + 0.5 : cr::rows - c[1] - 0.5;
            return std::hypot(c[0] + 0.5 - x, cy - y);
        };
        auto cell = std::ranges::min_element(cells, {}, distance);
        if (cell == cells.end())
            continue;
        value -= .05 * distance(*cell);
        bool troop = card->kind == cr::cards::Kind::troop && id != Miner.id;
        if (search && value > 0 && value < 30 && (troop || card->kind == cr::cards::Kind::building) &&
            id != GoblinDrill.id) {
            auto evaluate = [&](cr::Cell q) {
                double x = q[0] + .5, y = obs.owner == 0 ? q[1] + .5 : 32. - q[1] - .5;
                const double value = combat::deployed(field, stats, id, x, y, cost, !troop, 16, idle);
                return value - (rear_cycle && y > 12. ? 2. : 0.);
            };
            double merit = evaluate(*cell);
            if (troop) {
                for (const auto &spot : std::array{std::array{tower_x, 14.5}, std::array{tower_x, 6.5},
                                                   std::array{tower_x < 9 ? 14.5 : 3.5, 14.5}}) {
                    cr::Cell q{int(spot[0]), obs.owner == 0 ? int(spot[1]) : 31 - int(spot[1])};
                    if (q == *cell || !obs.is_legal_cell(slot, q[0], q[1]))
                        continue;
                    auto v = evaluate(q) - .8;
                    if (v > merit) {
                        cell = std::ranges::find(cells, q);
                        merit = v;
                    }
                }
            }
            value += 1.25 * std::clamp(merit, -12.0, 12.0);
        }
        if (value > best) {
            best = value;
            action = cr::play(slot, (*cell)[0], (*cell)[1]);
        }
    }
    return best < 90 && ability ? *ability : assault::reinforce(obs, action);
}
