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

    // Expensive bridge attacks can still land within the short
    // forecast. Test travel after deployment, before sampling cover.
    static bool can_reach(const Card& c, double issue) {
        if (c.base_cost <= 5) return true;
        const auto& s = c.stats;
        const double speed = .02 * s.move_speed.value_or(0);
        const double gap = 11. - 1. - contact::radius(s.unit) - .001*s.range.value_or(0);
        return speed > 0. && issue + 2. + std::max(0.,gap)/speed <= 9.6;
    }

    Race(const cr::Observation& o, const s1::Ledger& m) : obs(o), ledger(m),
        clock{.001 * o.elapsed_ms.value_or(o.tick * 50)}, bank(o.effective_elixir.value_or(0.)),
        preview(find(o.own_player().next_card.value_or(0))) {
        for (auto [id, at] : m.seen) {
            const auto* c = find(id);
            if (!c || !runner(*c) || m.plays - at < 4)
                continue;
            double time = clock.ready(c->base_cost - m.upper);
            if (!can_reach(*c,time))
                continue;
            if (!threat || time < their_order || (time == their_order && c->base_cost > threat->base_cost)) {
                threat = c;
                their_order = time;
            }
        }
        // When their building seeker is unavailable, an affordable
        // fast melee unit can still break through the opposite bridge.
        // Its actual damage and distraction are decided on the board.
        if (threat && their_order <= 2.5) return;
        // A cycled siege building can lock onto a tower from the
        // opponent's bank. It has no walking speed, so test its
        // deployment and actual line of fire in the counter branch.
        for (const auto& [id,last] : m.seen) {
            if (!s1::siege(id) || m.plays-last < 4) continue;
            const auto* c = find(id);
            const double issue = clock.ready(c->base_cost-m.upper);
            if (issue <= 1.5) {
                threat = c;
                their_order = issue;
                return;
            }
        }
        double best = 0.;
        for (const auto& [id,last] : m.seen) {
            const auto* c = find(id);
            if (!c || c->kind != Kind::troop || runner(*c) || m.plays-last < 4)
                continue;
            const auto& s = c->stats;
            const double issue = clock.ready(c->base_cost-m.upper);
            const bool charge = id == Prince.id || id == DarkPrince.id;
            if (issue > 1.5 || s.range.value_or(0) > 2000 ||
                (!charge && s.move_speed.value_or(0) < 90) || s.ranked_hitpoints.value_or(0) < 1200)
                continue;
            const double rate = s1::hit_rate(s) * s.count.value_or(1);
            const double danger = (rate + (charge ? 250. : 0.)) / (1. + issue);
            if (rate < 225. || danger <= best) continue;
            best = danger;
            threat = c;
            their_order = issue;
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

// The oldest of the last four cards will be drawn first. An unobserved
// slot can accelerate a return, but cannot be used as an identified card.
struct Rotation {
    struct Entry {
        const Card* card = nullptr;
        double cost = 0.;
    };
    std::array<Entry, 4> hand{}, queue{};
    double bank;
    Timeline clock;
    double now = 0.;

    static Entry entry(const Card* c) {
        return {c, c ? double(c->base_cost) : 2.};
    }

    static Rotation ours(const Race& race) {
        Rotation r{{}, {}, race.bank, race.clock};
        const auto& p = race.obs.own_player();
        if (p.hand.size() != 4)
            return r;
        std::set<cr::Id> known;
        for (int i = 0; i < 4; ++i) {
            r.hand[i] = entry(find(p.hand[i]));
            if (const auto& slot = race.obs.placements[i]; slot && slot->effective_cost)
                r.hand[i].cost = *slot->effective_cost;
            r.queue[i] = entry(find(race.ledger.recent[i]));
            known.insert(p.hand[i]);
            known.insert(race.ledger.recent[i]);
        }
        const bool complete = known.size() == 8 && !known.contains(0) && !known.contains(Mirror.id) &&
                              race.preview && r.queue[0].card == race.preview;
        if (!complete) {
            r.queue = {};
            r.queue[0] = entry(race.preview);
        }
        return r;
    }

    static Rotation theirs(const Race& race) {
        Rotation r{{}, {}, race.ledger.upper, race.clock};
        int count = 0;
        for (auto& e : r.hand)
            e = entry(nullptr);
        for (auto& e : r.queue)
            e = entry(nullptr);
        for (auto [id, last] : race.ledger.seen) {
            const int ago = race.ledger.plays - last;
            const auto* c = find(id);
            if (!c || ago < 0 || id == Mirror.id)
                continue;
            if (ago < 4)
                r.queue[3 - ago] = entry(c);
            else if (count < 4)
                r.hand[count++] = entry(c);
        }
        return r;
    }

    bool contains(const Card* c) const {
        return c && std::ranges::find(hand, c, &Entry::card) != hand.end();
    }

    void wait_until(double time) {
        if (time <= now)
            return;
        bank = std::min(10., bank + clock.earn(time) - clock.earn(now));
        now = time;
    }

    void play(int slot) {
        const auto used = hand[slot];
        const double issue = now + Timeline{clock.elapsed + now}.ready(used.cost - bank);
        const double liquid = std::min(10., bank + clock.earn(issue) - clock.earn(now));
        now = issue + 1.25;
        bank = std::min(10., liquid - used.cost + clock.earn(now) - clock.earn(issue));
        hand[slot] = queue.front();
        std::rotate(queue.begin(), queue.begin()+1, queue.end());
        queue.back() = used;
    }

    // Estimate time to access. Fillers have no assumed combat value.
    double ready(const Card* target) const {
        if (!target)
            return 100.;
        Rotation r = *this;
        for (int draws = 0; draws <= 4; ++draws) {
            int cheap = -1;
            for (int i = 0; i < 4; ++i) {
                const auto& a = r.hand[i];
                if (a.card && a.card->id == target->id)
                    return r.now + Timeline{r.clock.elapsed + r.now}.ready(a.cost - r.bank);
                if (a.cost > 0. && (cheap < 0 || a.cost < r.hand[cheap].cost))
                    cheap = i;
            }
            if (cheap < 0 || draws == 4 || r.now > 40.)
                return 100.;
            r.play(cheap);
        }
        return 100.;
    }
};
} // namespace plans
