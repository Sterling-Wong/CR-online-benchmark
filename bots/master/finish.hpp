#pragma once
#include "contact.hpp"
#include "tactics.hpp"
#include "timeline.hpp"

namespace s1::finish {
// Search only the public hand and a verified four-card rotation. Replan
// after each observation so a defensive deployment also advances the draw.
struct Turn {
    std::array<const Card*, 4> hand{}, queue{};
    double bank = 0., ready = 0.;
    int plays = 0, spells = 0, damage = 0;
    double arrival = 0.;
};

inline double arrival(const Card& card, Position target) {
    const auto id = card.id;
    const double distance = std::sqrt(distance_squared(target, {9., 3.}));
    if (id == Fireball.id) return 1.05 + distance / 12.;
    if (id == Rocket.id) return 1.05 + distance / 7.;
    if (id == Snowball.id) return 1.05 + distance / 16.;
    if (id == Arrows.id) return 1.55 + distance / 22.;
    if (id == Zap.id) return 1.25;
    if (id == Log.id && target.y < 27.) return 4.;
    if (id == Earthquake.id) return 4.;
    if (id == Poison.id) return 9.5;
    if (id == Tornado.id) return 1.75;
    // A future Lightning can be redirected to three higher-HP bodies.
    return 100.;
}

// An affordable, cycled spell establishes a competing deadline. A
// direct hit can end overtime even when the board is currently clear.
inline double opposing_finish(const cr::Observation& obs, const Ledger& ledger) {
    const plans::Timeline clock{obs.elapsed_ms.value_or(obs.tick * 50) * .001};
    double earliest = 100.;
    for (const auto& t : obs.towers) {
        if (t.owner != obs.owner || !t.position || !t.active.value_or(false) ||
            t.hitpoints.value_or(0) <= 0 || *t.hitpoints > Rocket.ranked_crown_damage)
            continue;
        const auto p = position(obs,*t.position);
        for (const auto& [id, last] : ledger.seen) {
            const auto* c = find(id);
            if (!c || ledger.plays - last < 4 || c->ranked_crown_damage < *t.hitpoints)
                continue;
            const double delay = clock.ready(c->base_cost - ledger.upper);
            earliest = std::min(earliest, delay + arrival(*c, {p.x, 32. - p.y}));
        }
    }
    return earliest;
}

inline std::optional<cr::Action> lethal(const Board& board, const Ledger& ledger,
                                        const std::vector<Candidate>& actions, const contact::History& history) {
    const auto& obs = board.obs;
    const auto& player = obs.own_player();
    if (player.hand.size() != 4 || !obs.remaining_ms)
        return std::nullopt;
    // In double elixir a two-spell sequence can force overtime.
    // At equal crowns only race the final cycle, retaining earlier
    // opportunities to defend and damage the same tower.
    if (obs.phase != "overtime") {
        const auto other = std::ranges::find(obs.players,1-obs.owner,&cr::Player::owner);
        if (obs.phase != "normal" || other == obs.players.end() ||
            player.crowns > other->crowns ||
            *obs.remaining_ms > (player.crowns == other->crowns ? 20000 : 45000))
            return std::nullopt;
    }
    const cr::Tower* target = nullptr;
    for (const auto& tower : obs.towers)
        if (tower.owner != obs.owner && tower.active.value_or(false) && tower.position &&
            tower.hitpoints.value_or(0) > 0 && (!target || tower.hitpoints < target->hitpoints))
            target = &tower;
    if (!target || *target->hitpoints > 2 * Rocket.ranked_crown_damage)
        return std::nullopt;
    const auto point = position(obs, *target->position);
    Turn start;
    start.bank = obs.effective_elixir.value_or(0.);
    bool cycle = player.next_card && *player.next_card == ledger.recent.front();
    std::set<cr::Id> ids;
    for (int i = 0; i < 4; ++i) {
        start.hand[i] = find(player.hand[i]);
        start.queue[i] = find(ledger.recent[i]);
        if (!start.hand[i] || player.hand[i] == Mirror.id)
            return std::nullopt;
        cycle &= start.queue[i] && ledger.recent[i] != Mirror.id;
        ids.insert(player.hand[i]);
        ids.insert(ledger.recent[i]);
    }
    cycle &= ids.size() == 8;
    auto reaches = [&](const Card* c) {
        return c && c->ranked_crown_damage > 0 && arrival(*c, point) < 20. &&
               3 * c->ranked_crown_damage >= *target->hitpoints;
    };
    if (!std::ranges::any_of(start.hand, reaches) && !(cycle && std::ranges::any_of(start.queue, reaches)))
        return std::nullopt;
    const auto field = contact::observe(obs, history);
    if (field.size() > 32 || std::ranges::any_of(field.committed, [](const auto& c) { return c.own; }))
        return std::nullopt;
    const auto idle = contact::project(field, obs, 40);
    if (idle.won > 0 || idle.loss[1] >= 300. || idle.destroyed[1])
        return std::nullopt;

    const double triple = std::max(0., 240. - obs.elapsed_ms.value_or(180000) * .001);
    double best = std::min({18., *obs.remaining_ms * .001 - .05, opposing_finish(obs, ledger) - .05});
    std::optional<cr::Action> first;
    // On equal schedules, prefer opening with damage rather than
    // exposing a cheap defender while banking for a spell.
    bool starts_spell = false;
    auto search = [&](auto&& self, const Turn& state, cr::Action root, bool opener) -> void {
        for (int i = 0; i < 4; ++i) {
            auto* card = state.hand[i];
            if (!card)
                continue;
            const double duration = arrival(*card, point);
            const bool cast = duration < 20.;
            if (!cast && (!cycle || state.plays - state.spells == 4 || card->kind == Kind::spell))
                continue;
            const double missing = std::max(0., card->base_cost - state.bank);
            const double slow = std::min(missing * 1.4, std::max(0., triple - state.ready));
            const double delay = slow + std::max(0., missing * 2.8 - 2. * slow) / 3.;
            const double time = state.ready + .25 * std::ceil(delay * 4. - 1e-8);
            if (time + (cast ? duration : 2.5) > best)
                continue;
            auto play = root;
            if (!state.plays) {
                opener = cast;
                if (time > 0.) {
                    if (!cast || time > 4.)
                        continue;
                    play = cr::wait();
                } else {
                    const auto chosen = std::ranges::find_if(actions, [&](const auto& a) {
                        if (!a.card || a.card->id != card->id || a.cost != card->base_cost)
                            return false;
                        if (!cast)
                            return true;
                        return spell_hits(*card, a.point, point, a.stats->spell_radius.value_or(2000) * .001, .9);
                    });
                    if (chosen == actions.end())
                        continue;
                    play = chosen->action;
                }
            }
            Turn next = state;
            ++next.plays;
            if (cast) {
                ++next.spells;
                next.damage += card->ranked_crown_damage;
                next.arrival = std::max(next.arrival, time + duration);
                if (next.damage >= *target->hitpoints) {
                    if (next.arrival < best || (next.arrival == best && opener && !starts_spell)) {
                        best = next.arrival;
                        first = play;
                        starts_spell = opener;
                    }
                    continue;
                }
                if (next.spells == 3)
                    continue;
            }
            if (next.plays >= 6)
                continue;
            next.hand[i] = cycle ? next.queue[0] : nullptr;
            std::rotate(next.queue.begin(), next.queue.begin() + 1, next.queue.end());
            next.queue.back() = card;
            next.ready = time + 1.25;
            auto gain = [&](double a, double b) {
                return (3. * (b - a) - std::max(0., std::min(b, triple) - a)) / 2.8;
            };
            next.bank = std::min(10., std::min(10., state.bank + gain(state.ready, time)) -
                                       card->base_cost + gain(time, next.ready));
            self(self, next, play, opener);
        }
    };
    search(search, start, cr::wait(), false);
    return first;
}
// At the end of overtime, a spell sequence can win by tower health
// even when the opposing tower is too healthy for a lethal sequence.
inline std::optional<cr::Action> tiebreak(const Board& board, const Ledger& ledger,
                                          const std::vector<Candidate>& actions,
                                          const contact::History& history) {
    const auto& obs = board.obs;
    const double left = .001 * obs.remaining_ms.value_or(120000);
    if (obs.phase != "overtime" || left > 34. || left < 1.25 ||
        obs.own_player().hand.size() != 4)
        return std::nullopt;

    auto weakest = [&](int owner) {
        const cr::Tower* result = nullptr;
        for (const auto& t : obs.towers)
            if (t.owner == owner && t.position && t.active.value_or(false) &&
                t.hitpoints.value_or(0) > 0 && (!result || t.hitpoints < result->hitpoints))
                result = &t;
        return result;
    };
    const auto* own = weakest(obs.owner);
    const auto* enemy = weakest(1-obs.owner);
    if (!own || !enemy)
        return std::nullopt;
    const auto target = position(obs,*enemy->position);
    const auto home = position(obs,*own->position);
    const Position opponent_target{home.x,32.-home.y};
    const plans::Race race(obs,ledger);
    const auto opposing = plans::Rotation::theirs(race);
    int reply = 0;
    for (const auto& [id, last] : ledger.seen) {
        const auto* c = find(id);
        if (c && last > 0 && c->ranked_crown_damage > reply &&
            opposing.ready(c) + arrival(*c,opponent_target) + .05 < left)
            reply = c->ranked_crown_damage;
    }
    if (*own->hitpoints <= reply || *enemy->hitpoints + reply < *own->hitpoints)
        return std::nullopt;
    const double reserve = std::clamp(ledger.estimate(),3.,4.);
    auto start = plans::Rotation::ours(race);
    const bool cycle = std::ranges::all_of(start.queue,[](const auto& e) { return e.card; });
    auto filler = [&](const plans::Rotation::Entry& e) {
        return cycle && e.card && e.card->kind == Kind::troop && !plans::runner(*e.card) && e.cost <= 3.;
    };
    auto usable = [&](const Candidate& a) {
        const auto* play = std::get_if<cr::Play>(&a.action);
        if (!play || !a.card || !a.stats || race.bank < a.cost + reserve)
            return false;
        const auto& h = start.hand[play->slot];
        if (!h.card || h.card->id != a.card->id || h.cost != a.cost)
            return false;
        if (a.card->ranked_crown_damage <= 0)
            return a.point.y < 12.5 && filler(h);
        return arrival(*a.card,target) + .05 < left &&
               spell_hits(*a.card,a.point,target,a.stats->spell_radius.value_or(2000)*.001,.9);
    };
    if (!std::ranges::any_of(actions,usable))
        return std::nullopt;
    const auto field = contact::observe(obs,history);
    if (field.size() > 24 || std::ranges::any_of(field.committed, [](const auto& c) { return c.own; }))
        return std::nullopt;
    const auto idle = contact::project(field,obs,40);
    // A projected win on tower health still leaves time for a known reply.
    if (idle.destroyed[0] || idle.loss[1] > 120. || idle.destroyed[1] || idle.exposed > 0.)
        return std::nullopt;
    const double need = *enemy->hitpoints - idle.nearest[1] + reply + 1.;
    if (need <= 0. || idle.nearest[1] <= reply)
        return std::nullopt;

    std::optional<cr::Action> best;
    double best_cost = 1e6, best_time = left - .05;
    int nodes = 0;
    // An identified four-card rotation can return a committed spell.
    // A filler changes only the draw and the bank in this comparison.
    auto seek = [&](auto&& self, plans::Rotation r, int damage, double paid,
                    double impact, int casts, int depth, const cr::Action& initial) -> void {
        if (damage >= need) {
            if (paid < best_cost || (paid == best_cost && impact < best_time)) {
                best = initial;
                best_cost = paid;
                best_time = impact;
            }
            return;
        }
        if (++nodes > 192 || depth >= 12 || casts >= 3 || paid >= best_cost)
            return;

        int cheapest = -1;
        for (int slot = 0; slot < cr::hand_size; ++slot)
            if (filler(r.hand[slot]) && (cheapest < 0 || r.hand[slot].cost < r.hand[cheapest].cost))
                cheapest = slot;
        for (int slot = 0; slot < cr::hand_size; ++slot) {
            const auto& e = r.hand[slot];
            if (!e.card)
                continue;
            const bool spell = e.card->ranked_crown_damage > 0;
            if (!spell && slot != cheapest)
                continue;
            const double wait = plans::Timeline{r.clock.elapsed+r.now}.ready(e.cost+reserve-r.bank);
            const double issue = r.now + wait;
            const double hit = spell ? std::max(impact,issue+arrival(*e.card,target)) : impact;
            if (issue + .05 >= left || hit >= left-.05)
                continue;
            auto next = r;
            next.wait_until(issue);
            next.play(slot);
            self(self,next,damage+(spell ? e.card->ranked_crown_damage : 0),paid+e.cost,
                 hit,casts+spell,depth+1,initial);
        }
    };
    std::array<bool,cr::hand_size> tried{};
    for (const auto& a : actions) {
        if (!usable(a))
            continue;
        const int slot = std::get<cr::Play>(a.action).slot;
        if (tried[slot])
            continue;
        tried[slot] = true;
        auto next = start;
        next.play(slot);
        const int damage = a.card->ranked_crown_damage;
        seek(seek,next,damage,a.cost,damage ? arrival(*a.card,target) : 0.,damage > 0,1,a.action);
    }
    return best;
}

inline std::optional<cr::Action> choose(const Board& board, const Ledger& ledger,
                                        const std::vector<Candidate>& actions,
                                        const contact::History& history) {
    if (auto route = lethal(board,ledger,actions,history))
        return route;
    return tiebreak(board,ledger,actions,history);
}
}  // namespace s1::finish
