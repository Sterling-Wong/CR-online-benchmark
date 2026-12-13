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
