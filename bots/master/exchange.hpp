#pragma once
#include "contact.hpp"
#include <chrono>

namespace contact {
struct Order {
    int slot;
    cr::Cell cell;
    const Card* card;
    const Stats* stats;
    double cost;
    Point p;

    bool spell() const {
        return card->kind == Kind::spell && card->id != GoblinBarrel.id && card->id != Graveyard.id;
    }
    bool forward() const {
        return !spell() && p.y >= 13. && (card->kind != Kind::building || card->id == GoblinDrill.id);
    }
    void add(Field& f, double after = 0.) const {
        if (!spell())
            deploy(f, *card, *stats, p, cost, true, after);
    }
    void commit(Field& f, double after = 0.) const {
        if (spell())
            f.cast(card,stats,p,after);
        else
            add(f, after);
    }
};

// A response is a hypothesis, never added to the observed card history.
// Prefer a known affordable pull against building seekers. Otherwise use
// the best available attacker or a generic guard while cards remain unseen.
template <class Memory> const Card* response_to(const Memory& m, bool air, bool rush, double bank) {
    const Card* best = nullptr;
    double score = 0.;
    for (auto [id, last] : m.last_seen) {
        const auto* c = find(id);
        if (!c || m.enemy_plays - last < 4 || c->base_cost > bank || c->kind == Kind::spell ||
            c->id == GoblinDrill.id || c->id == Miner.id || c->stats.buildings_only.value_or(false))
            continue;
        bool pull = rush && c->kind == Kind::building;
        if (!pull && air && !c->stats.targets_air.value_or(false))
            continue;
        const auto& s = c->stats;
        double dps = s.ranked_damage.value_or(0) * std::min(4, s.count.value_or(1)) * 1000. /
                     std::max(400, s.hit_speed_ms.value_or(1400));
        double priority = (pull ? 3. : 0.) + std::min(3., dps / 180.) - .22 * c->base_cost;
        if (priority > score) {
            best = c;
            score = priority;
        }
    }
    if (!best && m.last_seen.size() < 8 && bank >= 3.) {
        auto* proxy = air ? &Minions : &Knight;
        if (!m.last_seen.contains(proxy->id))
            return proxy;
    }
    return best;
}

inline std::vector<Order> orders(const cr::Observation& o, const Field& f, bool counter = false) {
    std::vector<Order> choices;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i])
            continue;
        auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        auto* c = find(id);
        if (!c)
            continue;
        const double cost = p->effective_cost.value_or(c->base_cost);
        if (cost > o.effective_elixir.value_or(0.))
            continue;
        const auto* s = find_stats(id, p->form_code.value_or(0));
        if (!s)
            s = &c->stats;
        const auto cells = o.legal_cells(i);
        if (cells.empty())
            continue;
        const auto begin = choices.size();
        auto offer = [&](Point aim, double limit = 2.6) {
            if (choices.size() >= begin + 10)
                return;
            auto dist = [&](cr::Cell cell) { return aim.gap2({cell[0] + .5, o.own_row(cell[1]) + .5}); };
            auto cell = *std::ranges::min_element(cells, {}, dist);
            if (dist(cell) > limit * limit)
                return;
            for (auto j = begin; j < choices.size(); ++j)
                if (choices[j].cell == cell)
                    return;
            choices.push_back({i, cell, c, s, cost, {cell[0] + .5, o.own_row(cell[1]) + .5}});
        };
        if (id == GoblinBarrel.id || id == Miner.id || id == GoblinDrill.id || id == Graveyard.id) {
            for (auto& a : f)
                if (a.tower && !a.own && (!a.king || (counter && o.own_player().crowns > 0)))
                    offer({a.p.x + (a.p.x < 9 ? -1. : 1.), a.p.y});
            continue;
        }
        bool spell = c->kind == Kind::spell;
        if (spell) {
            if (id == Rage.id) {
                // Place a field just ahead of moving allies or over
                // the contact point, so the pulse can also clear a swarm.
                for (const auto& a : f) {
                    if (!a.own || a.building || a.p.y < 7. || a.arrival > 1.75)
                        continue;
                    offer({a.p.x, std::min(29.5, a.p.y + 1.75 * a.speed)});
                    for (const auto& b : f)
                        if (!b.own && a.p.gap2(b.p) <= 36.)
                            offer({.5 * (a.p.x + b.p.x), .5 * (a.p.y + b.p.y)});
                }
                for (const auto& b : f)
                    if (!b.own && !b.building && b.p.y <= 19.)
                        offer({b.p.x, std::max(3., b.p.y - 1.75 * b.speed)});
                continue;
            }
            if (id == Tornado.id) {
                if (!counter) {
                    // Both towers can cover the central channel. A late pull
                    // can also bring an attacker into range of the king.
                    for (const auto& u : f) {
                        if (u.own || u.building || u.p.y > 18.)
                            continue;
                        double x = u.p.x < 9. ? 8.5 : 9.5;
                        offer({x, 7.5}, 1.);
                        offer({x, 11.5}, 1.);
                        offer({x, 6.5}, 1.);
                        offer({x, 14.5}, 1.);
                        offer({.5 * (x + u.p.x), std::min(15.5, u.p.y + 3.)});
                    }
                }
                for (const auto& a : f) {
                    if (!a.own || a.building || (!a.splash && !a.chain && !a.line))
                        continue;
                    for (const auto& b : f)
                        if (!b.own && !b.building && a.p.gap2(b.p) < 49. && b.p.y < 22.)
                            offer({b.p.x, std::min(20.5, b.p.y)});
                }
                continue;
            }
            if (expert::damage(id, *s) <= 0.)
                continue;
            for (const auto& t : f) {
                if (!t.tower || !t.own)
                    continue;
                if (!std::ranges::any_of(
                        f, [&](const auto& a) { return !a.own && a.arrival > 0. && a.p.gap2(t.p) < 16.; }))
                    continue;
                Point q = t.p;
                if (expert::rolling(id))
                    q.y = std::max(.5, q.y - 2.);
                offer(q, 1.5);
                if (expert::rolling(id))
                    offer({q.x, std::max(.5, q.y - 1.)}, 1.);
            }
            if (auto aim = expert::spell_cast(o, i, *c, *s, cost))
                offer({aim->cell[0] + .5, o.own_row(aim->cell[1]) + .5});
        }
        if (counter) {
            for (const auto& a : f) {
                if (a.tower || !a.own || a.p.y < 15.)
                    continue;
                const double x = a.p.x < 9 ? 3.5 : 14.5;
                if (spell) {
                    for (const auto& b : f)
                        if (!b.own && !b.tower && a.p.gap2(b.p) < 49.) {
                            offer(b.p);
                            if (id == BarbLog.id)
                                offer({b.p.x, b.p.y - 4.5});
                            for (const auto& t : f)
                                if (t.tower && !t.own && b.p.gap2(t.p) < 25.)
                                    offer({(b.p.x + t.p.x) * .5, (b.p.y + t.p.y) * .5});
                        }
                } else if (c->kind == Kind::troop) {
                    if (o.own_player().crowns > 0 && a.p.y >= 18.) {
                        offer({x, 20.5}, 1.5);
                        offer({x < 9 ? 8.5 : 9.5, 20.5}, 1.);
                    }
                    offer({x, 14.5});
                    if (s->range.value_or(0) > 3000)
                        offer({x, 12.5});
                }
            }
        }
        for (const auto& b : f) {
            if (counter || b.own || b.tower || b.p.y > 19.)
                continue;
            const bool left = b.p.x < 9;
            const double inner = left ? 1. : -1.;
            double y = std::clamp(b.p.y - b.speed, 5., 14.5);
            if (spell) {
                offer({b.p.x, expert::rolling(id) ? std::max(2., y - 3.) : y});
                offer(b.p);
                if (id == BarbLog.id) {
                    // The body appears at the far end of the roll.
                    // Intercept the approaching unit before the tower.
                    offer({b.p.x, std::max(2., b.p.y - 4.5 - 2.75 * b.speed)});
                    offer({b.p.x, std::max(2., b.p.y - 4.5)});
                }
            } else if (c->kind == Kind::building) {
                if (id == ElixirCollector.id)
                    continue;
                offer({9. - 1.5 * inner, 10.5});
                offer({9. - .5 * inner, 9.5});
                offer({b.p.x + 1.5 * inner, std::min(12.5, y)});
            } else if (!s->buildings_only.value_or(false) || id == IceGolemite.id) {
                if (b.air && !s->targets_air.value_or(false) && (b.structures || !b.vs_ground))
                    continue;
                const bool ranged = s->range.value_or(0) >= 3500;
                offer({b.p.x + inner * (ranged ? 2. : .5), std::max(3., y - (ranged ? 3.5 : 1.))});
                offer({9. - .5 * inner, 10.5});
                offer({b.p.x, y});
                offer({b.p.x + inner * 3., std::min(13.5, y + 1.)});
                if (ranged)
                    offer({b.p.x - 1.5 * inner, 6.5});
                // Intercept a backliner from the flank, off a piercing
                // attack's path through both our defender and the tower.
                if (b.line || b.chain || b.splash || b.range >= 4.) {
                    offer({b.p.x - 2. * inner, std::min(14.5, y + 1.)});
                    offer({b.p.x + 2. * inner, std::min(14.5, y + 1.)});
                }
            }
        }
        if (!spell && (c->kind == Kind::troop || id == Xbow.id || id == Mortar.id)) {
            const double x = id == HogRider.id ? 1.5 : 3.5;
            offer({x, 14.5});
            offer({18. - x, 14.5});
        }
    }
    return choices;
}

// Infer one possible response from the wave that is dealing damage, even
// if it reached the tower before our newest order. No predicted defender
// is recorded as an observed play.
struct Intercept {
    const Card* card;
    Point p;
    double delay;
    void add(Field& f) const { deploy(f, *card, card->stats, p, card->base_cost, false, delay); }
};

// An alternative line, never a second purchase in the same forecast.
// Check defenders that can arrive in time, including units
// the attacker cannot hit. Exclude cards that have not cycled back.
template <class Memory>
const Card* alternative(const Memory& m, const Piece& lead, const Card* first, double bank) {
    const Card* best = nullptr;
    double score = 0.;
    auto consider = [&](const Card* c) {
        if (!c || c == first || c->base_cost > bank || c->kind == Kind::spell || c->id == GoblinDrill.id ||
            c->id == Miner.id || c->stats.buildings_only.value_or(false) || c->id == ElixirCollector.id)
            return;
        const auto& s = c->stats;
        const bool pull = lead.structures && c->kind == Kind::building;
        const bool targets = lead.air ? s.targets_air.value_or(false) : s.targets_ground.value_or(true);
        if (!pull && !targets)
            return;
        const int count = std::clamp(s.count.value_or(1), 1, 6);
        double dps = targets ? s.ranked_damage.value_or(0) * count * 1000. /
                                   std::max(400, s.hit_speed_ms.value_or(1400)) : 0.;
        double hp = s.ranked_hitpoints.value_or(0) * count;
        bool safe = s.flying.value_or(false) ? !lead.vs_air : !lead.vs_ground;
        if (count > 1 && (lead.splash || lead.chain || lead.line)) {
            hp /= count;
            dps /= count;
        }
        double value = (pull ? 1000. : 0.) + std::min(1200., 2. * dps) - 120. * c->base_cost;
        if (!lead.structures)
            value += safe ? 750. : std::min(900., hp * .4);
        else if (s.range.value_or(0) >= 3500)
            value += 250.;
        if (value > score) {
            best = c;
            score = value;
        }
    };
    for (auto [id, last] : m.last_seen)
        if (m.enemy_plays - last >= 4)
            consider(find(id));
    if (!best && m.last_seen.size() < 8) {
        const auto* generic = lead.structures ? &Cannon : lead.vs_air ? &Knight : &Minions;
        if (!m.last_seen.contains(generic->id))
            consider(generic);
    }
    return best;
}

template <class Memory>
std::optional<Intercept> intercept(const Field& f, const Result& r, const Memory& m, double refill,
                                   const Card* first = nullptr) {
    Point objective = r.objective;
    if (r.priority < 240.) {
        // Price the continuation of an existing push even if its next
        // shot lands beyond the horizon. A home defender that might
        // eventually cross is too speculative to draw a guard now.
        if (r.follow < 1. || std::ranges::none_of(f, [](const Piece& a) {
                return a.own && !a.building && a.arrival <= 0. && a.p.y >= 16. && a.damage > 0.;
            }))
            return std::nullopt;
        objective = r.approach;
    }
    // Use the same edge-to-edge reach as contact. A siege building
    // cannot close even a small gap, so a fixed half-tile radius
    // would hide valid shots just outside the bridge column.
    double target_radius = 1.;
    for (const auto& t : f)
        if (t.tower && !t.own && t.p.gap2(objective) < .01) {
            target_radius = t.size;
            break;
        }
    const Piece* lead = nullptr;
    double priority = 0.;
    for (const auto& a : f) {
        if (!a.own || a.tower || a.damage <= 0. || a.hp <= 0. || a.p.y < 9.)
            continue;
        double gap = std::max(0., std::sqrt(a.p.gap2(objective)) - target_radius - a.size - a.range);
        if (!a.speed && gap > 0.)
            continue;
        const double time = a.ready + gap / std::max(.1, a.speed);
        if (time > r.end + .8)
            continue;
        const double value =
            (a.damage / a.period + std::min(500., a.hp * .15)) * (a.structures ? 1.4 : 1.) / (1. + .6 * time);
        if (value > priority) {
            priority = value;
            lead = &a;
        }
    }
    if (!lead)
        return std::nullopt;
    const double horizon = std::min(2.75, r.end - 1.5);
    if (horizon < .25)
        return std::nullopt;
    const double amount = m.enemy_elixir + horizon * refill + r.elixir_earned(false, horizon);
    const auto* guard = first ? alternative(m, *lead, first, amount)
                              : response_to(m, lead->air, lead->structures, amount);
    if (!guard)
        return std::nullopt;
    const auto& drop = f.drops[objective.x >= 9.];
    const bool landing = drop.card && lead->p.gap2(drop.center) < 8. &&
                         lead->arrival >= drop.landing - .01;
    const double reaction = landing ? drop.reveal : lead->arrival > 0. ? std::max(1.25,lead->arrival + .25) : .5;
    double delay = std::max(reaction, .25 * std::ceil(4. * (guard->base_cost - m.enemy_elixir) / refill));
    if (!r.rewards.empty())
        for (double at = .25 * std::ceil(4. * reaction); at < delay && at <= horizon; at += .25)
            if (guard->base_cost <= m.enemy_elixir + at * refill + r.elixir_earned(false, at)) {
                delay = at;
                break;
            }
    if (delay + 1. >= r.end)
        return std::nullopt;
    const bool left = lead->p.x < 9.;
    Point p{std::clamp(lead->p.x, 1.5, 16.5), std::clamp(lead->p.y + 2., 18.5, 23.5)};
    // A building seeker runs past a melee guard. Let the guard meet
    // the runner on its path to the tower instead of chasing from the river.
    if (lead->structures) {
        p.y = std::clamp(std::max(lead->p.y + 1., objective.y - 4.), 18.5, 24.5);
        const double u = std::clamp((p.y - lead->p.y) / std::max(.5, objective.y - lead->p.y), 0., 1.);
        p.x = std::floor(lead->p.x + (objective.x - lead->p.x) * u) + .5;
    }
    if (landing)
        p = {drop.center.x, std::clamp(drop.center.y - 1.5, 18.5, 27.5)};
    if (guard->kind == Kind::building)
        p = {left ? 7.5 : 10.5, 21.5};
    else if (guard->stats.range.value_or(0) >= 3500) {
        p.x = std::clamp(p.x + (left ? 2. : -2.), 1.5, 16.5);
        if (!landing)
            p.y = std::min(24.5, p.y + 2.5);
    }
    return Intercept{guard, p, delay};
}

// A win that depends on several uninterrupted seconds is still a race.
// Price non-decisive damage by how close it gets us to the next crown.
inline double utility(const Result& r, double enemy_budget, bool challenged = false) {
    if (r.won) {
        const double time = std::max(0., r.end - 2.);
        // A distant forecast is less certain, but winning at the
        // horizon still outranks taking a princess in regulation.
        return r.won * (11500. + 18500. / (1. + .07 * time * time));
    }
    auto progress = [&](int side) { return std::min(2200., r.low[side]) - std::min(2200., r.nearest[side]); };
    double focus = .48 * (progress(0) - progress(1));
    double crowns = 1800. * (r.destroyed[0] - r.destroyed[1]);
    // The response branch already accounts for interception. Do not
    // charge a second full discount for the same possible intervention.
    double confidence = challenged ? 1. : std::clamp(1. - enemy_budget * .065, .42, 1.);
    // A later deployment can still interrupt the remaining attacks.
    return focus + crowns + r.crown_swing + r.king_cover - .55 * r.exposed + r.progress[0] - r.progress[1] -
           (1. - confidence) * (r.loss[0] - r.early[0]) +
           .22 * (r.loss[1] - r.early[1]) + 175. * (r.survivors[1] - r.survivors[0]) +
           60. * (r.pressure[1] - r.pressure[0]) +
           // A future kill can be delayed or overflow the bank.
           185. * (r.elixir_earned(true) - r.elixir_earned(false) + .5 * r.unclaimed);
}

inline bool available(const cr::Observation& o, const cr::Ability& a) {
    return a.available.value_or(true) && a.remaining_cooldown_ms.value_or(0) <= 0 &&
           a.charges.value_or(1) > 0 && a.elixir_cost.value_or(0.) <= o.effective_elixir.value_or(0.) &&
           std::ranges::find(o.ability_sources, a.source_entity) != o.ability_sources.end();
}

inline Activation activation(const Field& f, const cr::Ability& a) {
    auto kind = power(a.ability_id);
    if (kind != Power::none)
        for (int i = 0; i < int(f.size()); ++i)
            if (f[i].own && !f[i].tower && f[i].entity == a.source_entity)
                return {kind, i};
    return {};
}

// While a card is travelling through our public command queue, compare a
// second interception with the best one available once that order clears.
// The pending card is present in every branch and its cost is already paid.
inline cr::Action in_transit(const cr::Observation& o, const History& history, double enemy) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(3);
    if (o.pending_actions.size() != 1 || o.effective_elixir.value_or(0.) < 1.)
        return cr::wait();
    const auto& sent = o.pending_actions.front();
    if (sent.owner != o.owner || sent.expected_execution_tick <= o.tick || sent.requested_tick >= o.tick)
        return cr::wait();
    const double start = (sent.requested_tick - o.tick) * .05;
    const double delay = .25 * std::ceil((sent.expected_execution_tick - o.tick) / 5.);
    if (start < -1. || delay > 1.25)
        return cr::wait();
    auto f = observe(o, history);
    if (f.size() > 28 || !std::ranges::any_of(f, [](const Piece& a) {
            return !a.own && !a.building && a.p.y <= 18.5 && a.damage > 0.;
        }))
        return cr::wait();

    const Card* paid = nullptr;
    int occupied_slot = -1;
    Point paid_at{};
    if (sent.kind == "play_card" && sent.hand_slot && sent.card_id && sent.target_grid &&
        *sent.hand_slot >= 0 && *sent.hand_slot < cr::hand_size) {
        occupied_slot = *sent.hand_slot;
        paid = find(*sent.card_id);
        if (!paid || paid->id == Mirror.id || paid->id == ElixirCollector.id)
            return cr::wait();
        const auto& cell = *sent.target_grid;
        paid_at = {cell[0]+.5,o.own_row(cell[1])+.5};
        const auto& mask = o.placements[occupied_slot];
        const int form = mask && mask->effective_card_id == paid->id ? mask->form_code.value_or(0) : 0;
        const auto* stats = find_stats(paid->id,form);
        const Order lead{occupied_slot,cell,paid,stats ? stats : &paid->stats,
                         sent.effective_cost.value_or(paid->base_cost),paid_at};
        lead.commit(f,start);
    } else if (sent.kind == "activate_ability" && sent.source_entity && sent.ability_id) {
        cr::Ability queued{};
        queued.source_entity = *sent.source_entity;
        queued.ability_id = *sent.ability_id;
        f.activation = activation(f,queued);
        if (f.activation.source < 0)
            return cr::wait();
        f.activation.delay = start;
    } else {
        return cr::wait();
    }

    constexpr int horizon = 35;
    const auto idle = project(f,o,horizon);
    if (idle.won > 0 || (idle.loss[1] < 300. && !idle.destroyed[1]))
        return cr::wait();
    const double baseline = utility(idle,enemy);
    double best = baseline, later = baseline;
    cr::Action chosen = cr::wait();
    auto consider = [&](const cr::Action& action, double cost, const auto& add) {
        auto at = [&](double when) {
            auto line = f;
            add(line,when);
            return project(std::move(line),o,horizon);
        };
        const auto now = at(0.);
        const double price = 235.*cost;
        later = std::max(later,utility(at(delay),enemy)-price);
        if (now.won < 0 || (now.loss[1]+200. > idle.loss[1] && now.destroyed[1] >= idle.destroyed[1]))
            return;
        const double gain = utility(now,enemy)-price;
        if (gain > best) {
            best = gain;
            chosen = action;
        }
    };
    // A skill has a separate public source and can resolve while a card
    // is still travelling. Its effect must beat using the same skill later.
    if (occupied_slot >= 0)
        for (const auto& skill : o.own_player().abilities) {
            if (Clock::now() >= deadline)
                break;
            if (!available(o,skill))
                continue;
            const auto effect = activation(f,skill);
            if (effect.source < 0)
                continue;
            consider(cr::activate_ability(skill.source_entity,skill.ability_id),
                     skill.elixir_cost.value_or(0.),[&](Field& line, double at) {
                         line.activation = effect;
                         line.activation.delay = at;
                     });
        }
    for (const auto& move : orders(o,f)) {
        if (move.slot == occupied_slot || move.forward() || move.card->id == Mirror.id ||
            (paid && !move.spell() && paid->kind == Kind::building && paid_at.gap2(move.p) < 4.))
            continue;
        if (Clock::now() >= deadline)
            break;
        consider(cr::play(move.slot,move.cell[0],move.cell[1]),move.cost,
                 [&](Field& line, double at) { move.commit(line,at); });
    }
    return best > later+150. ? chosen : cr::wait();
}
} // namespace contact
