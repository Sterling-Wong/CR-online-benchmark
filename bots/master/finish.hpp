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

inline std::optional<cr::Action> choose(const Board& board, const Ledger& ledger,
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
}  // namespace s1::finish
