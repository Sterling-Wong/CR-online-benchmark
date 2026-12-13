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
            f.committed.push_back({card, p, after});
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
            auto dist = [&](cr::Cell cell) { return aim.gap2({cell[0] + .5, o.own_row(cell[1]) + .5}); };
            auto cell = *std::ranges::min_element(cells, {}, dist);
            if (dist(cell) > limit * limit || choices.size() >= begin + 10)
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
    const Piece* lead = nullptr;
    double priority = 0.;
    for (const auto& a : f) {
        if (!a.own || a.tower || a.damage <= 0. || a.hp <= 0. || a.p.y < 9.)
            continue;
        double gap = std::max(0., std::sqrt(a.p.gap2(objective)) - 1.5 - a.range);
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
    const double amount = m.enemy_elixir + horizon * refill;
    const auto* guard = first ? alternative(m, *lead, first, amount)
                              : response_to(m, lead->air, lead->structures, amount);
    if (!guard)
        return std::nullopt;
    const double reaction = lead->arrival > 0. ? 1.25 : .5;
    const double delay = std::max(reaction, (guard->base_cost - m.enemy_elixir) / refill);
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
    if (guard->kind == Kind::building)
        p = {left ? 7.5 : 10.5, 21.5};
    else if (guard->stats.range.value_or(0) >= 3500) {
        p.x = std::clamp(p.x + (left ? 2. : -2.), 1.5, 16.5);
        p.y = std::min(24.5, p.y + 2.5);
    }
    return Intercept{guard, p, delay};
}

// A win that depends on several uninterrupted seconds is still a race.
// Price non-decisive damage by how close it gets us to the next crown.
inline double utility(const Result& r, double enemy_budget, bool challenged = false) {
    if (r.won) {
        const double time = std::max(0., r.end - 2.);
        return r.won * (30000. - 400. * r.end) / (1. + .07 * time * time);
    }
    auto progress = [&](int side) { return std::min(2200., r.low[side]) - std::min(2200., r.nearest[side]); };
    double focus = .48 * (progress(0) - progress(1));
    double crowns = 1800. * (r.destroyed[0] - r.destroyed[1]);
    // The response branch already accounts for interception. Do not
    // charge a second full discount for the same possible intervention.
    double confidence = challenged ? 1. : std::clamp(1. - enemy_budget * .065, .42, 1.);
    return focus + crowns + r.crown_swing + r.progress[0] - (1. - confidence) * (r.loss[0] - r.early[0]) - r.progress[1] +
           .22 * (r.loss[1] - r.early[1]) + 175. * (r.survivors[1] - r.survivors[0]) +
           60. * (r.pressure[1] - r.pressure[0]);
}

// The next decision after a guard is revealed may be a spell, a
// reinforcement elsewhere, or no follow-up. Forecast the remaining
// hand at that point. None of these counterfactual orders is queued.
struct Followup {
    const cr::Observation& obs;
    double enemy, rate;
    std::chrono::steady_clock::time_point deadline;
    struct Option {
        const Card* card;
        const Stats* stats;
        double cost;
        int slot;
    };
    std::vector<Option> hand;

    Followup(const cr::Observation& o, double amount, std::chrono::steady_clock::time_point end)
        : obs(o), enemy(amount), rate(o.elixir_multiplier.value_or(1.) / 2.8), deadline(end) {
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto& p = o.placements[i];
            if (!p)
                continue;
            const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
            const auto* c = find(id);
            if (!c || id == Mirror.id)
                continue;
            const auto* s = find_stats(id, p->form_code.value_or(0));
            hand.push_back({c, s ? s : &c->stats, p->effective_cost.value_or(c->base_cost), i});
        }
        if (auto* c = find(o.own_player().next_card.value_or(0)); c && c->id != Mirror.id)
            hand.push_back({c, &c->stats, double(c->base_cost), -1});
    }

    double after(const Field& line, const Result& stop, const Order* first, const Intercept& reply,
                 bool defending, int horizon) const {
        const double open = utility(stop, enemy, true);
        if (stop.won > 0 || stop.end <= reply.delay + 2.25 || rate <= 0.)
            return open;
        const double bank = obs.effective_elixir.value_or(0.) - (first ? first->cost : 0.);
        double best = open;
        const bool air = reply.card->stats.flying.value_or(false);
        const bool left = reply.p.x < 9.;
        for (auto [card, stats, cost, slot] : hand) {
            if (std::chrono::steady_clock::now() >= deadline)
                break;
            if (slot == (first ? first->slot : -1))
                continue;
            const bool spell = card->kind == Kind::spell;
            const bool building = card->kind == Kind::building;
            if (spell && (card->id == GoblinBarrel.id || card->id == Graveyard.id ||
                          expert::damage(card->id, *stats) <= 0. ||
                          (air && !stats->targets_air.value_or(false))))
                continue;
            if (!spell && (!defending || stats->buildings_only.value_or(false) ||
                           (air && !building && !stats->targets_air.value_or(false)) ||
                           card->id == Miner.id || card->id == GoblinDrill.id || card->id == ElixirCollector.id))
                continue;
            double when = std::max(reply.delay + 1.25, .25 * std::ceil(4. * (cost - bank) / rate));
            if (when > reply.delay + 3.5 || when + 1.25 >= stop.end)
                continue;
            Point p = reply.p;
            if (defending) {
                if (building)
                    p = {left ? 7.5 : 10.5, 10.5};
                else {
                    const double speed = reply.card->stats.move_speed.value_or(60) / 50.;
                    p.y = std::clamp(p.y - (when - reply.delay + .5) * speed, 5.5, 13.5);
                    if (!spell && stats->range.value_or(0) >= 3500) {
                        p.x += left ? 2. : -2.;
                        p.y -= 3.;
                    }
                }
            } else if (card->id != Log.id && card->id != BarbLog.id) {
                // Include a nearby tower only when the spell also
                // reaches the guard. Aim at the guard in other cases.
                for (const auto& a : line) {
                    if (!a.tower || a.own || a.king)
                        continue;
                    double radius = stats->spell_radius.value_or(2000) * .001;
                    if (a.p.gap2(p) <= 4. * radius * radius)
                        p = {.5 * (p.x + a.p.x), .5 * (p.y + a.p.y)};
                }
            }
            if (expert::rolling(card->id)) {
                p.y = std::min(14.5, p.y - 2.);
                if (reply.p.y - p.y > (card->id == Log.id ? 10.7 : 5.1))
                    continue;
            }
            p.x = std::floor(std::clamp(p.x, 0., 17.)) + .5;
            p.y = std::floor(std::clamp(p.y, 0., 31.)) + .5;
            if (!spell && std::ranges::any_of(line, [&](const Piece& a) {
                    return a.building && a.p.gap2(p) < (building ? 9. : 2.25);
                }))
                continue;
            auto evaluate = [&](double delay) {
                auto next = line;
                if (!spell)
                    deploy(next, *card, *stats, p, cost, true, delay);
                auto final = project(next, obs, horizon, spell ? Cast{card, p, delay} : Cast{});
                double value = utility(final, enemy, true) - 235. * cost;
                if (final.won <= 0 && (defending ? final.loss[1] >= stop.loss[1]
                                                 : final.loss[0] <= stop.loss[0] && final.follow <= stop.follow))
                    return open;
                return value;
            };
            double gain = evaluate(when);
            if (gain > best && std::chrono::steady_clock::now() < deadline) {
                // A speculative line should survive one more observation.
                double slow = evaluate(when + .25);
                best = std::max(best, .5 * (gain + std::min(gain, slow)));
            }
        }
        return open + .7 * (best - open);
    }
};

// One affordable alternative to a local guard is a race for the
// exposed crown. Only use already revealed cards back in rotation.
template <class Memory>
std::optional<Intercept> counterattack(const Field& f, const Memory& m, double refill) {
    if (refill <= 0.)
        return {};
    std::optional<Intercept> best;
    double priority = 0.;
    for (const auto& [id, seen] : m.last_seen) {
        if (m.enemy_plays - seen < 4)
            continue;
        auto* c = find(id);
        if (!c || c->base_cost > m.enemy_elixir + 1.5 * refill)
            continue;
        const bool remote = id == GoblinBarrel.id || id == GoblinDrill.id || id == Miner.id;
        const bool rush = id == RamRider.id || id == BattleRam.id || id == RoyalHogs.id ||
                          id == HogRider.id || id == Wallbreakers.id || id == Balloon.id ||
                          id == AngryBarbarians.id || id == Prince.id || id == Assassin.id;
        if (!remote && !rush)
            continue;
        for (const auto& t : f) {
            if (!t.own || !t.tower || (t.king && !t.damage))
                continue;
            double x = t.p.x;
            if (t.king) {
                x = 3.5;
                for (const auto& other : f)
                    if (other.own && other.tower && !other.king && other.p.x < 9.)
                        x = 14.5;
            }
            double delay = std::max(.5, (c->base_cost - m.enemy_elixir) / refill);
            double speed = std::max(.7, c->stats.move_speed.value_or(60) / 50.);
            double arrival = delay + (remote ? 3.5 : 2. + (15.5 - t.p.y) / speed);
            double damage = remote ? 350. : c->stats.ranked_damage.value_or(250) *
                                                    std::min(3, c->stats.count.value_or(1));
            double value = damage / (arrival * std::max(800., t.hp));
            if (!remote)
                for (const auto& a : f)
                    if (a.own && !a.tower && std::abs(a.p.x - x) < 4. && a.p.y < 17.)
                        value *= .65;
            if (value > priority) {
                priority = value;
                Point p = remote ? Point{std::floor(t.p.x) + .5, std::floor(t.p.y + 1.) + .5}
                                 : Point{x, 17.5};
                best = Intercept{c, p, delay};
            }
        }
    }
    return best;
}

template <class Memory>
double contest(const cr::Observation& o, const Memory& m, const Field& line, int horizon, Cast cast,
               const Result& r, const Followup* plan = nullptr, const Order* first = nullptr) {
    const double prior = utility(r, m.enemy_elixir);
    const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
    auto guard = intercept(line, r, m, refill);
    const auto race = plan ? counterattack(line, m, refill) : std::nullopt;
    if (!guard && !race)
        return prior;
    const double open = utility(r, m.enemy_elixir, true);
    // Each response starts from the same deployment. The opponent can
    // decline an unfavorable trade. Never spend both cards together.
    auto answer = [&](const Intercept& choice, bool defending = false) {
        auto defended = line;
        choice.add(defended);
        if (cast.card)
            defended.committed.push_back(cast);
        auto stopped = project(defended, o, horizon);
        const double benefit = plan ? plan->after(defended, stopped, first, choice, defending, horizon)
                                    : utility(stopped, m.enemy_elixir, true);
        double value = benefit + 200. * choice.card->base_cost;
        return std::min(open, value);
    };
    double response = guard ? answer(*guard) : open;
    auto other = guard ? intercept(line, r, m, refill, guard->card) : std::nullopt;
    if (other) {
        const double second = answer(*other);
        // With a complete public rotation, protect against the better
        // reply. A partially revealed deck can use proxy cards, so
        // neither hypothesis should decide the entire exchange.
        response = m.last_seen.size() >= 8 ? std::min(response, second) : .5 * (response + second);
    }
    if (race)
        response += .6 * std::min(0., answer(*race, true) - response);
    return std::min(prior, open + .65 * (response - open));
}

// A surviving wave may already be forcing a response. Price the marginal
// value of reinforcement against the same opposing deployments as waiting.
// Recompute on each public frame. A predicted reply never queues a card.
template <class Memory>
std::optional<cr::Action> counterpush(const cr::Observation& o, const Field& f, const Memory& m,
                                      std::chrono::steady_clock::time_point deadline) {
    constexpr int horizon = 44;
    const double elixir = o.effective_elixir.value_or(0.);
    if (elixir < 1. || f.size() > 24)
        return std::nullopt;
    const auto idle = project(f, o, horizon);
    if (idle.loss[1] > 0. || idle.won < 0)
        return std::nullopt;
    auto choices = orders(o, f, true);
    if (choices.empty())
        return std::nullopt;
    const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
    const double reserve = std::min(3.5, m.enemy_elixir) - 1.5 * refill;
    auto price = [&](const Order& move) {
        return 235. * move.cost + 165. * std::max(0., reserve - elixir + move.cost);
    };
    double best = 0.;
    const Followup plan(o, m.enemy_elixir, deadline);
    const double hold = contest(o, m, f, horizon, {}, idle, &plan);
    // Include the standing wave when locating a possible pull or a
    // defender. The new card may be a spell, or pressure the other lane.
    auto marginal = [&](const Order& move, double delay) {
        auto line = f;
        move.add(line, delay);
        Cast cast = move.spell() ? Cast{move.card, move.p, delay} : Cast{};
        const auto r = project(line, o, horizon, cast);
        return contest(o, m, line, horizon, cast, r, &plan, &move) - hold;
    };
    const Order* reinforcement = nullptr;
    std::stable_sort(choices.begin(), choices.end(), [](const Order& a, const Order& b) {
        return a.spell() != b.spell() ? a.spell() : a.cost < b.cost;
    });
    for (const auto& move : choices) {
        if (std::chrono::steady_clock::now() >= deadline)
            break;
        const double gain = marginal(move, 0.) - price(move);
        if (gain > best) {
            best = gain;
            reinforcement = &move;
        }
    }
    if (!reinforcement) {
        // Give the opponent time to reveal a response if our current
        // wave already threatens damage. Near the cap, leave the hand
        // available for cycle and formation orders.
        if (idle.priority >= 240. && elixir + 3. * refill < 10.)
            return cr::wait();
        return std::nullopt;
    }
    const Order& move = *reinforcement;
    if (elixir + .5 * refill < 10. && std::chrono::steady_clock::now() < deadline) {
        // Waiting can line up a spell or bring a tank in front of its
        // escort. Recheck the card and the defenders on the next frame.
        if (marginal(move, .5) - price(move) > best + 100.)
            return cr::wait();
    }
    return cr::play(move.slot, move.cell[0], move.cell[1]);
}

// Keep distinct responses for each hand slot. A block that is weak alone
// may buy enough time for the follow-up to save a tower.
struct Line {
    const Order* order = nullptr;
    double value = -1e8, loss = 1e8;
};
struct Continuations {
    std::array<Line, cr::hand_size> efficient, safest;
    void offer(const Order& move, double value, double loss) {
        auto& a = efficient[move.slot];
        auto& b = safest[move.slot];
        if (value > a.value)
            a = {&move, value, loss};
        if (loss < b.loss || (loss == b.loss && value > b.value))
            b = {&move, value, loss};
    }
    std::vector<Line> candidates() const {
        std::vector<Line> result;
        for (int i = 0; i < cr::hand_size; ++i) {
            if (efficient[i].order)
                result.push_back(efficient[i]);
            if (safest[i].order != efficient[i].order)
                result.push_back(safest[i]);
        }
        std::stable_sort(result.begin(), result.end(),
                         [](const auto& a, const auto& b) { return a.value > b.value; });
        return result;
    }
};

// An unaffordable card is still visible. Estimate the option of waiting
// for its price, without turning a hypothetical position into an action.
// Recheck the real mask, queue, form and available funds on each new view.
template <class Budget>
bool bank_for_answer(const cr::Observation& o, const Field& f, const Result& idle, double best, double enemy,
                     const Budget& budget, std::chrono::steady_clock::time_point deadline) {
    const double bank = o.effective_elixir.value_or(0.);
    const double rate = o.elixir_multiplier.value_or(1.) / 2.8;
    if (rate <= 0. || idle.loss[1] < 250. || idle.won > 0)
        return false;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = o.placements[slot];
        if (!p || !p->effective_cost || *p->effective_cost <= bank)
            continue;
        const double cost = *p->effective_cost;
        const double delay = .25 * std::ceil(4. * (cost - bank) / rate);
        if (delay > 2. || delay + 1.25 >= idle.end)
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* c = find(id);
        if (!c || id == Mirror.id || id == Miner.id || id == GoblinDrill.id || id == ElixirCollector.id)
            continue;
        const auto* variant = find_stats(id, p->form_code.value_or(0));
        const auto& s = variant ? *variant : c->stats;
        bool building = c->kind == Kind::building, spell = c->kind == Kind::spell;
        if (spell && expert::damage(id, s) <= 0.)
            continue;
        if (!building && s.buildings_only.value_or(false))
            continue;
        std::vector<Point> tested;
        for (const auto& foe : f) {
            if (foe.own || foe.building || foe.p.y > 19. ||
                (foe.air && !building && !s.targets_air.value_or(false)))
                continue;
            double inner = foe.p.x < 9. ? 1. : -1.;
            const double y = std::clamp(foe.p.y - foe.speed * (delay + 1.), 5., 13.);
            const bool ranged = s.range.value_or(0) >= 3500;
            std::array<Point, 2> options;
            if (building)
                options = {Point{9. - 1.5 * inner, 10.5},
                           Point{foe.p.x + 2. * inner, std::clamp(y, 9., 12.)}};
            else if (spell)
                options = {Point{foe.p.x, y - (expert::rolling(id) ? 3. : 0.)}, Point{foe.p.x, foe.p.y}};
            else
                options = {Point{foe.p.x + inner * (ranged ? 2. : .5), y - (ranged ? 3. : 1.)},
                           Point{9. - 1.5 * inner, 10.5}};
            for (auto q : options) {
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                q.x = std::floor(std::clamp(q.x, 1., 16.)) + .5;
                q.y = std::floor(std::clamp(q.y, 2., 14.)) + .5;
                if (tested.size() >= 6 ||
                    std::ranges::any_of(tested, [&](Point a) { return a.gap2(q) < .1; }))
                    continue;
                if (!spell && std::ranges::any_of(f, [&](const Piece& a) {
                        return a.building && a.p.gap2(q) < (building ? 9. : 2.25);
                    }))
                    continue;
                tested.push_back(q);
                const auto after = [&](double at) {
                    auto g = f;
                    if (!spell)
                        deploy(g, *c, s, q, cost, true, at);
                    return project(g, o, 40, spell ? Cast{c, q, at} : Cast{});
                };
                auto eval = [&](const Result& r) { return utility(r, enemy) - budget(cost) - 80. * delay; };
                auto next = after(delay);
                if (next.won < 0 || next.loss[1] + 180. > idle.loss[1] || eval(next) <= best)
                    continue;
                // Require a margin for an extra observation of latency.
                auto late = after(delay + .25);
                if (late.won >= 0 && .5 * (eval(next) + eval(late)) > best + 60.)
                    return true;
            }
        }
    }
    return false;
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

template <class Memory>
std::optional<cr::Action> respond(const cr::Observation& o, const History& history, const Memory& m,
                                  const std::optional<cr::Action>& attack) {
    // Retain the separate ability policy outside fights and for effects
    // whose contribution the combat model cannot yet estimate.
    if (attack && power(std::get<cr::ActivateAbility>(*attack).ability_id) == Power::none)
        return std::nullopt;
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(6);
    const auto elixir = o.effective_elixir.value_or(0.);
    if (elixir < 1. || (o.entities.empty() && (elixir < 4. || o.tick % 10)))
        return std::nullopt;
    const auto f = observe(o, history);
    if (f.size() > 32)
        return std::nullopt;
    bool contact = false, support = false, incoming = false;
    double wave_hp = 0.;
    for (auto& b : f) {
        if (b.tower)
            continue;
        if (b.own) {
            support |= b.p.y >= 15. && b.hp > 450;
            if (!b.building && b.p.y >= 15. && b.ready <= 1.)
                wave_hp += b.hp;
            continue;
        }
        if (b.arrival > 1.25) {
            incoming |= b.p.y <= 15.;
            continue;
        }
        if (!b.building && b.approaching && b.p.y <= 19. && b.hp >= 400. &&
            (b.speed >= 1.7 || b.hp >= 3200. || b.range >= 3.5 || b.charge > 0.))
            incoming = true;
        if (!b.building && (b.p.y <= 14.75 || (b.range >= 4. && b.p.y <= 17.5)))
            contact = true;
        for (auto& a : f)
            if (a.tower && a.own && b.damage > 0. && b.p.gap2(a.p) <= std::pow(b.reach(a), 2))
                contact = true;
    }
    if (!contact && !incoming) {
        if (!attack && (wave_hp >= 500. || (elixir >= 4. && o.tick % 10 == 0)))
            return counterpush(o, f, m, deadline);
        return std::nullopt;
    }
    // A rolling spell against a fresh swarm has value beyond the visible
    // bodies (e.g. more Graveyard spawns). Keep the dedicated spell model
    // for hands with no troop, structure or displacement to compare.
    bool alternatives = std::ranges::any_of(f, [](const auto& a) { return !a.own && a.arrival > 0.; });
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i] || p->effective_cost.value_or(0.) > elixir)
            continue;
        auto* c = find(p->effective_card_id.value_or(p->visible_card_id.value_or(0)));
        if (c && (c->kind != Kind::spell || c->id == Tornado.id || c->id == Rage.id ||
                  c->id == Lightning.id || c->id == BarbLog.id))
            alternatives = true;
    }
    if (!alternatives && o.ability_sources.empty())
        return std::nullopt;
    constexpr int horizon = 40;
    const auto idle = project(f, o, horizon);
    double best = contest(o, m, f, horizon, {}, idle);
    cr::Action chosen = cr::wait();
    const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
    auto budget = [&](double cost) {
        const double need = std::min(3., m.enemy_elixir);
        return 235. * cost +
               145. * (std::max(0., need - elixir + cost - 2. * refill) -
                       std::max(0., need - elixir - 2. * refill)) -
               260. * std::min(cost, std::max(0., elixir + 1.5 * refill - 10.));
    };
    if (!contact && idle.loss[1] < 250. && !idle.won)
        return std::nullopt;
    // A skill and a deployment draw from the same bank. A single heavy
    // intruder may justify either one. When neither improves the exchange
    // we can keep the elixir and reconsider on the next public frame.
    double residual = idle.loss[1];
    for (const auto& a : o.own_player().abilities) {
        if (!available(o, a))
            continue;
        const auto skill = activation(f, a);
        if (skill.source < 0)
            continue;
        auto line = f;
        line.activation = skill;
        const auto active = project(line, o, horizon);
        double cost = a.elixir_cost.value_or(0.);
        double value = contest(o, m, line, horizon, {}, active) - budget(cost);
        if (value > best) {
            best = value;
            residual = active.loss[1];
            chosen = cr::activate_ability(a.source_entity, a.ability_id);
        }
    }
    if (!alternatives && !attack && std::holds_alternative<cr::Wait>(chosen))
        return std::nullopt;
    auto choices = orders(o, f);
    // A late pull may fail even if the nominal simulation still turns
    // the runner. Allow one more decision interval for target acquisition
    // and for uncertainty in path length across the river.
    double room = 1e3;
    for (const auto& a : f) {
        if (a.own || !a.approaching || !a.structures || a.speed <= 0.)
            continue;
        for (const auto& t : f)
            if (t.tower && t.own)
                room = std::min(room, (std::sqrt(a.p.gap2(t.p)) - a.reach(t)) /
                                          (a.speed * (a.charge > 0. ? 2. : 1.)));
    }
    // Before the river, also price delaying the best intervention by two
    // decisions. Spend now if delaying costs a hit or a terminal outcome.
    double later = best;
    Continuations continuations;
    // Evaluate low-cost answers first on crowded frames.
    std::stable_sort(choices.begin(), choices.end(),
                     [](const Order& a, const Order& b) { return a.cost < b.cost; });
    for (const auto& move : choices) {
        if (Clock::now() >= deadline)
            break;
        auto line = f;
        move.add(line);
        Cast cast = move.spell() ? Cast{move.card, move.p} : Cast{};
        auto played = project(line, o, horizon, cast);
        const bool far = move.forward() && !support && played.loss[1] >= idle.loss[1] &&
                         played.survivors[0] >= idle.survivors[0] - .1;
        double value = contest(o, m, line, horizon, cast, played);
        value -= budget(move.cost);
        if (far && idle.loss[1] > 0. && !played.won)
            value -= .45 * std::min(2000., idle.loss[1]);
        if (!contact && value > best && !move.forward() && elixir + refill < 10. &&
            (move.card->kind != Kind::building || room > 3.25)) {
            auto delayed = f;
            move.add(delayed, .5);
            cast.start = .5;
            auto after = project(delayed, o, horizon, cast);
            if (after.loss[1] <= played.loss[1] + 50. && !after.won && !played.won)
                later =
                    std::max(later, contest(o, m, delayed, horizon, cast, after) - budget(move.cost) + 65.);
        }
        continuations.offer(move, value, played.loss[1]);
        if (value > best) {
            residual = played.loss[1];
            best = value;
            chosen = cr::play(move.slot, move.cell[0], move.cell[1]);
        }
    }
    // Refine an interception around the best coarse cells. A single
    // radius boundary can buy a fictitious hit. Keep only savings that
    // survive a later deployment against the same baseline response.
    if (contact && residual >= 200. && residual <= idle.loss[1] && Clock::now() < deadline) {
        const auto stop = std::min(deadline, Clock::now() + std::chrono::microseconds(1800));
        const auto& original = chosen;
        const double original_loss = residual;
        const auto* play = std::get_if<cr::Play>(&original);
        const Order* anchor = nullptr;
        for (const auto& move : choices)
            if (play && play->slot == move.slot && play->cell == move.cell)
                anchor = &move;
        auto test = [&](const Order& move, double delay) {
            auto line = f;
            move.add(line, delay);
            const auto cast = move.spell() ? Cast{move.card, move.p, delay} : Cast{};
            auto r = project(line, o, horizon, cast);
            double value = contest(o, m, line, horizon, cast, r) - budget(move.cost);
            return std::pair{r, value};
        };
        if (anchor || std::holds_alternative<cr::Wait>(original)) {
            const auto [late, base] = anchor ? test(*anchor, .25) : std::pair{idle, best};
            const double nominal = best;
            std::array<bool, cr::hand_size> tried{};
            for (const auto& candidate : continuations.candidates()) {
                const auto& at = *candidate.order;
                if (at.p.y >= 15. || at.forward() || tried[at.slot] || at.card->id == ElixirCollector.id)
                    continue;
                tried[at.slot] = true;
                constexpr std::array<cr::Cell, 8> neighbors{{
                    {0, -1}, {1, 0}, {-1, 0}, {0, 1}, {1, -1}, {-1, -1}, {1, 1}, {-1, 1}}};
                for (auto offset : neighbors) {
                    if (Clock::now() >= stop)
                        break;
                    Order probe = at;
                    probe.p.x += offset[0];
                    probe.p.y += offset[1];
                    if (probe.p.x < 0. || probe.p.x > 18. || probe.p.y < 0. || probe.p.y > 15.)
                        continue;
                    probe.cell = {int(probe.p.x), o.own_row(int(probe.p.y))};
                    if (!o.is_legal_cell(probe.slot, probe.cell[0], probe.cell[1]) ||
                        std::ranges::any_of(choices, [&](const Order& m) {
                            return m.slot == probe.slot && m.cell == probe.cell;
                        }))
                        continue;
                    auto [played, value] = test(probe, 0.);
                    if (value <= best || played.loss[1] >= original_loss || played.won < 0)
                        continue;
                    auto [slow, delayed] = test(probe, .25);
                    if (slow.loss[1] > late.loss[1] || slow.won < late.won || delayed <= base)
                        continue;
                    value = nominal + .5 * (value - nominal + std::min(value - nominal, delayed - base));
                    if (value > best) {
                        best = value;
                        residual = played.loss[1];
                        chosen = cr::play(probe.slot, probe.cell[0], probe.cell[1]);
                    }
                }
            }
        }
    }
    // The second action is conditional. It can intercept during the
    // command delay, but a new attack must wait for a fresh observation
    // after delivery. The actual slot, budget and mask are checked anew.
    if (contact && residual >= 300. && elixir >= 2. && Clock::now() < deadline) {
        auto shortlist = continuations.candidates();
        const auto single = best;
        for (auto first : shortlist)
            for (auto next : shortlist) {
                if (Clock::now() >= deadline)
                    return chosen;
                const auto& a = *first.order;
                const auto& b = *next.order;
                if (a.slot == b.slot || a.forward())
                    continue;
                if (!b.spell() && a.card->kind == Kind::building && a.p.gap2(b.p) < 4.)
                    continue;
                const double cost = a.cost + b.cost;
                const double ready = .25 * std::ceil(4. * (cost - elixir) / std::max(.01, refill));
                const bool urgent = first.loss >= 300. && !b.forward();
                const double delay = std::max(urgent ? .25 : 1.25, ready);
                if (delay > 2.75 || delay >= idle.end)
                    continue;
                auto line = f;
                a.commit(line);
                b.add(line, delay);
                Cast cast = b.spell() ? Cast{b.card, b.p, delay} : Cast{};
                auto result = project(line, o, horizon, cast);
                if (result.won < 0 || (b.forward() && result.loss[1] > first.loss + 50.))
                    continue;
                double value = contest(o, m, line, horizon, cast, result) - budget(cost);
                // A late follow-up might have to respond to another lane.
                value -= 100. * delay + .2 * std::clamp(single - first.value, 0., 1800.);
                if (value <= best)
                    continue;
                // Re-evaluate promising continuations one reaction later. A
                // single missed stun or pull can reverse an apparent saving.
                auto slow = f;
                a.commit(slow);
                b.add(slow, delay + .5);
                if (b.spell())
                    cast.start += .5;
                auto late = project(slow, o, horizon, cast);
                value += .5 * std::min(0., utility(late, m.enemy_elixir) - utility(result, m.enemy_elixir));
                if (delay < 1.25 && result.loss[1] + 200. > first.loss && result.won <= 0)
                    continue;
                if (value > best) {
                    best = value;
                    chosen = cr::play(a.slot, a.cell[0], a.cell[1]);
                }
            }
    }
    if (later > best || (std::get_if<cr::Play>(&chosen) &&
                         bank_for_answer(o, f, idle, best, m.enemy_elixir, budget, deadline)))
        return cr::wait();
    return chosen;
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
    if (sent.kind != "play_card" || !sent.hand_slot || !sent.card_id || !sent.target_grid ||
        sent.owner != o.owner || sent.expected_execution_tick <= o.tick || sent.requested_tick >= o.tick)
        return cr::wait();
    const auto* c = find(*sent.card_id);
    if (!c || c->id == Mirror.id || c->id == ElixirCollector.id)
        return cr::wait();
    const auto& cell = *sent.target_grid;
    const double start = (sent.requested_tick - o.tick) * .05;
    const double delay = .25 * std::ceil((sent.expected_execution_tick - o.tick) / 5.);
    if (start < -1. || delay > 1.25)
        return cr::wait();
    auto f = observe(o, history);
    if (f.size() > 28 || !std::ranges::any_of(f, [](const Piece& a) {
            return !a.own && !a.building && a.p.y <= 18.5 && a.damage > 0.;
        }))
        return cr::wait();
    const Order lead{*sent.hand_slot, cell, c, &c->stats, sent.effective_cost.value_or(c->base_cost),
                     {cell[0] + .5, o.own_row(cell[1]) + .5}};
    lead.commit(f, start);
    constexpr int horizon = 35;
    const auto idle = project(f, o, horizon);
    if (idle.won > 0 || (idle.loss[1] < 300. && !idle.destroyed[1]))
        return cr::wait();
    const double baseline = utility(idle, enemy);
    double best = baseline, later = baseline;
    cr::Action chosen = cr::wait();
    for (const auto& move : orders(o, f)) {
        if (move.slot == lead.slot || move.forward() || move.card->id == Mirror.id ||
            (!move.spell() && lead.card->kind == Kind::building && lead.p.gap2(move.p) < 4.))
            continue;
        if (Clock::now() >= deadline)
            return cr::wait();
        auto outcome = [&](double when) {
            auto line = f;
            move.add(line, when);
            return project(line, o, horizon, move.spell() ? Cast{move.card, move.p, when} : Cast{});
        };
        const auto now = outcome(0.);
        const double cost = 235. * move.cost;
        later = std::max(later, utility(outcome(delay), enemy) - cost);
        if (now.won < 0 || (now.loss[1] + 200. > idle.loss[1] && now.destroyed[1] >= idle.destroyed[1]))
            continue;
        double gain = utility(now, enemy) - cost;
        if (gain > best) {
            best = gain;
            chosen = cr::play(move.slot, move.cell[0], move.cell[1]);
        }
    }
    return best > later + 150. ? chosen : cr::wait();
}
} // namespace contact
