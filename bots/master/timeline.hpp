#pragma once
#include "plans.hpp"

namespace plans {
using namespace cr::cards;
inline bool runner(const Card& c) {
    return s1::remote(c.id) || (c.stats.buildings_only.value_or(false) && c.id != IceGolemite.id);
}

// Price the next window from actual command cadence, hand rotation and
// the two future income changes. No hypothetical card is made playable.
struct Timeline {
    double elapsed;
    double earn(double seconds) const {
        auto extra = [&](double change) {
            return std::clamp(elapsed + seconds - change, 0., seconds);
        };
        return (seconds + extra(120.) + extra(240.)) / 2.8;
    }
    double ready(double deficit) const {
        if (deficit <= 0.)
            return 0.;
        double start = elapsed;
        for (int rate = 1; rate <= 3; ++rate) {
            double stop = rate * 120.;
            if (stop <= start)
                continue;
            double available = (stop - start) * rate / 2.8;
            if (available >= deficit)
                return .25 * std::ceil(4. * (start - elapsed + deficit * 2.8 / rate) - 1.e-7);
            deficit -= available;
            start = stop;
        }
        return 120.;
    }
};

struct Race {
    const cr::Observation& obs;
    const s1::Ledger& ledger;
    Timeline clock;
    double bank;
    const Card* threat = nullptr;
    double their_order = 100.;
    const Card* preview = nullptr;

    Race(const cr::Observation& o, const s1::Ledger& m) : obs(o), ledger(m),
        clock{.001 * o.elapsed_ms.value_or(o.tick * 50)}, bank(o.effective_elixir.value_or(0.)),
        preview(find(o.own_player().next_card.value_or(0))) {
        for (auto [id, at] : m.seen) {
            const auto* c = find(id);
            if (!c || !runner(*c) || c->base_cost > 5 || m.plays - at < 4)
                continue;
            double time = clock.ready(c->base_cost - m.upper);
            if (!threat || time < their_order || (time == their_order && c->base_cost > threat->base_cost)) {
                threat = c;
                their_order = time;
            }
        }
    }

    // Earliest return of a known card. Unseen draws use a two-elixir
    // cycle estimate. A card in hand can be played at the next decision.
    double return_time(const Card& c, const Option& root) const {
        int draws = 0;
        if (root.card && root.card->id == c.id)
            draws = 5;
        else if (preview && preview->id == c.id)
            draws = 1;
        else if (std::ranges::find(obs.own_player().hand, c.id) == obs.own_player().hand.end()) {
            auto it = std::ranges::find(ledger.recent, c.id);
            if (it == ledger.recent.end() || !preview || ledger.recent[0] != preview->id)
                return 100.;
            draws = 1 + int(it - ledger.recent.begin());
        }
        const int fillers = std::max(0, draws - int(root.card != nullptr));
        double fee = root.cost + c.base_cost + 2. * fillers;
        return std::max(clock.ready(fee - bank), 1.25 * (fillers + int(root.card != nullptr)));
    }

    // An exchange may leave a defender approaching the bridge. Look
    // for a complement in the rotated hand, payable in time to join.
    // Only value a future attack after the immediate defense holds.
    double initiative(const contact::Result& r, const Option& root,
                      const Card* spent, double enemy_cost) const {
        if (r.won || r.destroyed[1] || r.loss[1] + r.exposed > 150. || r.end < 8.)
            return 0.;
        double best = 0.;
        for (int side : {0, 1}) {
            const auto& ours = r.waves[1][side];
            if (ours.front < 650. && ours.ranged < 120.)
                continue;
            const double launch = r.end + std::max(0., ours.approach - 1.);
            if (obs.remaining_ms.value_or(180000) * .001 < launch + 5.)
                continue;
            const double available = std::min(10., bank - root.cost + clock.earn(launch));
            const double foe = std::min(10., ledger.estimate() - enemy_cost + clock.earn(launch));
            const auto& opposite = r.waves[0][1-side];
            const double reserve = std::min(4., opposite.dps / 140. + opposite.front / 1500.);
            if (available < reserve)
                continue;
            double strength = std::min(ours.front / 1300., ours.ranged / 200.);
            auto partner = [&](const Card* c) {
                if (!c || (root.card && c->id == root.card->id) || (spent && c->id == spent->id) ||
                    c->base_cost + reserve > available)
                    return;
                const auto& s = c->stats;
                double join = 0.;
                if (s1::remote(c->id) && ours.front >= 900.)
                    join = std::min(1.5, ours.front / 1600.);
                else if (c->kind == Kind::troop) {
                    const double hp = s.ranked_hitpoints.value_or(0);
                    const double pace = s.move_speed.value_or(60) / 50.;
                    const double dps = s1::hit_rate(s) * std::min(3, s.count.value_or(1));
                    if (ours.ranged >= 120. && hp >= 900. && pace >= .9)
                        join = std::min(ours.ranged / 180., hp / 1600.);
                    if (ours.front >= 650. && (s.range.value_or(0) >= 3500 || runner(*c)))
                        join = std::max(join, std::min(ours.front / 1400., dps / 220.));
                }
                const double gap = std::max(0., foe - available + c->base_cost);
                strength = std::max(strength, join / (1. + .16 * gap));
            };
            for (auto id : obs.own_player().hand)
                partner(find(id));
            if (root.card)
                partner(preview);
            const double contest = 1. + .10 * foe + .002 * r.waves[0][side].dps;
            best = std::max(best, 520. * std::min(1.65, strength) /
                                 (contest * (1. + .13 * ours.approach)));
        }
        return best;
    }

    double progress(const Option& root, const contact::Result& r) const {
        const double low = r.nearest[0];
        const double left = obs.remaining_ms.value_or(180000) * .001;
        // A late crown is worth more than access to a future cycle.
        if (r.won || !low || left <= r.end)
            return 0.;
        double best = 0.;
        for (auto id : obs.own_player().deck) {
            const Card* c = find(id);
            if (!c || (!runner(*c) && !c->ranked_crown_damage))
                continue;
            const bool lethal = c->ranked_crown_damage >= low;
            const double ready = return_time(*c, root);
            const double arrival = ready + (lethal ? 3. : 6.);
            if (arrival > std::min(40., left))
                continue;
            double stake = lethal ? 1800. : runner(*c) ? 320. : std::min(270., double(c->ranked_crown_damage));
            if (root.card && root.card->id == c->id && r.loss[0] < 120.)
                stake *= .5;
            best = std::max(best, stake / (1. + .1 * ready));
        }
        return best;
    }
};
} // namespace plans
