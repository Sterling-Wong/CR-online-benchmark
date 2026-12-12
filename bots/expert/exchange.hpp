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
};

// A response is a hypothesis, never added to the observed card history.
// Prefer a known affordable pull against building seekers. Otherwise use
// the best available attacker or a generic guard while cards remain unseen.
template <class Memory> const Card* response_to(const Memory& m, bool air, bool rush) {
    const Card* best = nullptr;
    double score = 0.;
    for (auto [id, last] : m.last_seen) {
        const auto* c = find(id);
        if (!c || m.enemy_plays - last < 4 || c->base_cost > m.enemy_elixir + .6 || c->kind == Kind::spell ||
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
    if (!best && m.last_seen.size() < 8 && m.enemy_elixir >= 3.)
        return air ? &Minions : &Knight;
    return best;
}

template <class Memory> const Card* reply(const Memory& m, const Order& move) {
    return response_to(m, move.stats->flying.value_or(false), move.stats->buildings_only.value_or(false));
}

// Read the lane of the current push before considering another card. The
// defender reacts to the wave itself, even when we decide to hold the spell.
struct Push {
    const Piece* lead = nullptr;
    double mass = 0., merit = 0.;
    void consider(const Piece& a) {
        if (!a.own || a.tower || a.building || a.p.y < 12. || a.hp < 130.)
            return;
        mass += a.hp;
        double v =
            std::min(2600., a.hp) + std::clamp(a.p.y - 13., 0., 10.) * 85. + (a.structures ? 700. : 0.);
        if (v > merit) {
            merit = v;
            lead = &a;
        }
    }
};

inline Point intercept(const Piece& guard, const Field& f, double time) {
    // Continue observed motion only until a plausible contact, then
    // interpolate with slower travel to account for uncertain target locks.
    double stop = time;
    for (auto& a : f) {
        if (!guard.accepts(a, 0.))
            continue;
        const double r = guard.reach(a);
        for (double t = 0.; t < stop; t += .25) {
            if (guard.after(t).gap2(a.after(t)) <= r * r) {
                stop = t;
                break;
            }
        }
    }
    return guard.after(.25 * time + .5 * stop);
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
            if (expert::damage(id, *s) <= 0. || id == Lightning.id)
                continue;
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
                            double delay = 1.25;
                            if (id == Fireball.id || id == Rocket.id || id == Snowball.id || id == Arrows.id)
                                delay = 1. + std::sqrt(b.p.gap2({9., 3.})) / (id == Fireball.id ? 12.
                                                                              : id == Rocket.id ? 7.
                                                                                                : 16.);
                            auto q = intercept(b, f, delay);
                            offer(q);
                            for (const auto& t : f)
                                if (t.tower && !t.own && q.gap2(t.p) < 36.) {
                                    offer({(b.p.x + t.p.x) * .5, (b.p.y + t.p.y) * .5});
                                    offer({(q.x + t.p.x) * .5, (q.y + t.p.y) * .5});
                                }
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

// Use tower HP as the exchange unit. Uncommitted elixir buys a future
// defense, so measure surviving troops after the same horizon as waiting.
inline double utility(const Result& r, double enemy_budget) {
    if (r.won)
        return r.won * (30000. - 400. * r.end);
    // Damage on the weakest surviving tower closes the next crown race.
    // Once it falls, count the crown independently of earlier damage.
    const auto progress = [&](int side) {
        return std::min(2200., r.low[side]) - std::min(2200., r.nearest[side]);
    };
    double focus = .48 * (progress(0) - progress(1));
    double crowns = 1800. * (r.destroyed[0] - r.destroyed[1]);
    // Later predictions assume no further plays and are less reliable.
    double confidence = std::clamp(1. - enemy_budget * .065, .42, 1.);
    return focus + crowns + r.early[0] + confidence * (r.loss[0] - r.early[0]) - r.early[1] -
           .78 * (r.loss[1] - r.early[1]) + 175. * (r.survivors[1] - r.survivors[0]) +
           60. * (r.pressure[1] - r.pressure[0]);
}

// Score the same visible attack with no extra defender and with one
// affordable intervention. Both playing and waiting face both branches.
template <class Memory>
std::optional<cr::Action> counterpush(const cr::Observation& o, const Field& f, const Memory& m,
                                      const Push& wave, std::chrono::steady_clock::time_point deadline) {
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
    const auto& lead = *wave.lead;
    const auto* guard = response_to(m, lead.air, lead.structures);
    const double refill = o.elixir_multiplier.value_or(1.) / 2.8;
    const double reserve = std::min(3.5, m.enemy_elixir) - 1.5 * refill;
    const auto value = [&](const Result& r) {
        return r.won ? r.won * (16000. - 700. * r.end) : utility(r, m.enemy_elixir);
    };
    Field contested = f;
    auto defended = idle;
    if (guard) {
        const bool pull = guard->kind == Kind::building;
        const double x = lead.p.x < 9 ? 3.5 : 14.5;
        Point q{pull ? (x < 9 ? 7.5 : 10.5) : x, pull ? 21.5 : std::clamp(lead.p.y + 1.5, 20.5, 24.)};
        deploy(contested, *guard, guard->stats, q, guard->base_cost, false, .5);
        defended = project(contested, o, horizon);
    }
    const auto joint = [&](const Result& free, const Result& blocked) {
        const double open = value(free);
        if (!guard)
            return open;
        return open + .75 * std::min(0., value(blocked) + 190. * guard->base_cost - open);
    };
    const double pass = joint(idle, defended);
    double best = 0.;
    std::optional<cr::Action> chosen;
    std::stable_sort(choices.begin(), choices.end(), [](const Order& a, const Order& b) {
        return a.spell() != b.spell() ? a.spell() : a.cost < b.cost;
    });
    for (const auto& move : choices) {
        if (std::chrono::steady_clock::now() >= deadline)
            break;
        auto line = f;
        move.add(line);
        Cast cast = move.spell() ? Cast{move.card, move.p} : Cast{};
        const auto played = project(line, o, horizon, cast);
        auto stopped = played;
        if (guard) {
            auto covered = contested;
            move.add(covered);
            stopped = project(covered, o, horizon, cast);
        }
        double gain = joint(played, stopped) - pass;
        // A second lane can draw its own pull instead of reinforcing the
        // occupied one. Do not credit the whole undefended flank.
        if (move.forward() && (move.p.x < 9) != (lead.p.x < 9) && gain > 0.) {
            if (const auto* alt = reply(m, move)) {
                bool pull = alt->kind == Kind::building;
                Point q{move.p.x < 9 ? (pull ? 7.5 : 3.5) : (pull ? 10.5 : 14.5), pull ? 21.5 : 20.5};
                deploy(line, *alt, alt->stats, q, alt->base_cost, false, .75);
                double defended_gain = value(project(line, o, horizon)) + 190. * alt->base_cost - pass;
                gain += .65 * std::min(0., defended_gain - gain);
            }
        }
        gain -= 235. * move.cost + 165. * std::max(0., reserve - elixir + move.cost);
        if (gain > best) {
            best = gain;
            chosen = cr::play(move.slot, move.cell[0], move.cell[1]);
        }
    }
    // Retain funds while a visible attacker is about to draw a response.
    // There is little reason to wait if elixir is about to overflow.
    if (!chosen && elixir + 1.75 * refill < 10. && lead.p.y >= 15. &&
        (idle.loss[0] >= 500. || lead.structures) && lead.hp >= 450.)
        return cr::wait();
    return chosen;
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

template <class Memory>
std::optional<cr::Action> respond(const cr::Observation& o, const History& history, const Memory& m) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(6);
    const auto elixir = o.effective_elixir.value_or(0.);
    if (elixir < 1. || o.entities.empty())
        return std::nullopt;
    const auto f = observe(o, history);
    if (f.size() > 32)
        return std::nullopt;
    Push wave;
    bool contact = false, support = false, incoming = false;
    for (auto& b : f) {
        if (b.tower)
            continue;
        if (b.own) {
            wave.consider(b);
            support |= b.p.y >= 15. && b.hp > 450;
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
        if (wave.lead && (support || wave.mass >= 1000. || wave.lead->structures) && o.tick % 10 == 0)
            return counterpush(o, f, m, wave, deadline);
        return std::nullopt;
    }
    // A rolling spell against a fresh swarm has value beyond the visible
    // bodies (e.g. more Graveyard spawns). Keep the dedicated spell model
    // for hands with no alternative troop or structure to compare.
    bool bodies = false;
    for (int i = 0; i < cr::hand_size; ++i) {
        auto& p = o.placements[i];
        if (!p || !o.hand_slots[i] || p->effective_cost.value_or(0.) > elixir)
            continue;
        auto* c = find(p->effective_card_id.value_or(p->visible_card_id.value_or(0)));
        if (c && c->kind != Kind::spell)
            bodies = true;
    }
    if (!bodies)
        return std::nullopt;
    constexpr int horizon = 40;
    const auto idle = project(f, o, horizon);
    double best = utility(idle, m.enemy_elixir);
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
    double residual = idle.loss[1];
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
        double value = utility(played, m.enemy_elixir);
        if (move.forward() && (played.loss[0] > idle.loss[0] || far)) {
            if (auto guard = reply(m, move)) {
                bool building = guard->kind == Kind::building;
                Point q{move.p.x < 9 ? (building ? 7.5 : 4.5) : (building ? 10.5 : 13.5),
                        building ? 21.5 : 20.5};
                deploy(line, *guard, guard->stats, q, guard->base_cost, false, 1.5);
                auto stopped = project(line, o, horizon);
                const double answer = utility(stopped, m.enemy_elixir) + guard->base_cost * 200.;
                value += .65 * std::min(0., answer - value);
            }
        }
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
                later = std::max(later, utility(after, m.enemy_elixir) - budget(move.cost) + 65.);
        }
        continuations.offer(move, value, played.loss[1]);
        if (value > best) {
            residual = played.loss[1];
            best = value;
            chosen = cr::play(move.slot, move.cell[0], move.cell[1]);
        }
    }
    // Replan after the queue clears. The second action is a conditional
    // forecast only. Its actual slot, budget and mask will be checked anew.
    if (contact && residual >= 300. && elixir >= 2. && Clock::now() < deadline) {
        auto shortlist = continuations.candidates();
        const auto single = best;
        for (auto first : shortlist)
            for (auto next : shortlist) {
                if (Clock::now() >= deadline)
                    return chosen;
                const auto& a = *first.order;
                const auto& b = *next.order;
                if (a.slot == b.slot || (a.spell() && b.spell()) || a.forward())
                    continue;
                if (!b.spell() && a.card->kind == Kind::building && a.p.gap2(b.p) < 4.)
                    continue;
                const double cost = a.cost + b.cost;
                const double delay =
                    std::max(1.25, std::ceil(4. * (cost - elixir) / std::max(.01, refill)) * .25);
                if (delay > 2.75 || delay >= idle.end)
                    continue;
                auto line = f;
                a.add(line);
                b.add(line, delay);
                Cast cast = a.spell() ? Cast{a.card, a.p} : b.spell() ? Cast{b.card, b.p, delay} : Cast{};
                auto result = project(line, o, horizon, cast);
                if (result.won < 0 || (b.forward() && result.loss[1] > first.loss + 50.))
                    continue;
                double value = utility(result, m.enemy_elixir) - budget(cost);
                if (b.forward() && result.loss[0] > idle.loss[0]) {
                    if (auto guard = reply(m, b)) {
                        const bool pull = guard->kind == Kind::building;
                        Point q{b.p.x < 9 ? (pull ? 7.5 : 4.5) : (pull ? 10.5 : 13.5), pull ? 21.5 : 20.5};
                        deploy(line, *guard, guard->stats, q, guard->base_cost, false, delay + .75);
                        auto response = project(line, o, horizon, cast);
                        value += .75 * std::min(0., utility(response, m.enemy_elixir) +
                                                        guard->base_cost * 195. - budget(cost) - value);
                    }
                }
                // A late follow-up might have to respond to another lane.
                value -= 100. * delay + .2 * std::clamp(single - first.value, 0., 1800.);
                if (value <= best)
                    continue;
                // Re-evaluate promising continuations one reaction later. A
                // single missed stun or pull can reverse an apparent saving.
                auto slow = f;
                a.add(slow);
                b.add(slow, delay + .5);
                if (b.spell())
                    cast.start += .5;
                auto late = project(slow, o, horizon, cast);
                value += .5 * std::min(0., utility(late, m.enemy_elixir) - utility(result, m.enemy_elixir));
                if (value > best) {
                    best = value;
                    chosen = cr::play(a.slot, a.cell[0], a.cell[1]);
                }
            }
    }
    return later > best ? cr::wait() : chosen;
}
} // namespace contact
