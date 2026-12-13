// Resource timeline for hypothetical lines. Unknown slots remain empty.
// No card outside the public rotation is ever inserted in the real hand.
#pragma once
#include "exchange.hpp"
namespace strategy {
using namespace cr::cards;
using contact::Point;
struct Clock {
    double now;
    double credit(double seconds) const {
        const double t = now + seconds;
        return (seconds + std::max(0., t - 120.) - std::max(0., now - 120.)
                        + std::max(0., t - 240.) - std::max(0., now - 240.)) / 2.8;
    }
    double release(double debt) const {
        double t = now;
        for (double end : {120., 240., 360.}) {
            if (t >= end)
                continue;
            double rate = (end / 120.) / 2.8;
            if (debt <= rate * (end - t))
                return .25 * std::ceil(4. * (t - now + std::max(0., debt) / rate) - 1.e-8);
            debt -= rate * (end - t);
            t = end;
        }
        return 1000.;
    }
};

struct Tile {
    const Card* card = nullptr;
    const Stats* stats = nullptr;
    double cost = 0.;
    explicit operator bool() const { return card != nullptr; }
    static Tile basic(cr::Id id) {
        const Card* c = find(id);
        return !c || id == Mirror.id ? Tile{} : Tile{c, &c->stats, double(c->base_cost)};
    }
    bool direct() const {
        auto id = card->id;
        return id == Miner.id || id == GoblinDrill.id || id == Graveyard.id || id == GoblinBarrel.id;
    }
    bool spell() const { return card->kind == Kind::spell && !direct(); }
    bool runner() const {
        return direct() || (card->kind == Kind::troop && stats->buildings_only.value_or(false) &&
                            card->id != IceGolemite.id) || card->id == Assassin.id || card->id == Prince.id;
    }
    bool pull() const {
        return card->kind == Kind::building && card->id != GoblinDrill.id &&
               card->id != ElixirCollector.id && card->id != Xbow.id && card->id != Mortar.id;
    }
    double dps() const {
        return std::min(6, stats->count.value_or(1)) * stats->ranked_damage.value_or(0) * 1000. /
               std::max(400, stats->hit_speed_ms.value_or(1200));
    }
};

struct Pack {
    std::array<Tile, 4> hand{}, queue{};
    double initial = 0., debit = 0., last = -5.;
    // Integral of liquid elixir up to the last order. Two continuations
    // can end at the cap yet differ in how long a response is affordable.
    double bank_seconds = 0.;
    double integral(const Clock& c, double at) const {
        double from = std::max(0., last), area = bank_seconds;
        double full = c.release(10. + debit - initial);
        for (double cut : {120. - c.now, 240. - c.now, at}) {
            const double to = std::min(at, cut);
            if (to <= from)
                continue;
            const double bound = std::clamp(full, from, to);
            area += .5 * (funds(c, from) + funds(c, bound)) * (bound - from) + 10. * (to - bound);
            from = to;
        }
        return area;
    }
    double funds(const Clock& c, double at) const {
        return std::clamp(initial + c.credit(at) - debit, 0., 10.);
    }
    double ready(const Clock& c, double cost, double after) const {
        return std::max({after, last + 1.25, c.release(cost + debit - initial)});
    }
    void spend(const Clock& c, int slot, double at, Tile used) {
        bank_seconds = integral(c, at);
        double cost = used.cost;
        debit += cost + std::max(0., initial + c.credit(at) - debit - 10.);
        last = at;
        // A hypothetical unseen defense consumes a real, previously
        // unknown slot in this branch and rotates like any other play.
        hand[slot] = queue[0];
        for (int k = 1; k < 4; ++k)
            queue[k - 1] = queue[k];
        queue.back() = Tile::basic(used.card->id);
    }
    // Cost of rotating back to an answer. Each intervening play
    // exposes exactly one new choice, including the public preview.
    double recover(cr::Id id) const {
        for (auto a : hand)
            if (a && a.card->id == id)
                return a.cost;
        auto h = hand;
        double cost = 0.;
        for (auto q : queue) {
            auto price = [](const Tile& a) { return a ? a.cost : 2.; };
            auto slot = std::ranges::min_element(h, {}, price);
            cost += price(*slot);
            if (q && q.card->id == id)
                return cost + q.cost;
            *slot = q;
        }
        return 100.;
    }
};

struct PublicCycle {
    cr::Id sequence = 0;
    std::array<cr::Id, 4> recent{};
    void update(const cr::Observation& o) {
        for (const auto& e : o.events) {
            if (e.seq <= sequence)
                continue;
            sequence = e.seq;
            if (e.owner != o.owner || e.event_type != "action_executed" || !e.card_id)
                continue;
            std::rotate(recent.begin(), recent.begin() + 1, recent.end());
            recent.back() = *e.card_id;
        }
    }
    Pack ours(const cr::Observation& o) const {
        Pack p;
        p.initial = o.effective_elixir.value_or(0.);
        for (int k = 0; k < 4; ++k) {
            const auto& field = o.placements[k];
            if (!field)
                continue;
            auto id = field->effective_card_id.value_or(field->visible_card_id.value_or(0));
            if (field->visible_card_id == Mirror.id)
                continue;
            auto a = Tile::basic(id);
            if (!a)
                continue;
            a.cost = field->effective_cost.value_or(a.cost);
            if (auto* s = find_stats(id, field->form_code.value_or(0)))
                a.stats = s;
            p.hand[k] = a;
        }
        for (int k = 0; k < 4; ++k)
            p.queue[k] = Tile::basic(recent[k]);
        auto next = o.own_player().next_card;
        if (next) {
            if (recent[0] && recent[0] != *next)
                p.queue = {};
            p.queue[0] = Tile::basic(*next);
        }
        return p;
    }

    template<class Ledger>
    Pack theirs(const Ledger& m) const {
        Pack p;
        // Use the upper edge for reply affordability. The extra margin
        // covers public timing quantization and possible collector income.
        p.initial = std::min(10., m.upper + (m.seen.contains(ElixirCollector.id) ? 2. : .25));
        int held = 0;
        for (const auto& [id, index] : m.seen) {
            const int age = m.plays - index;
            if (age >= 0 && age < 4)
                p.queue[3 - age] = Tile::basic(id);
            else if (held < 4)
                p.hand[held++] = Tile::basic(id);
        }
        return p;
    }
};
} // namespace strategy
