#pragma once
#include "search.hpp"

namespace plans {

// One line is a sequence of orders that have become observable in turn.
// Replay it from the same field at every checkpoint to keep projectiles,
// deployment timers and income on a single clock.
struct Sequence {
    Search& micro;
    const Race& race = micro.race;
    const cr::Observation& obs = micro.obs;
    static constexpr int horizon = 65;

    struct Line {
        Field field;
        Rotation own, enemy;
        Result result;
        double paid, opponent_paid, reveal;

        double value() const {
            const auto& r = result;
            if (r.won)
                return r.won * (50000. - 500. * r.end);
            const double stock = opponent_paid - paid + r.survivors[1] - r.survivors[0];
            return r.progress[0] - r.progress[1] + r.crown_swing +
                   1800. * (r.destroyed[0] - r.destroyed[1]) + 200. * stock +
                   60. * (r.pressure[1] - r.pressure[0]);
        }
    };

    Line begin(const Option& root) const {
        Line line{micro.initial, Rotation::ours(race), Rotation::theirs(race), {}, root.cost, 0., 1.25};
        line.enemy.bank = micro.ledger.estimate();
        if (root.card) {
            line.own.play(detail::slot_of(root));
            micro.add(line.field, root);
        }
        line.result = contact::project(line.field, obs, horizon);
        return line;
    }

    // Coordinates for both players start at their own end of the arena.
    // These are forecast orders only. A real follow-up is reconsidered
    // with the live mask after the other player's commitment is visible.
    static std::optional<Point> aim(const Card& card, const contact::Piece* lead, int target, bool ours) {
        if (runner(card))
            return Point{s1::lane_x(target), s1::remote(card.id) ? 25.5 : 14.5};
        if (!lead)
            return {};
        const double x = s1::lane_x(lead->p.x >= 9.);
        const double inward = x < 9. ? 1. : -1.;
        if (card.kind == Kind::building)
            return Point{x + 4. * inward, 10.5};
        if (card.kind == Kind::spell) {
            if (expert::damage(card.id, card.stats) <= 0.)
                return {};
            const double y = std::clamp((ours ? lead->p.y : 32. - lead->p.y) - lead->speed * 1.5, 5.5, 24.5);
            return Point{lead->p.x, y - (expert::rolling(card.id) ? 3. : 0.)};
        }
        if (lead->air && !card.stats.targets_air.value_or(false))
            return {};
        return Point{x + inward, card.stats.range.value_or(0) >= 3500 ? 8.5 : 11.5};
    }

    void advance(Line& line, bool ours) const {
        if (Timer::now() >= micro.stop || line.reveal >= 8. ||
            (line.result.won && line.result.end < line.reveal + 1.25))
            return;
        Field visible;
        const auto stage = contact::project(line.field, obs, int(line.reveal * 5.), {}, &visible);
        if (stage.won)
            return;
        const contact::Piece* lead = nullptr;
        int target = 0;
        double top = 0., low = 1.e6;
        for (const auto& a : visible) {
            if (a.own == ours || a.hp <= 0.)
                continue;
            if (a.tower) {
                if (!a.king && a.hp < low) {
                    low = a.hp;
                    target = a.p.x >= 9.;
                }
                continue;
            }
            const double y = ours ? a.p.y : 32. - a.p.y;
            const double eta = (y - 8. - a.range) / std::max(.25, a.speed);
            const double risk = a.damage / a.period * std::min(4., a.hp / 400.) / (1. + std::max(0., eta));
            if (risk > top) {
                top = risk;
                lead = &a;
            }
        }

        // Both players may decline to spend. An unknown card can occupy a
        // slot, but never becomes an identified guard or a source of damage.
        auto best = line;
        best.reveal += 1.25;
        const auto& hand = ours ? line.own.hand : line.enemy.hand;
        for (int i = 0; i < cr::hand_size && Timer::now() < micro.stop; ++i) {
            const auto* c = hand[i].card;
            if (!c || c->id == Mirror.id || c->id == ElixirCollector.id)
                continue;
            auto p = aim(*c, lead, target, ours);
            if (!p)
                continue;
            auto next = line;
            auto& rotation = ours ? next.own : next.enemy;
            rotation.wait_until(line.reveal);
            rotation.play(i);
            const double at = rotation.now - 1.25;
            if (at > 7. || at > line.reveal + 2.5)
                continue;
            (ours ? next.paid : next.opponent_paid) += hand[i].cost;
            next.reveal = rotation.now;
            if (!ours)
                p->y = 32. - p->y;
            if (c->kind == Kind::spell && !s1::remote(c->id))
                next.field.committed.push_back({c, *p, at, ours});
            else
                contact::deploy(next.field, *c, c->stats, *p, hand[i].cost, ours, at);
            next.result = contact::project(next.field, obs, horizon);
            if (ours ? next.value() > best.value() : next.value() < best.value())
                best = std::move(next);
        }
        line = std::move(best);
    }

    struct Placement {
        double alone, answered, exchange;

        // Do not rely on predicting an exact continuation. The same cell
        // must remain viable if neither player adds a card, or just the
        // opponent does.
        bool viable(const Placement& base) const {
            return alone >= base.alone - 200. && answered >= base.answered - 200. &&
                   exchange > base.exchange + 350.;
        }
    };

    Placement compare(const Option& root) const {
        auto line = begin(root);
        const double alone = line.value();
        advance(line, false);
        const double answered = line.value();
        advance(line, true);
        advance(line, false);
        return {alone, answered, line.value()};
    }

    int choose(const std::vector<Evaluation>& bids, int selected) const {
        if (obs.own_player().hand.size() != cr::hand_size || micro.screen || micro.finish ||
            micro.ledger.plays < 5 || obs.remaining_ms.value_or(180000) < 15000 || micro.initial.size() > 20 ||
            micro.waiting.won || micro.options[selected].intent == Intent::ability || Timer::now() >= micro.stop)
            return selected;
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto& mask = obs.placements[i];
            if (!mask || obs.own_player().hand[i] == Mirror.id ||
                mask->visible_card_id != obs.own_player().hand[i])
                return selected;
        }
        const auto ref = std::ranges::find(bids, selected, &Evaluation::index);
        if (ref == bids.end() || ref->open.won || ref->losing_race)
            return selected;
        // Compare the same commitment at alternative legal cells.
        // The hand, payment and opportunity to respond are identical.
        const auto& start = micro.options[selected];
        if (!start.card || start.card->kind == Kind::spell || s1::remote(start.card->id))
            return selected;
        const int slot = detail::slot_of(start);
        if (slot < 0)
            return selected;
        std::vector<int> roots{selected};
        for (const auto& bid : bids) {
            if (roots.size() >= 5)
                break;
            const auto& a = micro.options[bid.index];
            if (bid.index == selected || detail::slot_of(a) != slot || bid.losing_race ||
                bid.open.won < 0 || bid.open.loss[1] > ref->open.loss[1] + 250.)
                continue;
            roots.push_back(bid.index);
        }
        if (roots.size() < 2)
            return selected;

        // If a comparison is interrupted, no partially evaluated route
        // can displace the already legal tactical choice.
        const auto base = compare(start);
        int choice = selected;
        double best = base.exchange;
        for (std::size_t i = 1; i < roots.size(); ++i) {
            if (Timer::now() >= micro.stop)
                return selected;
            const auto candidate = compare(micro.options[roots[i]]);
            if (candidate.viable(base) && candidate.exchange > best) {
                best = candidate.exchange;
                choice = roots[i];
            }
        }
        return Timer::now() < micro.stop ? choice : selected;
    }
};
} // namespace plans
