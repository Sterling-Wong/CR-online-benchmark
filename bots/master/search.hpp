#pragma once
#include "timeline.hpp"
#include "initiative.hpp"
#include "finish.hpp"
#include "screen.hpp"

namespace plans {
using namespace cr::cards;
using contact::Field;
using contact::Result;
using contact::Point;
using Timer = std::chrono::steady_clock;

inline bool same(const cr::Action& a, const cr::Action& b) {
    if (std::holds_alternative<cr::Wait>(a))
        return std::holds_alternative<cr::Wait>(b);
    if (const auto* x = std::get_if<cr::ActivateAbility>(&a)) {
        const auto* y = std::get_if<cr::ActivateAbility>(&b);
        return y && x->source_entity == y->source_entity && x->ability_id == y->ability_id;
    }
    return s1::beam::equals(a, b);
}

struct Evaluation {
    int index = -1;
    Result open{};
    double score = -1.e9, risk = 0., future = 0., follow = 0.;
    double exchange = 0.;
    bool losing_race = false;
};

struct Search {
    const s1::Board& board;
    const cr::Observation& obs;
    const s1::Ledger& ledger;
    const Field& initial;
    const std::vector<Option>& options;
    Timer::time_point stop;
    std::optional<cr::Action> screen, finish;
    Race race{obs, ledger};
    s1::initiative::Belief model{ledger.estimate(), ledger.plays, ledger.seen};
    s1::initiative::Reply standing_spell() const {
        const contact::Piece* lead = nullptr;
        for (const auto& a : initial) {
            if (!a.own || a.building || a.hp <= 0. || a.p.y < 15. || a.damage <= 0.)
                continue;
            if (!lead || a.p.y > lead->p.y)
                lead = &a;
        }
        if (!lead)
            return {};
        int nearby = 0;
        for (const auto& a : initial)
            if (a.own && !a.building && a.hp > 0. && a.p.gap2(lead->p) < 12.25)
                ++nearby;
        if (nearby < 2)
            return {};
        s1::initiative::Reply best;
        for (const auto& [id, last] : ledger.seen) {
            const auto* c = find(id);
            if (!c || c->kind != Kind::spell || s1::remote(id) || ledger.plays - last < 4 ||
                (lead->air && !c->stats.targets_air.value_or(false)))
                continue;
            const double when = race.clock.ready(c->base_cost - ledger.upper);
            const double grade = expert::damage(id, c->stats) / (1. + c->base_cost + when);
            if (when > 1.5 || grade <= best.priority)
                continue;
            Point aim{lead->p.x, std::min(28.5, lead->p.y + (lead->in_range ? 0. : 1.5))};
            if (expert::rolling(id))
                aim.y += 3.;
            best = {c, aim, when, grade};
        }
        return best;
    }
    s1::initiative::Reply wave{standing_spell()};
    int work = 0;
    double idle = 0.;
    bool covered = false;
    static constexpr int horizon = 48;
    bool expired() const { return work >= 104 || Timer::now() >= stop; }

    void add(Field& line, const Option& a, double delay = 0.) const {
        if (a.card) {
            if (a.card->kind == Kind::spell && !s1::remote(a.card->id))
                line.committed.push_back({a.card, a.p, delay, true});
            else
                contact::deploy(line, *a.card, *a.stats, a.p, a.cost, true, delay);
        } else if (const auto* order = std::get_if<cr::ActivateAbility>(&a.action)) {
            for (const auto& ability : obs.own_player().abilities)
                if (order->source_entity == ability.source_entity && order->ability_id == ability.ability_id)
                    line.activation = contact::activation(line, ability);
        }
    }

    double price(double cost) const {
        const double overflow = std::max(0., race.bank + race.clock.earn(2.) - 10.);
        return 220. * cost - 265. * std::min(overflow, cost);
    }

    double value(const Result& r, double cost, double foe = 0.) const {
        return contact::utility(r, ledger.estimate(), true) + 200. * foe - price(cost);
    }

    // Every option, including waiting, faces the response to its whole
    // surviving wave. Never charge the defender for two alternative cards.
    double defend(const Option& a, const Field& line, Evaluation& e) {
        const auto& r = e.open;
        const double free = value(r, a.cost);
        double defended = free;
        auto test = [&](const auto& reply) {
            auto after = line;
            reply.add(after);
            ++work;
            const auto stopped = contact::project(after, obs, horizon);
            // Do not promise an easy spell finish if that threshold
            // disappears as soon as the opponent buys a defense.
            e.future = std::min(e.future, .3 * race.progress(a, stopped));
            return value(stopped, a.cost, reply.card->base_cost);
        };
        const double rate = s1::beam::regen(board);
        if (auto guard = contact::intercept(line, r, model, rate)) {
            const double first = test(*guard);
            double result = first;
            if (auto other = contact::intercept(line, r, model, rate, guard->card)) {
                const double second = test(*other);
                result = r.won || ledger.seen.size() >= 8 ? std::min(first, second) : .5 * (first + second);
            }
            defended = std::min(defended, result);
        }
        if (r.priority >= 150.) {
            // A spell can clear a wave that was already across the
            // bridge, irrespective of whether we spend or hold.
            s1::initiative::Reply spell;
            if (a.card && (s1::remote(a.card->id) ||
                (a.p.y >= 13. && a.stats->count.value_or(1) > 1)))
                spell = s1::initiative::answers(ledger,*a.card,*a.stats, a.p, rate, 1.25)[1];
            if (!spell.card && wave.card && (wave.at.x >= 9.) == (r.objective.x >= 9.))
                spell = wave;
            if (spell.card)
                defended = std::min(defended, test(spell));
        }
        // Unseen roles are less certain than an observed counter.
        // Early direct hits cannot be stopped by late reinforcements.
        const double confidence = .2 + .45 * std::min(1., ledger.seen.size()/8.);
        const double late = std::max(0., r.loss[0] - r.early[0]);
        const double open = free - std::min(.20, .02*ledger.estimate()) * late;
        return std::min(open, std::lerp(free, defended, r.won > 0 ? .9 : confidence));
    }

    double intent(const Option& a, const Result& r) const {
        double extra = 0.;
        if (finish && same(*finish, a.action))
            extra += obs.phase == "overtime" ? 5200. : 1350.;
        if (screen && same(*screen, a.action))
            extra += 1700.;
        if (a.intent == Intent::ability)
            extra += std::clamp(180. * a.priority,-450., 1150.);
        if (!a.card)
            return extra;
        const auto* threat = board.lanes[a.p.x >= 9.].threat;
        if (race.threat && race.their_order <= 1. && obs.phase == "overtime" &&
            a.cost >= 5. && a.p.y < 8. && !r.won) {
            const auto* far = board.lanes[1 - int(a.p.x >= 9.)].own;
            if (far && far->hitpoints.value_or(4858) <= 800)
                extra -= 600. * std::max(0., 3. - race.bank + a.cost - race.clock.earn(.75));
        }
        if (!r.won && a.p.y >= 12.5 && a.card->kind == Kind::troop &&
            a.intent != Intent::guard && a.intent != Intent::pocket &&
            board.lanes[a.p.x >= 9.].support < 1. && ledger.estimate() >= 3. &&
            obs.remaining_ms.value_or(180000) > 15'000)
            extra -= 450. * std::max(0., 2.5 - race.bank + a.cost - race.clock.earn(1.5));
        if (threat && threat->stats && a.intent == Intent::guard) {
            // The short horizon misses the second and third shot from a
            // deploying siege. Contest it while the bridge is still clear.
            if (threat->entity->entity_kind == "building" && threat->point.y <= 20. &&
                threat->stats->range.value_or(0) >= 10000 && a.p.y >= 12.)
                extra += 400.;
        }
        if (r.destroyed[1] && !r.won && a.intent == Intent::remote && r.first[1] < 2.)
            extra -= 700.;
        if (!r.won && a.card->id == Graveyard.id && board.lanes[a.p.x >= 9.].support < 1.)
            extra -= 1500.;
        if (a.card->kind == Kind::troop && a.p.y < 8. && a.cost >= 5. && race.bank >= 9.)
            extra += 180.;
        if (a.p.y >= 13. && runner(*a.card) && race.bank - a.cost + race.clock.earn(2.) < 3. &&
            ledger.estimate() > 3. && obs.phase == "normal" && !r.won)
            extra -= 450.;
        return extra;
    }

    Evaluation evaluate(int i) {
        const auto& root = options[i];
        Field line = initial;
        add(line, root);
        Evaluation e;
        e.index = i;
        ++work;
        e.open = contact::project(line, obs, horizon);
        e.future = .3 * race.progress(root, e.open);
        e.exchange = defend(root, line, e);
        e.score = e.exchange + e.future + intent(root, e.open);
        // Do not pay twice for stopping the same push. A projectile
        // with a visible aim is already part of the waiting projection.
        if (i == 0)
            covered = e.open.loss[1] == 0. && e.open.exposed == 0. &&
                      std::ranges::any_of(initial.committed,[](const auto& c) { return c.own; });
        else if (covered && !e.open.won && root.intent == Intent::guard)
            e.score -= 150. * std::max(0., 3. - race.bank + root.cost - race.clock.earn(2.));
        // Only demand a safety margin for a speculative attack that
        // empties our bank. In a live exchange, pay to save the tower.
        if (root.card && root.p.y >= 12.5 && root.intent != Intent::guard &&
            e.open.loss[1] == 0. && !e.open.won && race.bank < 8. &&
            ledger.estimate() > 3. && obs.remaining_ms.value_or(180000) > 15000 &&
            board.lanes[root.p.x >= 9.].support < 1.) {
            const double shortfall = 3. - race.bank + root.cost - race.clock.earn(2.);
            e.score -= 200. * std::max(0., shortfall);
        }
        // A single-target attacker locked onto a tower can finish it
        // in the projection even if small changes to targeting give a
        // timely surround the chance to save it. Price that possibility.
        if (root.intent == Intent::guard && e.open.destroyed[1] && e.open.first[1]<2.) {
            const auto* t = board.lanes[root.p.x >= 9.].threat;
            if (t && t->stats && t->health >= 3000. && !t->stats->splash.value_or(false) &&
                !t->stats->buildings_only.value_or(false) && root.p.y <= 11. &&
                t->stats->range.value_or(0) <= 2000 && t->point.y <= 11.)
                e.score += 600. * std::min(3, root.stats->count.value_or(1));
        }
        // Do not rely on an unsupported ground-only structure pulling
        // a free-targeting flyer out of tower range for a whole exchange.
        if (root.card && root.card->kind == Kind::building && !root.stats->targets_air.value_or(false) &&
            root.intent == Intent::cycle && !s1::siege(root.card->id) && race.bank < 9. &&
            std::ranges::none_of(board.lanes, [](const auto& lane) {
                const auto* t = lane.threat;
                return t && (!t->flying || (t->stats && t->stats->buildings_only.value_or(false)));
            }))
            e.score = std::min(e.score, idle - price(root.cost));
        return e;
    }

    // Respond after the opponent reveals their lane. The chosen root
    // rotates the hand, so its own slot cannot also be the interceptor.
    double answer(const Option& root, const Field& line, const Option& incoming, double lead, bool& lost) {
        const s1::Candidate first{root.action, root.card, root.stats, {root.p.x, root.p.y}, 0., root.cost};
        const s1::beam::Reply rush{incoming.card, {incoming.p.x, incoming.p.y}};
        const double reveal = lead + 1.25;
        const auto reply = s1::beam::response_to(board, root.card ? &first : nullptr, rush,
                                                  race.bank - root.cost + race.clock.earn(reveal+1.));
        if (!reply)
            return -1.e9;
        const double when = std::max(reveal, race.clock.ready(root.cost + reply->cost - race.bank));
        auto covered = line;
        const Point p{reply->point.x, reply->point.y};
        if (reply->card->kind == Kind::spell)
            covered.committed.push_back({reply->card, p, when, true});
        else
            contact::deploy(covered,*reply->card,*reply->stats, p, reply->cost, true, when);
        ++work;
        const auto saved = contact::project(covered, obs, horizon);
        lost &= saved.won < 0;
        return value(saved, root.cost+reply->cost, incoming.cost);
    }

    double counter(Evaluation& e) {
        const auto& a = options[e.index];
        const auto* c = race.threat;
        if (!c || race.their_order > 2.5)
            return 0.;
        const double issue = std::max(.25, race.their_order);
        // A counterpush and a defensive interception are alternative
        // purchases. Measure incremental danger only beyond the latter.
        double worst = 0.;
        const double reference = e.exchange;
        for (int side : {0, 1}) {
            const auto& lane = board.lanes[side];
            if (!lane.own || !lane.own->position)
                continue;
            Point p{s1::lane_x(side), 17.5};
            if (s1::remote(c->id)) {
                auto t = s1::position(obs,*lane.own->position);
                p = {t.x, t.y};
            }
            auto line = initial;
            add(line, a);
            contact::deploy(line,*c, c->stats, p, c->base_cost, false, issue);
            const Option pressure{cr::wait(), c, &c->stats, p, double(c->base_cost), Intent::rush, 0.};
            ++work;
            const auto pushed = contact::project(line, obs, horizon);
            if (pushed.loss[1] <= e.open.loss[1]+100. &&
                pushed.won >= e.open.won)
                continue;
            double v = value(pushed, a.cost, c->base_cost);
            bool lost = pushed.won < 0;
            if (lost || pushed.loss[1] > e.open.loss[1] + 100.)
                v = std::max(v, answer(a, line, pressure, issue, lost));
            if (lost && e.open.won>=0 && race.clock.ready(c->base_cost-ledger.lower)<=issue)
                e.losing_race = true;
            worst = std::min(worst, v-reference);
        }
        // A known affordable winning race with no timely cover can
        // invalidate even a projected win on the undefended line.
        if (e.losing_race)
            return .85 * worst;
        return std::max(-4000., worst)*.4;
    }

    double continuation(const Evaluation& e, const Evaluation& next) {
        const auto& a = options[e.index];
        const auto& b = options[next.index];
        if (e.losing_race || next.losing_race || !b.card || (!a.card && a.intent != Intent::wait) ||
            (a.card && detail::slot_of(a) == detail::slot_of(b)))
            return 0.;
        double delay = std::max(a.card ? 1.25 : .5, race.clock.ready(a.cost+b.cost-race.bank));
        if (delay > 3.5)
            return 0.;
        auto line = initial;
        add(line, a);
        add(line, b, delay);
        ++work;
        Evaluation pair;
        pair.open = contact::project(line, obs, horizon);
        if (pair.open.won < 0 || pair.open.loss[1] > e.open.loss[1]+200.)
            return 0.;
        auto both = a.card ? a : b;
        both.cost = a.cost + b.cost;
        pair.future = a.card ? std::min(e.future, next.future) : next.future;
        const double response = defend(both, line, pair);
        const double score = response + pair.future + (a.card ? e.risk : 0.);
        if (!a.card)
            return .55 * std::max(0., score + next.risk + intent(b, pair.open) - e.score - 150. * delay);
        return .35 * std::max(0., score - std::max(e.score, next.score) - 100. * delay);
    }

    cr::Action select() {
        std::vector<Evaluation> lines;
        for (int i = 0; i < int(options.size()); ++i) {
            if (i && expired())
                break;
            lines.push_back(evaluate(i));
            if (!i) idle = lines.back().score;
        }
        const auto order = [](const auto& a, const auto& b) { return a.score>b.score; };
        std::ranges::stable_sort(lines, order);
        const int shortlist = std::min(7, int(lines.size()));
        // Keep the best of each playable slot among the finalists
        // before considering near duplicates of the leading deployment.
        std::array<bool, cr::hand_size> represented{};
        int keep = 0;
        for (int i = 0; i < int(lines.size()) && keep < shortlist; ++i) {
            const int slot = detail::slot_of(options[lines[i].index]);
            if (slot < 0 || represented[slot])
                continue;
            represented[slot]=true;
            std::rotate(lines.begin()+keep, lines.begin()+i, lines.begin()+i+1);
            ++keep;
        }
        const auto wait = std::ranges::find(lines, 0, &Evaluation::index);
        if (wait >= lines.begin()+shortlist)
            std::iter_swap(wait, lines.begin()+shortlist-1);
        std::stable_sort(lines.begin(), lines.begin()+shortlist, order);
        if (race.threat && race.their_order <= 2.5) {
            // Apply this comparison only when every finalist has a result.
            bool complete = true;
            for (int i = 0; i < shortlist; ++i) {
                if (expired()) { complete = false; break; }
                lines[i].risk = counter(lines[i]);
            }
            for (int i = 0; i < shortlist; ++i) {
                if (!complete) {
                    lines[i].risk = 0.;
                    lines[i].losing_race = false;
                }
                lines[i].score += lines[i].risk;
            }
        }
        // Revisit each distinct way to start. Two nearly identical
        // placements of one card must not consume all second turns.
        std::array<bool, cr::hand_size> tried{};
        for (int j = 0; j < shortlist && !expired(); ++j) {
            const int slot = detail::slot_of(options[lines[j].index]);
            if (slot < 0 || tried[slot])
                continue;
            tried[slot] = true;
            for (int i = 0; i < shortlist && !expired(); ++i)
                if (i != j)
                    lines[i].follow = std::max(lines[i].follow, continuation(lines[i], lines[j]));
        }
        for (int i = 0; i < shortlist; ++i)
            lines[i].score += lines[i].follow;
        std::stable_sort(lines.begin(), lines.begin()+shortlist, order);
        return options[lines.front().index].action;
    }
};
} // namespace plans
