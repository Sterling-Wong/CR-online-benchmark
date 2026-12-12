#pragma once
#include "cards.hpp"
#include "forecast.hpp"
#include "cr_arena.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace assault {
using namespace cr::cards;

struct Choice {
    int slot;
    const Card* card;
    const Stats* stats;
    double cost;
};

inline std::optional<Choice> option(const cr::Observation& obs, int slot) {
    const auto& p = obs.placements[slot];
    if (!p || !obs.hand_slots[slot])
        return std::nullopt;
    const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
    const auto* card = find(id);
    if (!card || (card->kind != Kind::troop && id != Graveyard.id && id != GoblinBarrel.id))
        return std::nullopt;
    const auto* form = find_stats(id, p->form_code.value_or(0));
    const double cost = p->effective_cost.value_or(card->base_cost);
    if (cost > obs.effective_elixir.value_or(0.))
        return std::nullopt;
    return Choice{slot, card, form ? form : &card->stats, cost};
}

// Once an attack has been chosen on the open side, shorten its walk
// to an existing push. Keep defensive orders and the other lane intact.
inline cr::Action reinforce(const cr::Observation& obs, cr::Action action) {
    const auto* play = std::get_if<cr::Play>(&action);
    if (!play || obs.own_player().crowns != 1 || obs.own_row(play->cell[1]) < 12 ||
        obs.own_row(play->cell[1]) >= 16 || std::abs(play->cell[0] - 8.5) < 3.)
        return action;
    const auto card = option(obs, play->slot);
    if (!card || card->card->kind != Kind::troop || card->card->id == Miner.id)
        return action;
    const bool right = play->cell[0] >= 9;
    for (const auto& t : obs.towers)
        if (t.owner != obs.owner && t.position && t.active.value_or(false) && t.tower_kind != "king" &&
            ((*t.position)[0] >= 9000) == right)
            return action;
    bool joined = false;
    for (const auto& u : obs.entities) {
        if (!u.position || u.entity_kind != "character" || ((*u.position)[0] >= 9000) != right)
            continue;
        const int y = obs.own_y((*u.position)[1]);
        if (u.owner != obs.owner && y < 18500)
            return action;
        if (u.owner == obs.owner && y >= 19000 && u.hitpoints.value_or(0) > 400)
            joined = true;
    }
    if (joined) {
        const int row = obs.own_row(20);
        for (int col : {3, 4, 2}) {
            const int x = right ? 17 - col : col;
            if (obs.is_legal_cell(play->slot, x, row))
                return cr::play(play->slot, x, row);
        }
    }
    return action;
}

// A building-only decoy keeps walking after it draws melee attention.
// Estimate the crossing at order execution, before the decoy can move.
inline std::optional<cr::Action> draw_across(const cr::Observation& obs) {
    int slot = -1;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto c = option(obs, i);
        if (c && c->card->id == IceGolemite.id)
            slot = i;
    }
    if (slot < 0)
        return std::nullopt;
    const cr::Entity* enemy = nullptr;
    int nearest = 17400;
    for (const auto& u : obs.entities) {
        if (!u.position || u.owner == obs.owner || u.entity_kind != "character")
            continue;
        const int y = obs.own_y((*u.position)[1]);
        if (y < nearest) {
            nearest = y;
            enemy = &u;
        }
    }
    if (!enemy || nearest < 13700 || enemy->hitpoints.value_or(0) < 850)
        return std::nullopt;
    const auto* s = combat::profile(enemy->name).stats;
    if (!s || s->buildings_only.value_or(false) || s->flying.value_or(false) ||
        s->range.value_or(5000) > 1800 || !s->targets_ground.value_or(true) ||
        enemy->name.starts_with("MegaKnight") || enemy->name.starts_with("Assassin"))
        return std::nullopt;
    const bool right = (*enemy->position)[0] > 9000;
    const double x = (*enemy->position)[0] / 1000.;
    const double y = nearest / 1000. - s->move_speed.value_or(60) / 50.;
    const double to_tower = std::hypot(x - (right ? 14.5 : 3.5), y - 6.5);
    if (to_tower < 5.7 || std::abs(x - 9.) < 3.)
        return std::nullopt;
    for (const auto& u : obs.entities) {
        if (!u.position || u.owner != obs.owner || airborne(u.name) ||
            (u.entity_kind != "character" && u.entity_kind != "building"))
            continue;
        if (std::hypot((*u.position)[0] / 1000. - x, obs.own_y((*u.position)[1]) / 1000. - y) < 5.8)
            return std::nullopt;
    }
    const double sight = enemy->name.starts_with("Pekka") ? 5. : 5.5;
    for (int col : {9, 8}) {
        const int cx = right ? 17 - col : col;
        const int row = std::clamp(int(y), 11, 14);
        const double distance = std::hypot(cx + .5 - x, row + .5 - y);
        if (distance < std::min(sight + .7, to_tower - .4) &&
            obs.is_legal_cell(slot, cx, obs.own_row(row)))
            return cr::play(slot, cx, obs.own_row(row));
    }
    return std::nullopt;
}

inline bool safe(const cr::Observation& obs, bool right) {
    for (const auto& unit : obs.entities) {
        if (!unit.position || unit.owner == obs.owner)
            continue;
        const int y = obs.own_y((*unit.position)[1]);
        if (unit.entity_kind == "character" && y < 17500)
            return false;
        if (unit.entity_kind == "building" && y < 23500 &&
            std::abs((*unit.position)[0] - (right ? 14500 : 3500)) < 6500)
            return false;
    }
    return true;
}

// Track the advance of an existing wave, including troops left over from
// defense. Build a new commitment only after the last visible contact ends.
struct Wave {
    struct Track { cr::Id id; int y; };
    std::vector<Track> prior;
    int last = -1, committed = -100;
    std::array<const cr::Entity*, 2> lead{};

    void update(const cr::Observation& obs) {
        lead = {};
        std::vector<Track> current;
        for (const auto& e : obs.entities) {
            if (e.owner != obs.owner || !e.position || e.entity_kind != "character")
                continue;
            const int y = obs.own_y((*e.position)[1]);
            if (y < 8000 || y > 18000 || e.hitpoints.value_or(0) < 550)
                continue;
            current.push_back({e.entity_id, y});
            const auto it = std::ranges::find(prior, e.entity_id, &Track::id);
            if (last < 0 || obs.tick != last + 5 || it == prior.end() || y - it->y < 100)
                continue;
            auto& front = lead[(*e.position)[0] > 9000];
            if (!front || e.hitpoints > front->hitpoints)
                front = &e;
        }
        last = obs.tick;
        prior = std::move(current);
    }

    std::optional<cr::Action> join(const cr::Observation& obs, double opponent) {
        const double elixir = obs.effective_elixir.value_or(0.);
        if (obs.tick < committed + 90 || elixir < 4. || elixir + .5 < opponent)
            return std::nullopt;
        double best = 0.;
        std::optional<cr::Action> selected;
        for (int side : {0, 1}) {
            const auto* unit = lead[side];
            if (!unit || !safe(obs, side))
                continue;
            const auto* front = combat::profile(unit->name).stats;
            if (!front || !std::ranges::any_of(obs.towers, [&](const cr::Tower& t) {
                    return t.owner != obs.owner && t.position && t.tower_kind != "king" &&
                           t.active.value_or(false) && ((*t.position)[0] > 9000) == side;
                }))
                continue;
            const double y = obs.own_y((*unit->position)[1]) / 1000.;
            const double at_bridge = (16. - y) * 50. / std::max(1, front->move_speed.value_or(60));
            const bool tank = *unit->hitpoints >= 1300 && front->range.value_or(0) <= 2500;
            const bool ranged = front->range.value_or(0) >= 3500;
            if (at_bridge > 3.5 || (!tank && !ranged))
                continue;
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                const auto b = option(obs, slot);
                if (!b || b->cost > 5. || elixir - b->cost < (opponent < 3. ? 1. : 2.))
                    continue;
                const auto& stats = *b->stats;
                const auto id = b->card->id;
                if (id == Miner.id || b->card->kind != Kind::troop)
                    continue;
                const bool rush = stats.buildings_only.value_or(false) && id != IceGolemite.id;
                const bool shield = stats.ranked_hitpoints.value_or(0) >= 1400 && stats.range.value_or(0) < 3000;
                const bool support = stats.range.value_or(0) >= 3500 || stats.count.value_or(1) >= 3;
                // A ranged survivor needs cover first. A tank needs damage
                // behind it. Wait if the new body would arrive out of order.
                if (ranged && (!shield || at_bridge < .75))
                    continue;
                if (tank && ((!rush && !support) || at_bridge > 1.8))
                    continue;
                const int col = id == HogRider.id ? 1 : 3;
                const int row = tank && !rush ? 12 : 14;
                const int x = side ? 17 - col : col;
                if (!obs.is_legal_cell(slot, x, obs.own_row(row)))
                    continue;
                const double dps = stats.ranked_damage.value_or(0) * stats.count.value_or(1) *
                                   1000. / std::max(500, stats.hit_speed_ms.value_or(1200));
                const double grade = (rush ? 3. : 1.) + std::min(2., dps / 225.) - .22 * b->cost;
                if (grade > best) {
                    best = grade;
                    selected = cr::play(slot, x, obs.own_row(row));
                }
            }
        }
        if (selected)
            committed = obs.tick;
        return selected;
    }
};

// Use the public draw preview to time a runner behind a cheap screen.
// The preview never authorizes play. Wait until the card is in a legal
// slot and re-evaluate the lane, available elixir and placement mask.
struct Rotation {
    int sent = -1;
    cr::Id runner = 0;
    bool right = false;

    std::optional<cr::Action> follow(const cr::Observation& obs) {
        if (sent < 0)
            return std::nullopt;
        if (obs.tick > sent + 60 || !safe(obs, right)) {
            sent = -1;
            return std::nullopt;
        }
        if (!obs.pending_actions.empty())
            return cr::wait();
        const int x = runner == HogRider.id ? 1 : 2;
        const int col = right ? 17 - x : x;
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto c = option(obs, slot);
            if (!c || c->card->id != runner)
                continue;
            sent = -1;
            if (obs.is_legal_cell(slot, col, obs.own_row(14)))
                return cr::play(slot, col, obs.own_row(14));
            return std::nullopt;
        }
        if (obs.own_player().next_card == runner && obs.tick - sent < 40)
            return cr::wait();
        sent = -1;
        return std::nullopt;
    }

    std::optional<cr::Action> begin(const cr::Observation& obs, bool side, double enemy) {
        const auto next = obs.own_player().next_card.value_or(0);
        if ((next != HogRider.id && next != RoyalHogs.id) || !safe(obs, side))
            return std::nullopt;
        const int x = side ? 14 : 3, y = obs.own_row(14);
        const double reserve = enemy < 4. ? 0. : 1.5;
        const double spare = obs.effective_elixir.value_or(0.) - find(next)->base_cost - reserve;
        for (auto id : {IceGolemite.id, Skeletons.id, IceSpirits.id, ElectroSpirit.id}) {
            for (int slot = 0; slot < cr::hand_size; ++slot) {
                const auto c = option(obs, slot);
                if (!c || c->card->id != id || c->cost > spare || !obs.is_legal_cell(slot, x, y))
                    continue;
                *this = {obs.tick, next, side};
                return cr::play(slot, x, y);
            }
        }
        return std::nullopt;
    }
};

// Run a cheap rotation around a repeatable tower threat. Reserve the
// cheapest useful answer in hand and look ahead to the next visible draw.
// An engaged lane stays with the contact policy.
struct Turnover {
    int last_cycle = -100;
    int last_attack = -100;
    bool attack_right = false;
    cr::Id runner = 0;

    static bool core(cr::Id id) {
        return id == HogRider.id || id == RoyalHogs.id || id == GoblinDrill.id ||
               id == Xbow.id || id == RoyalGiant.id || id == GoblinBarrel.id ||
               id == Wallbreakers.id;
    }

    std::optional<cr::Action> choose(const cr::Observation& obs, bool right, double opponent) {
        const auto& player = obs.own_player();
        if (player.crowns || obs.phase != "normal" || obs.remaining_ms.value_or(0) < 18000)
            return std::nullopt;
        int cheap = 0;
        bool threat = false;
        for (auto id : player.deck) {
            const auto* c = find(id);
            cheap += c && c->kind == Kind::troop && c->base_cost == 1;
            threat |= core(id);
        }
        if (!threat || cheap < 2 || !safe(obs, right))
            return std::nullopt;
        const double bank = obs.effective_elixir.value_or(0.);
        double answer = 5.;
        int cycle = -1;
        bool spirit = false;
        const Card* attack = nullptr;
        int slot = -1;
        double price = 0.;
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto& p = obs.placements[i];
            if (!p)
                continue;
            const auto* c = find(p->effective_card_id.value_or(p->visible_card_id.value_or(0)));
            if (!c)
                continue;
            const auto cost = p->effective_cost.value_or(c->base_cost);
            if (core(c->id)) {
                if (!attack || cost < price) {
                    attack = c;
                    slot = i;
                    price = cost;
                }
            } else if (c->kind == Kind::troop && cost == 1. && obs.hand_slots[i]) {
                if (cycle < 0 || c->id != Skeletons.id) {
                    cycle = i;
                    spirit = c->id != Skeletons.id;
                }
            } else if (c->kind == Kind::building || (c->kind == Kind::troop && cost >= 2.))
                answer = std::min(answer, cost);
        }
        const bool advantage = opponent <= 3.;
        const double reserve = advantage ? 1. : std::min(3.5, answer) - .5 * obs.elixir_multiplier.value_or(1.);
        const bool joining = last_attack > last_cycle && obs.tick - last_attack <= 55 &&
            std::ranges::any_of(obs.events, [&](const auto& e) {
                return e.tick >= last_attack && e.owner == obs.owner && e.card_id == runner &&
                       e.event_type == "action_executed";
            });
        if (attack && obs.hand_slots[slot] && bank >= price + reserve && !joining) {
            int x = 3, y = 14;
            if (attack->id == HogRider.id)
                x = 1;
            if (attack->id == RoyalHogs.id)
                x = 2;
            if (attack->id == GoblinBarrel.id)
                y = 25;
            if (attack->id == GoblinDrill.id)
                y = 23;
            if (attack->id == Xbow.id) {
                x = 2;
                y = 12;
            }
            x = right ? 17 - x : x;
            if (obs.is_legal_cell(slot, x, obs.own_row(y))) {
                last_attack = obs.tick;
                attack_right = right;
                runner = attack->id;
                return cr::play(slot, x, obs.own_row(y));
            }
        }
        if (cycle >= 0 && obs.tick >= last_cycle + 55 && bank >= reserve + 1.) {
            if (joining && !safe(obs, attack_right))
                return std::nullopt;
            if (attack && !joining && bank < price + reserve)
                return cr::wait();
            const bool push = joining || spirit || advantage;
            const int col = push ? 3 : 8, row = obs.own_row(push ? 14 : 8);
            const int x = (joining ? attack_right : right) ? 17 - col : col;
            if (obs.is_legal_cell(cycle, x, row)) {
                last_cycle = obs.tick;
                return cr::play(cycle, x, row);
            }
        }
        // Keep a near-ready win condition funded through the next draw.
        if (bank < 7. && (attack || core(player.next_card.value_or(0))))
            return cr::wait();
        return std::nullopt;
    }
};

struct Plan {
    int tick = -1, gap = 0, lead_slot = -1, support_slot = -1;
    cr::Id support_id = 0;
    cr::Cell cell{};

    // The second card can use a different, still playable slot while the
    // first is queued. Discard the plan on any change in legality or risk.
    std::optional<cr::Action> follow(const cr::Observation& obs) {
        if (tick < 0)
            return std::nullopt;
        if (!safe(obs, cell[0] >= 9)) {
            tick = -1;
            return std::nullopt;
        }
        if (obs.tick < tick + gap)
            return cr::wait();
        const int started = tick;
        tick = -1;
        if (obs.tick > started + gap + 5)
            return std::nullopt;
        const auto support = option(obs, support_slot);
        if (!support || support->card->id != support_id ||
            !obs.is_legal_cell(support_slot, cell[0], cell[1]))
            return std::nullopt;
        if (!obs.pending_actions.empty()) {
            const auto& queued = obs.pending_actions.front();
            if (obs.pending_actions.size() != 1 || queued.hand_slot != lead_slot ||
                queued.requested_tick != started)
                return std::nullopt;
        }
        return cr::play(support_slot, cell[0], cell[1]);
    }

    std::optional<cr::Action> start(const cr::Observation& obs, bool right, double enemy) {
        const double elixir = obs.effective_elixir.value_or(0.);
        if (elixir < (enemy < 4. ? 6. : 7.5) || !safe(obs, right))
            return std::nullopt;
        const auto col = [&](int x) { return right ? 17 - x : x; };
        std::optional<cr::Action> selected;
        double best = 0.;
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto a = option(obs, i);
            if (!a || a->card->kind != Kind::troop || a->stats->ranked_hitpoints.value_or(0) < 1350 ||
                a->cost > 5. || a->stats->range.value_or(0) > 3000)
                continue;
            const auto first = a->card->id;
            const bool miner = first == Miner.id;
            const int x = col(miner ? 1 : 3), y = obs.own_row(miner ? 26 : 14);
            if (!obs.is_legal_cell(i, x, y))
                continue;
            for (int j = 0; j < cr::hand_size; ++j) {
                if (j == i)
                    continue;
                const auto b = option(obs, j);
                if (!b || a->cost + b->cost > elixir)
                    continue;
                const auto second = b->card->id;
                const bool remote = second == Graveyard.id || second == GoblinBarrel.id;
                const bool rush = b->stats->buildings_only.value_or(false);
                const bool swarm = b->stats->count.value_or(1) >= 3;
                if (!(remote || rush || swarm || second == Assassin.id || second == Ghost.id))
                    continue;
                if (second == IceGolemite.id || (a->stats->buildings_only.value_or(false) && rush &&
                    first != IceGolemite.id) || (miner && remote))
                    continue;
                const int bx = col(second == Graveyard.id || second == HogRider.id ? 1 : 3);
                const int by = obs.own_row(remote ? 25 : 14);
                if (!obs.is_legal_cell(j, bx, by))
                    continue;
                // Synchronize at the approach to the tower. Remote attackers
                // skip the walk, while a fast runner may overtake its cover.
                const double front = miner ? 2. : 2. + 230. / a->stats->move_speed.value_or(60);
                const double rear = remote ? 2. : 2. + 230. / b->stats->move_speed.value_or(60);
                const int delay = std::clamp(int(std::round(4. * (front - rear + .7))), 1, 9) * 5;
                double grade = (remote ? 5. : rush ? 4. : swarm ? 2. : 3.) - .25 * (a->cost + b->cost);
                if (first == RageBarbarian.id && second == Balloon.id)
                    grade += 3.;
                if (miner || first == IceGolemite.id)
                    grade += 1.;
                if (grade <= best)
                    continue;
                best = grade;
                *this = {obs.tick, delay, i, j, second, {bx, by}};
                selected = cr::play(i, x, y);
            }
        }
        return selected;
    }
};
} // namespace assault
