#pragma once

#include "cards.hpp"
#include "cr_arena.hpp"
#include "forecast.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <vector>

namespace initiative {
using namespace cr::cards;

enum class Role { cycle, shield, support, runner, heavy, remote, siege };
struct CardPlay {
    const Card* card;
    const Stats* stats;
    double cost;
    int slot;
    int form;
    cr::Id visible_id;
    Role role;
};

inline Role role(const Card& card, const Stats& stats) {
    const auto id = card.id;
    if (id == Miner.id || id == Graveyard.id || id == GoblinBarrel.id || id == GoblinDrill.id)
        return Role::remote;
    if (id == Xbow.id || id == Mortar.id)
        return Role::siege;
    if (id != IceGolemite.id && stats.buildings_only.value_or(false)) {
        return stats.ranked_hitpoints.value_or(0) >= 4300 && stats.range.value_or(0) < 3500
                   ? Role::heavy : Role::runner;
    }
    if (stats.ranked_hitpoints.value_or(0) >= 1350 && stats.range.value_or(0) < 3000)
        return Role::shield;
    if (card.base_cost <= 2 && stats.ranked_hitpoints.value_or(0) < 1000)
        return Role::cycle;
    return Role::support;
}

inline std::optional<CardPlay> hand(const cr::Observation& obs, int slot) {
    if (!obs.hand_slots[slot] || !obs.placements[slot])
        return std::nullopt;
    const auto& p = *obs.placements[slot];
    const auto* card = find(p.effective_card_id.value_or(p.visible_card_id.value_or(0)));
    if (!card)
        return std::nullopt;
    const int form = p.form_code.value_or(0);
    const auto* stats = find_stats(card->id, form);
    if (!stats)
        stats = &card->stats;
    const auto type = role(*card, *stats);
    if (card->kind != Kind::troop && type != Role::remote && type != Role::siege)
        return std::nullopt;
    return CardPlay{card, stats, p.effective_cost.value_or(card->base_cost), slot, form,
                    p.visible_card_id.value_or(card->id), type};
}

inline bool front_role(Role r) { return r == Role::heavy || r == Role::shield; }

struct Intel {
    double elixir;
    int plays;
    const std::map<cr::Id, int>& seen;

    double answer(const CardPlay& play, double arrival, double income) const {
        double risk = .27; // The rest of the enemy hand is unobserved.
        for (const auto& [id, played] : seen) {
            const auto* card = find(id);
            if (!card || card->base_cost > elixir + std::min(3., arrival * income))
                continue;
            const auto& s = card->stats;
            const bool fragile_remote = play.card->id == GoblinBarrel.id || play.card->id == Graveyard.id;
            const bool air = play.stats->flying.value_or(false);
            const bool structure = card->kind == Kind::building && id != ElixirCollector.id;
            const bool splash = s.splash.value_or(false) &&
                                (s.targets_ground.value_or(true) || card->kind == Kind::spell);
            const bool hitter = s.ranked_damage.value_or(0) >= 500 && !s.buildings_only.value_or(false);
            double match = 0.;
            if (fragile_remote && (splash || id == Log.id || id == BarbLog.id))
                match = .9;
            else if (play.role == Role::heavy || play.role == Role::runner || play.role == Role::siege) {
                if (structure)
                    match = .9;
                if (air && s.targets_air.value_or(false) && (hitter || s.range.value_or(0) >= 3500))
                    match = .9;
                if (!air && hitter && card->kind == Kind::troop)
                    match = .62;
            }
            // A reply several plays away is less likely to meet a short attack.
            const double ready = plays - played >= 4 ? 1. : std::min(.8, (plays - played) * .15 + arrival * .045);
            risk = std::max(risk, match * ready);
        }
        return risk;
    }
};

struct UnitTrack { cr::Id id; int y; };
struct Lane {
    const cr::Tower* tower = nullptr;
    const cr::Entity* lead = nullptr;
    double defense = 0., threat = 0., guard = 0.;
    bool pull = false;
};

struct FollowUp {
    int lead_slot, start, due;
    cr::Id lead_id, visible_lead_id, card_id;
    int form, slot, side;
    cr::Cell cell;
    bool executed = false;
};

struct Offense {
    std::vector<UnitTrack> previous;
    std::array<Lane, 2> lanes{};
    std::optional<FollowUp> next;
    int last_tick = -1;
    int last_attack = -100;
    int last_side = -1;
    std::array<int, 2> joined_at{-100, -100};

    void update(const cr::Observation& obs) {
        lanes = {};
        for (const auto& t : obs.towers)
            if (t.owner != obs.owner && t.position && t.tower_kind != "king" && t.active.value_or(false))
                lanes[(*t.position)[0] > 9000].tower = &t;
        std::vector<UnitTrack> current;
        for (const auto& e : obs.entities) {
            if (!e.position || (e.entity_kind != "character" && e.entity_kind != "building"))
                continue;
            const int x = (*e.position)[0], y = obs.own_y((*e.position)[1]);
            auto& lane = lanes[x > 9000];
            const double health = e.hitpoints.value_or(450);
            if (e.owner != obs.owner) {
                const double strength = std::clamp(health / 1050., .20, 2.5);
                if (e.entity_kind == "character" && y < 18000)
                    lane.threat += strength * (y < 14000 ? 1. : .65);
                if (y >= 15500 || e.entity_kind == "building")
                    lane.defense += strength;
                if (e.entity_kind == "building" && y >= 16000 && y < 24500) {
                    lane.pull = true;
                    if (std::abs(x - 9000) < 2500)
                        lanes[x <= 9000].pull = true;
                }
                continue;
            }
            if (y < 14700)
                lane.guard += std::min(1.7, health / 1700.);
            if (e.entity_kind != "character" || y < 8000 || y > 22000 || health < 550)
                continue;
            current.push_back({e.entity_id, y});
            const auto prior = std::ranges::find(previous, e.entity_id, &UnitTrack::id);
            if (obs.tick > last_tick && obs.tick <= last_tick + 10 && prior != previous.end() &&
                y >= prior->y + 100 && (!lane.lead || health > lane.lead->hitpoints.value_or(450)))
                lane.lead = &e;
        }
        previous = std::move(current);
        last_tick = obs.tick;
    }

    double reserve(const cr::Observation& obs, const Intel& enemy, int side) const {
        const auto& other = lanes[1 - side];
        return (obs.elixir_multiplier.value_or(1.) > 1. ? 1.3 : 2.) +
               std::clamp((enemy.elixir - 5.) * .27, -.8, 1.) +
               1.6 * std::max(0., other.threat - other.guard * .65);
    }

    bool safe(int side, bool advancing) const {
        const auto& own = lanes[side];
        const auto& other = lanes[1 - side];
        return own.tower && own.threat < .15 &&
               (other.threat < .15 || (advancing && other.threat <= other.guard + .15));
    }

    static double arrival(const CardPlay& p, int row) {
        if (p.role == Role::remote || p.role == Role::siege)
            return 2.;
        const double target = 25. - std::max(1., p.stats->range.value_or(0) / 1000.);
        return 2. + std::max(0., target - row - .5) * 50. / std::max(1, p.stats->move_speed.value_or(60));
    }

    static std::optional<cr::Cell> place(const cr::Observation& obs, const CardPlay& p, int side, int col, int row) {
        for (const auto& [dx, dy] : std::array<cr::Cell, 7>{{{0,0},{-1,0},{1,0},{0,-1},{0,1},{0,-2},{0,2}}}) {
            const int x = side ? 17 - col - dx : col + dx;
            const int y = obs.own_row(row + dy);
            if (obs.is_legal_cell(p.slot, x, y))
                return cr::Cell{x, y};
        }
        return std::nullopt;
    }

    std::optional<cr::Action> follow(const cr::Observation& obs, const Intel& enemy) {
        if (!next)
            return std::nullopt;
        const auto p = *next;
        const auto cancel = [&]() -> std::optional<cr::Action> { next.reset(); return std::nullopt; };
        const auto card = hand(obs, p.slot);
        if (!safe(p.side, false) || !card || card->card->id != p.card_id || card->form != p.form ||
            !obs.is_legal_cell(p.slot, p.cell[0], p.cell[1]) || obs.tick > p.due + 10)
            return cancel();
        if (lanes[p.side].defense > 2.6 || (lanes[p.side].pull && card->role == Role::runner))
            return cancel();
        const auto is_lead = [&](const cr::PendingAction& a) {
            return a.kind == "play_card" && a.requested_tick == p.start && a.hand_slot == p.lead_slot &&
                   (!a.card_id || a.card_id == p.lead_id || a.card_id == p.visible_lead_id);
        };
        const bool queued = obs.pending_actions.size() == 1 && is_lead(obs.pending_actions.front());
        if (!obs.pending_actions.empty() && !queued)
            return cancel();
        if (queued && obs.pending_actions.front().status != "queued")
            return cancel();
        next->executed = p.executed || std::ranges::any_of(obs.events, [&](const cr::Event& event) {
                return event.owner == obs.owner && event.event_type == "action_executed" &&
                       (event.card_id == p.lead_id || event.card_id == p.visible_lead_id) &&
                       event.tick >= p.start && event.tick <= p.due + 10;
            });
        if (obs.tick < p.due)
            return std::nullopt;
        if (!queued && !next->executed)
            return cancel();
        const double left = obs.effective_elixir.value_or(0.) - card->cost;
        if (left < std::max(1., reserve(obs, enemy, p.side) - .7))
            return cancel();
        next.reset();
        last_attack = obs.tick;
        return cr::play(p.slot, p.cell[0], p.cell[1]);
    }

    std::optional<cr::Action> choose(const cr::Observation& obs, const Intel& enemy, bool preferred) {
        if (next || obs.tick < last_attack + 20)
            return std::nullopt;
        const double elixir = obs.effective_elixir.value_or(0.);
        const double income = obs.elixir_multiplier.value_or(1.) / 2.8;
        std::array<std::optional<CardPlay>, cr::hand_size> cards;
        for (int slot = 0; slot < cr::hand_size; ++slot)
            cards[slot] = hand(obs, slot);
        const bool heavy_in_hand = std::ranges::any_of(cards, [](const auto& p) {
            return p && p->role == Role::heavy;
        });
        double best = 0.;
        int selected_side = 0;
        bool selected_join = false;
        std::optional<cr::Action> selected;
        std::optional<FollowUp> planned;
        for (int side : {0, 1}) {
            const auto& lane = lanes[side];
            const bool joining = lane.lead && obs.tick >= joined_at[side] + 80;
            if (!safe(side, joining))
                continue;
            const auto* front = joining ? combat::profile(lane.lead->name).stats : nullptr;
            const double front_y = front ? obs.own_y((*lane.lead->position)[1]) / 1000. : 0.;
            const bool cover = front && front->range.value_or(0) < 3000 && lane.lead->hitpoints.value_or(0) >= 1300;
            const bool ranged = front && front->range.value_or(0) >= 3500;
            const double bridge = front ? (16. - front_y) * 50. / std::max(1, front->move_speed.value_or(60)) : 10.;
            const double lane_score = (preferred == side ? .12 : 0.) +
                (5000. - lane.tower->hitpoints.value_or(5000)) * .00032 -
                .34 * lane.defense + (side != last_side && obs.tick < last_attack + 90 ? .28 : 0.);
            for (const auto& a : cards) {
                if (!a || elixir < a->cost)
                    continue;
                const auto& p = *a;
                const double kept = reserve(obs, enemy, side);
                const auto id = p.card->id;
                const bool remote = p.role == Role::remote, rapid = p.role == Role::runner;
                const bool rear = p.role == Role::heavy;
                const bool siege = p.role == Role::siege;
                const bool escort = ((cover && bridge <= 2.2 && bridge >= -.7 &&
                                      (remote || rapid || p.role == Role::support)) ||
                                     (ranged && bridge >= .6 && bridge <= 3.5 && front_role(p.role))) &&
                                    p.cost <= 5.;
                const double minimum = rear ? 8.7 : siege ? 8. : escort ? 4. : rapid || remote ? 6. : 8.2;
                if (elixir < minimum || (p.role == Role::cycle && heavy_in_hand && elixir >= 8.7))
                    continue;
                const bool direct = rapid || remote || siege || escort;
                const int col = id == HogRider.id || id == Miner.id || id == Graveyard.id ? 1 :
                                siege || id == RoyalHogs.id ? 2 : 3;
                const int row = id == Miner.id ? 26 : id == GoblinDrill.id ? 23 : remote ? 25 :
                                siege ? 12 : rear ? 3 : direct ? (escort && p.role == Role::support ? 12 : 14) : 8;
                const auto cell = place(obs, p, side, col, row);
                if (!cell)
                    continue;
                const double eta = arrival(p, obs.own_row((*cell)[1]));
                if (obs.remaining_ms && *obs.remaining_ms < eta * 1000.)
                    continue;
                const double risk = enemy.answer(p, eta, income);
                const double budget = elixir - p.cost - (rear && lanes[1 - side].threat < .15
                                                         ? std::min(1.75, kept) : kept);
                if (budget < 0 || (siege && lane.pull))
                    continue;
                double score = lane_score + (rear ? 2.7 : direct ? 2.9 : 1.2) +
                               (escort ? 2. : 0.) + .3 * std::min(3., budget) -
                               risk * (direct ? 1.35 : .65) - p.cost * .19;
                if (rapid && lane.pull)
                    score -= 2.1;
                if (id == Graveyard.id && !cover)
                    score -= 2.4;
                if (id == SuspiciousBush.id || id == SkeletonBalloon.id)
                    score += .2;
                const auto consider = [&](double value, std::optional<FollowUp> followup = std::nullopt) {
                    if (value <= best)
                        return;
                    best = value;
                    selected_side = side;
                    selected_join = escort;
                    selected = cr::play(p.slot, (*cell)[0], (*cell)[1]);
                    planned = followup;
                };
                consider(score);
                if ((p.role != Role::shield && id != Miner.id && !rapid) || joining || elixir < 7. || lane.defense > 1.)
                    continue;
                // Commit only to complementary cards whose arrival can coincide.
                for (const auto& b : cards) {
                    if (!b || b->slot == p.slot || b->cost > budget + 1.)
                        continue;
                    const bool runner = (p.role == Role::shield || id == Miner.id) && b->role == Role::runner && !lane.pull;
                    const bool tower_spawn = b->role == Role::remote &&
                        (rapid ? b->card->id == Miner.id : id != Miner.id && b->card->id != Miner.id);
                    if ((!runner && !tower_spawn) || (id == Miner.id && b->cost > 3.) || (rapid && lane.pull))
                        continue;
                    const bool miner = b->card->id == Miner.id;
                    const int sx = miner || b->card->id == HogRider.id || b->card->id == Graveyard.id ? 1 : 3;
                    const int sy = miner ? 26 : tower_spawn ? 25 : 14;
                    const auto second = place(obs, *b, side, sx, sy);
                    if (!second)
                        continue;
                    const double first_eta = p.role == Role::shield ? arrival(p, 14) : eta;
                    const double second_eta = arrival(*b, obs.own_row((*second)[1]));
                    const double order = b->card->id == Miner.id ? -.4 : .35;
                    const int delay = std::max(5, 5 * int(std::lround((first_eta - second_eta + order) * 4.)));
                    if (delay > 80 || b->cost > budget + .5 + income * delay / 20. ||
                        (obs.remaining_ms && second_eta * 1000. + delay * 50 > *obs.remaining_ms))
                        continue;
                    const auto first_cell = p.role == Role::shield ? place(obs, p, side, col, 14) : cell;
                    // A cheap runner can follow a Miner already drawing tower fire.
                    const double overlap = id == Miner.id ? 4.7 : 1.25;
                    if (!first_cell || std::abs(arrival(p, obs.own_row((*first_cell)[1])) -
                                                second_eta - delay / 20.) > overlap)
                        continue;
                    const double pair_score = score + 2.8 - .28 * b->cost - .012 * delay -
                        .85 * enemy.answer(*b, second_eta + delay / 20., income);
                    if (pair_score <= best)
                        continue;
                    consider(pair_score, FollowUp{p.slot, obs.tick, obs.tick + delay, id, p.visible_id, b->card->id,
                                                   b->form, b->slot, side, *second});
                    selected = cr::play(p.slot, (*first_cell)[0], (*first_cell)[1]);
                }
            }
        }
        if (selected) {
            last_attack = obs.tick;
            last_side = selected_side;
            if (selected_join)
                joined_at[selected_side] = obs.tick;
            next = planned;
        }
        return selected;
    }
};
} // namespace initiative
