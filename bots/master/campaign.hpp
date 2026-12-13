#pragma once
#include "search.hpp"

namespace plans {

enum class Phase { free, save, escort, protect, exploit };

// The target and deployment window survive the order delay, but all
// actual orders are drawn from the latest legal action mask.
struct Mission {
    Phase phase = Phase::free;
    cr::Id card = 0, anchor = 0;
    int lane = 0, due = 0, expires = 0, lead = 0;
    double reserve = 0.;
    bool live(int tick, int score) const {
        return phase != Phase::free && expires >= tick && lead == score;
    }
};

struct Campaign {
    Search& micro;
    Mission& mission;
    const s1::Board& board = micro.board;
    const Race& race = micro.race;
    const cr::Observation& obs = micro.obs;
    const s1::Ledger& ledger = micro.ledger;
    int lead = 0;
    int work = 0;
    const double left = obs.remaining_ms.value_or(180000) * .001;

    Campaign(Search& m, Mission& state) : micro(m), mission(state) {
        for (auto& p : obs.players)
            lead += p.owner == obs.owner ? p.crowns : -p.crowns;
        if (!mission.live(obs.tick, lead))
            mission = {};
    }

    struct CardInHand {
        const Card* card = nullptr;
        const Stats* stats = nullptr;
        double cost = 0.;
        int slot = -1;
    };

    struct Order {
        CardInHand hand{};
        Point p{};
        double time = 0.;
        void place(Field& f) const {
            if (!hand.card)
                return;
            if (hand.card->kind == Kind::spell && !s1::remote(hand.card->id))
                f.committed.push_back({hand.card, p, time, true});
            else
                contact::deploy(f, *hand.card, *hand.stats, p, hand.cost, true, time);
        }
    };

    struct Script {
        Phase kind;
        Order first, second;
        int lane;
        double latest;
    };

    // Work backwards from the desired contact. A spell must cover
    // the approach, a moving escort must arrive behind the front,
    // and a siege needs cover before it loses the bridge.
    std::optional<Script> compose(CardInHand a, CardInHand b, int side) const {
        if (!a.card || !b.card || a.slot < 0 || a.card->id == b.card->id ||
            a.card->kind == Kind::spell || s1::remote(a.card->id))
            return {};
        const auto* tower = board.lanes[side].enemy;
        if (!tower || !tower->position || tower->tower_kind == "king")
            return {};
        const auto t = s1::position(obs, *tower->position);
        const auto first = a.card->id, next = b.card->id;
        const double x = s1::lane_x(side), inner = side ? -1. : 1.;
        const bool siege = s1::siege(first);
        const bool tank = a.stats->ranked_hitpoints.value_or(0) >= 2300 && !a.stats->flying.value_or(false);
        const bool push = runner(*a.card) && a.card->base_cost >= 3;
        const bool fighter = b.card->kind == Kind::troop && !s1::remote(next) &&
                             !b.stats->buildings_only.value_or(false);
        Point start{x, 14.5}, join{x + inner, 13.5};
        Phase kind;
        double gap, slack;
        if (next == Graveyard.id && tank && !siege) {
            kind = Phase::exploit;
            join = {t.x - inner, t.y - 1.};
            gap = 2.75;
            slack = 1.5;
        } else if (siege && fighter && b.cost <= 4.) {
            kind = Phase::protect;
            start = {x + inner, 14.5};
            join = {x - inner, 14.5};
            gap = 1.5;
            slack = 3.;
        } else if (push && (next == Freeze.id || next == Rage.id || next == Earthquake.id)) {
            kind = Phase::exploit;
            const double speed = std::max(.75, a.stats->move_speed.value_or(60) / 50.);
            const double contact = 2. + std::max(1., t.y - start.y - 3.) / speed;
            const bool pull = next == Earthquake.id;
            gap = pull ? 1.5 : std::max(1.5, .25 * std::floor(4. * (contact - 2.75)));
            slack = 1.75;
            join = {x + inner * (pull ? 2. : 1.), t.y - (next == Rage.id ? 3. : 2.)};
        } else if ((push || tank) && a.card->base_cost >= 4 && fighter &&
                   (b.stats->targets_air.value_or(false) || b.stats->splash.value_or(false)) &&
                   a.stats->move_speed.value_or(60) <= 60) {
            kind = Phase::escort;
            const bool heavy = a.card->base_cost >= 6;
            if (heavy)
                start = {x, 5.5};
            gap = heavy ? 7.5 : 1.75;
            slack = heavy ? 4. : 2.;
        } else if (runner(*b.card) && b.stats->move_speed.value_or(0) >= 80 &&
                   a.card->base_cost <= 3 && a.card->kind == Kind::troop && !s1::remote(next) &&
                   (a.stats->ranked_hitpoints.value_or(0) >= 850 || a.stats->splash.value_or(false))) {
            kind = Phase::escort;
            gap = 1.25;
            slack = 1.;
            join = {x,14.5};
        } else if (fighter && b.stats->ranked_hitpoints.value_or(0) > 1800 &&
                   first == Balloon.id && b.stats->move_speed.value_or(60) >= 90) {
            kind = Phase::escort;
            gap = 1.25;
            slack = 1.;
        } else {
            return {};
        }
        double begin = std::max(race.clock.ready(a.cost - race.bank),
                                race.clock.ready(a.cost + b.cost - race.bank) - gap - slack);
        begin = std::max(0., begin);
        if (begin > 3.5)
            return {};
        const double available = std::min(10., race.bank + race.clock.earn(begin)) - a.cost;
        const double second = std::max(gap, Timeline{race.clock.elapsed + begin}.ready(b.cost - available));
        if (second > gap + slack || begin + second + 2. >= left)
            return {};
        return Script{kind, {a, start, begin}, {b, join, begin + second}, side, begin + gap + slack};
    }

    std::array<CardInHand, 5> hand() const {
        std::array<CardInHand, 5> result{};
        for (int i = 0; i < 4; ++i) {
            const auto& p = obs.placements[i];
            if (!p)
                continue;
            const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
            const auto* c = find(id);
            if (!c || c->id == Mirror.id || p->visible_card_id == Mirror.id)
                continue;
            const auto* s = find_stats(id, p->form_code.value_or(0));
            result[i] = {c, s ? s : &c->stats, p->effective_cost.value_or(c->base_cost), i};
        }
        const auto* c = race.preview;
        if (c && c->id != Mirror.id)
            result[4] = {c, &c->stats, double(c->base_cost), -1};
        return result;
    }

    struct Estimate {
        Result open{};
        double no_reply = 0., contested = 0., loss = 0.;
        bool fatal = false;
    };

    // Evaluate a coordinated attack and the decision not to invest on
    // the same clock. A guard on the first unit can also stop the second.
    Estimate test(const Order& a, const Order& b, int steps) {
        auto f = micro.initial;
        a.place(f);
        b.place(f);
        const double cost = a.hand.cost + b.hand.cost;
        ++work;
        const auto r = contact::project(f, obs, steps);
        const double base = micro.value(r, cost);
        Estimate result{r, base, base, r.loss[1]+r.exposed, r.won < 0};
        const double rate = s1::beam::regen(board);
        auto check = [&](const auto& guard) {
            auto defended = f;
            guard.add(defended);
            ++work;
            const auto hit = contact::project(defended, obs, steps);
            result.contested = std::min(result.contested, micro.value(hit, cost, guard.card->base_cost));
            result.loss = std::max(result.loss, hit.loss[1] + hit.exposed);
            result.fatal |= hit.won < 0;
        };
        if (auto guard = contact::intercept(f, r, micro.model, rate)) {
            check(*guard);
            if (auto other = contact::intercept(f, r, micro.model, rate, guard->card))
                check(*other);
        }
        const auto& drop = f.drops[r.objective.x >= 9.];
        if (drop.card) {
            auto spell = s1::initiative::answers(ledger, *drop.card, drop.card->stats,
                                                 drop.center, rate, drop.reveal)[1];
            if (spell.card) {
                s1::initiative::meet_drop(spell, drop);
                check(spell);
            }
        }
        return result;
    }

    static Order order(const Option& a) {
        if (!a.card)
            return {};
        return {{a.card, a.stats, a.cost, detail::slot_of(a)}, a.p, 0.};
    }

    // Rendezvous are proposals. Find the nearest real deployment of
    // the requested card from this turn, including its actual form.
    const Evaluation* locate(const std::vector<Evaluation>& bids, const Order& wanted, double radius) const {
        const Evaluation* best = nullptr;
        double distance = radius * radius;
        for (const auto& e : bids) {
            const auto& a = micro.options[e.index];
            if (!a.card || a.card->id != wanted.hand.card->id || e.losing_race || e.open.won < 0 ||
                detail::lane(a.p) != detail::lane(wanted.p))
                continue;
            const double d = a.p.gap2(wanted.p);
            if (d < distance) {
                distance = d;
                best = &e;
            }
        }
        return best;
    }

    bool emergency(const Evaluation& local) const {
        if (micro.waiting.first[1] < 3. || micro.finish || micro.screen || local.open.won || micro.waiting.won ||
            micro.initial.size() > 24 || micro.waiting.destroyed[1] || left < 8. ||
            (lead > 0 && left < 20.) || local.losing_race)
            return true;
        if (micro.waiting.loss[1] + micro.waiting.exposed > local.open.loss[1] + local.open.exposed + 220.)
            return true;
        return micro.options[local.index].intent == Intent::ability;
    }

    int carry(const std::vector<Evaluation>& bids) {
        const auto& local = bids[0];
        const auto& a = micro.options[local.index];
        const int side = mission.lane;
        const auto& lane = board.lanes[side];
        const auto& far = board.lanes[1-side];
        if (s1::Board::residual(far) > 1. || !lane.enemy || lane.enemy->tower_kind == "king" ||
            race.bank + race.clock.earn(.05*(mission.expires-obs.tick)) < mission.reserve)
            return -1;
        if (mission.phase == Phase::save) {
            if (obs.tick >= mission.due || lane.danger > 1. || far.danger > 1. ||
                !std::ranges::count(obs.own_player().hand, mission.card))
                return -1;
            return 0;
        }
        const auto* anchor = find(mission.anchor);
        const auto* planned = find(mission.card);
        if (!anchor || !planned)
            return -1;
        // A fresh placement or evolution may have changed both its
        // effective form and its available landing point.
        const auto items = hand();
        const auto it = std::ranges::find_if(items, [&](const auto& h) {
            return h.slot >= 0 && h.card && h.card->id == mission.card;
        });
        if (it == items.end())
            return -1;
        const s1::Unit* front = nullptr;
        for (const auto& u : board.units) {
            if (u.entity->owner != obs.owner || s1::lane(u.point) != side ||
                anchor->stats.unit.empty() || !u.entity->name.starts_with(anchor->stats.unit))
                continue;
            if (!front || u.point.y > front->point.y)
                front = &u;
        }
        if (!front || front->health < 200.)
            return -1;
        const auto t = s1::position(obs, *lane.enemy->position);
        const double x = s1::lane_x(side), inner = side ? -1. : 1.;
        const auto id = planned->id;
        bool ready = obs.tick >= mission.due;
        Point aim{x + inner, 13.5};
        if (mission.phase == Phase::exploit) {
            if (id == Graveyard.id)
                aim = {t.x - inner, t.y - 1.};
            else if (id == Earthquake.id)
                aim = {x + inner*2., t.y - 2.};
            else {
                aim = {x + inner, t.y - (id == Rage.id ? 3. : 2.)};
                ready &= front->point.y >= 18.;
            }
        } else if (mission.phase == Phase::protect) {
            ready = lane.threat || lane.attack >= .75;
            aim = {x - inner, 14.5};
        } else if (front->point.y < 11. && !lane.threat) {
            ready = false;
        }
        if (!ready || race.bank < it->cost) {
            if (!a.card || (race.bank < 9.75 && micro.waiting.first[1] >= 4. &&
                (a.card->id == id || race.bank - a.cost + race.clock.earn(
                    .05 * std::max(0, mission.due - obs.tick)) < it->cost)))
                return 0;
            return -1;
        }
        const Order wanted{*it, aim, 0.};
        const auto* bid = locate(bids, wanted, 3.);
        if (!bid || bid->open.loss[1] > local.open.loss[1] + 200.)
            return -1;
        if (bid->index == local.index)
            return bid->index;
        const auto& chosen = micro.options[bid->index];
        const auto play = test(order(chosen), {}, 56);
        const auto pass = test({}, {}, 56);
        if (play.fatal || play.contested <= pass.contested || play.open.loss[0] <= pass.open.loss[0])
            return -1;
        return bid->index;
    }

    // A defender from the previous exchange can substitute for a new
    // lead. Plan around its actual position rather than paying twice.
    int regroup(const std::vector<Evaluation>& bids, const std::array<CardInHand,5>& cards) {
        const auto& local = bids.front();
        const auto& best = micro.options[local.index];
        std::optional<Estimate> hold, base;
        int result = -1;
        double gain = 0.;
        for (int side : {board.focus, 1-board.focus}) {
            if (s1::Board::residual(board.lanes[1-side]) > .75)
                continue;
            for (const auto& u : board.units) {
                if (u.entity->owner != obs.owner || !u.stats || s1::lane(u.point) != side ||
                    u.point.y < 9. || u.point.y > 25. || u.health < 450.)
                    continue;
                const Card* anchor = nullptr;
                for (auto id : obs.own_player().deck) {
                    const auto* c = find(id);
                    if (c && !c->stats.unit.empty() && u.entity->name.starts_with(c->stats.unit))
                        anchor = c;
                }
                if (!anchor || s1::remote(anchor->id))
                    continue;
                const bool siege = s1::siege(anchor->id);
                if (siege && !board.lanes[side].threat && board.lanes[side].attack < 1.)
                    continue;
                for (auto b : cards) {
                    if (work >= 19 || Timer::now() >= micro.stop)
                        return result;
                    if (!b.card || b.slot < 0)
                        continue;
                    auto task = compose({anchor,u.stats,0.,0}, b, side);
                    if (!task)
                        continue;
                    const auto id = b.card->id;
                    const bool slow = runner(*anchor) && u.stats->move_speed.value_or(60) <= 60;
                    const double trigger = siege ? 0. : id == Freeze.id || id == Rage.id ? 18. :
                                           id == Graveyard.id ? 15. : slow ? 11.5 : 13.;
                    const auto eta = std::max(0., (trigger - u.point.y) * 50. /
                                              std::max(30, u.stats->move_speed.value_or(60)));
                    double delay = std::max(.25 * std::ceil(eta * 4.), race.clock.ready(b.cost - race.bank));
                    if (delay > 3.5 || (delay > 0. && (race.bank >= 9.7 ||
                        (best.card && race.bank - best.cost + race.clock.earn(delay) >= b.cost))))
                        continue;
                    auto join = task->second;
                    const Evaluation* live = nullptr;
                    if (delay == 0.) {
                        live = locate(bids, join, 3.);
                        if (!live)
                            continue;
                        join = order(micro.options[live->index]);
                    } else {
                        join.time = delay;
                    }
                    if (!hold) {
                        hold = test({}, {}, 62);
                        base = best.card ? test(order(best), {}, 62) : *hold;
                    }
                    const auto combined = test({}, join, 62);
                    if (combined.fatal || combined.loss > base->loss + 150. ||
                        combined.open.loss[0] < hold->open.loss[0] + 180. ||
                        combined.no_reply < base->no_reply)
                        continue;
                    const double advantage = combined.contested - std::max(hold->contested, base->contested);
                    if (advantage > gain + 100.) {
                        gain = advantage;
                        result = live ? live->index : 0;
                        mission = {};
                        if (!live) {
                            const int due = obs.tick + int(20. * delay);
                            mission = {task->kind, id, anchor->id, side, due, due+25, lead, b.cost};
                        }
                    }
                }
            }
        }
        return result;
    }

    int choose(const std::vector<Evaluation>& bids) {
        const auto& best = bids.front();
        if (emergency(best)) {
            mission = {};
            return best.index;
        }
        if (mission.phase != Phase::free) {
            const int due = carry(bids);
            if (due >= 0) {
                if (due)
                    mission = {};
                return due;
            }
            mission = {};
        }
        if (race.bank < 2. || micro.expired())
            return best.index;
        const auto cards = hand();
        int continuing = regroup(bids, cards);
        if (continuing >= 0)
            return continuing;
        std::vector<Script> plans;
        for (auto a : cards)
            for (auto b : cards)
                for (int side : {board.focus,1-board.focus})
                    if (auto script = compose(a, b, side))
                        plans.push_back(*script);
        if (plans.empty() || Timer::now() >= micro.stop)
            return best.index;
        std::ranges::stable_sort(plans, {}, [&](const auto& p) {
            return 2. * (p.lane != board.focus) + p.first.time + .15 * p.second.time;
        });
        const auto& local = micro.options[best.index];
        const auto idle = test({}, {}, 75);
        const auto reference = local.card ? test(order(local), {}, 75) : idle;
        int result = best.index;
        double value = 200.;
        for (auto plan : plans) {
            if (work >= 32 || Timer::now() >= micro.stop)
                break;
            const auto& far = board.lanes[1-plan.lane];
            if (s1::Board::residual(far) > 1.)
                continue;
            const auto* root = locate(bids, plan.first, 3.);
            if ((!plan.first.time || race.bank >= plan.first.hand.cost) && !root)
                continue;
            if (plan.first.time > 0. && (board.lanes[plan.lane].danger > .5 || far.danger > .5 ||
                race.bank >= 9.75 || micro.waiting.loss[1] > 0.))
                continue;
            if (root)
                plan.first.p = micro.options[root->index].p;
            if (race.threat && race.their_order <= 1. && plan.first.hand.cost > race.bank - 2. &&
                !board.lanes[plan.lane].support)
                continue;
            const int steps = plan.second.time > 6. ? 135 : 75;
            const auto pair = test(plan.first, plan.second, steps);
            if (pair.fatal || pair.open.loss[0] < 500.)
                continue;
            const auto single = test(plan.first, {}, steps);
            if (pair.contested <= single.contested)
                continue;
            const auto base = steps == 75 ? reference : test(order(local), {}, steps);
            if (pair.loss > base.loss + 200.)
                continue;
            const auto waiting = steps == 75 ? idle : test({}, {}, steps);
            const double gain = pair.contested - std::max(base.contested, waiting.contested);
            if (gain <= value || pair.no_reply < waiting.no_reply)
                continue;
            value = gain;
            if (plan.first.time > 0.) {
                result = 0;
                const int due = obs.tick + int(plan.first.time * 20.);
                mission = {Phase::save, plan.first.hand.card->id, 0, plan.lane, due, due, lead, plan.first.hand.cost};
            } else {
                result = root->index;
                mission = {plan.kind, plan.second.hand.card->id, plan.first.hand.card->id, plan.lane,
                           obs.tick + int(20.*plan.second.time), obs.tick + int(20.*plan.latest) + 10,
                           lead, plan.second.hand.cost};
            }
        }
        return result;
    }

    cr::Action decide() {
        auto bids = micro.analyze();
        const auto selected = choose(bids);
        return micro.options[selected].action;
    }
};
} // namespace plans
