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
    const double left = micro.planning_time();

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
                f.cast(hand.card,hand.stats,p,time);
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
        } else if ((next == Miner.id || next == GoblinBarrel.id) &&
                   a.card->kind == Kind::troop && a.stats->ranked_hitpoints.value_or(0) >= 1400 &&
                   a.stats->range.value_or(0) <= 2000 && a.cost + b.cost <= 8.) {
            // Land just after a durable front enters princess range.
            // The Barrel has the longer flight, so launch it first.
            kind = Phase::exploit;
            join = {t.x - inner, t.y};
            const double speed = std::max(.6,a.stats->move_speed.value_or(60) / 50.);
            const double walk = std::max(0.,t.y - 7.5 - start.y) / speed;
            const double travel = next == Miner.id ? 2.4 : 1. + std::sqrt(join.gap2({9.,3.})) / 8.;
            gap = std::max(1.25, .25 * std::ceil(4. * (2.25 + walk - travel)));
            slack = 1.;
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
        } else if (tank && a.card->kind == Kind::troop && first != BattleHealer.id &&
                   next == BattleHealer.id && a.stats->move_speed.value_or(60) <= 60 &&
                   a.cost + b.cost <= 10.) {
            // A melee healer needs a front to take the first hits.
            // Match its pace and let the combat forecast price heals
            // from contact, including the case where it never swings.
            kind = Phase::escort;
            gap = 1.25;
            slack = 1.;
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
        double floor_damage = 0.;
        double floor_progress = 0.;

        // While a crown down, count only damage that brings a tower
        // closer to falling. Spending another tower is not a catch-up.
        static double progress(const Result& r) {
            if (r.won > 0) return 12000.;
            if (r.destroyed[1]) return -6000.;
            return r.low[0]-r.nearest[0] + (r.destroyed[0] ? 2400. : 0.);
        }

        void challenge(const Result& hit, double value) {
            contested = std::min(contested,value);
            loss = std::max(loss,hit.loss[1]+hit.exposed);
            fatal |= hit.won < 0;
            floor_damage = std::min(floor_damage,hit.loss[0]);
            floor_progress = std::min(floor_progress,progress(hit));
        }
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
        Estimate result{r, base, base, r.loss[1]+r.exposed, r.won < 0, r.loss[0], Estimate::progress(r)};
        const double rate = s1::beam::regen(board);
        auto check = [&](const auto& guard, const contact::Intercept* first = nullptr) {
            auto defended = f;
            if (first) first->add(defended);
            guard.add(defended);
            ++work;
            const auto hit = contact::project(defended, obs, steps);
            const double fee = guard.card->base_cost + (first ? first->card->base_cost : 0.);
            result.challenge(hit,micro.value(hit,cost,fee));
            return hit;
        };
        if (auto guard = contact::intercept(f, r, micro.model, rate)) {
            const auto stopped = check(*guard);
            if (auto other = contact::intercept(f, r, micro.model, rate, guard->card)) {
                check(*other);
                // The attack spans several orders. Use the same
                // affordable second defense as the short search.
                if (auto next = micro.reinforce(*guard,*other,stopped); next && Timer::now() < micro.stop)
                    check(*next,&*guard);
            }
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
            if (id == Miner.id || id == GoblinBarrel.id)
                aim = {t.x - inner, t.y};
            else if (id == Graveyard.id)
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
                                           id == Graveyard.id ? 15. : id == Miner.id ? 15.5 :
                                           id == GoblinBarrel.id ? 13.5 : slow ? 11.5 : 13.;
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

    // A paid interception can end a push, leave a race in progress,
    // or create a counterattack that has to be met before either.
    enum class Stage { neutral, probe, convert, recover, cover };
    Stage stage() const {
        const auto& wave = ledger.assault;
        if (!wave.active(obs.tick) || obs.tick - wave.start < 20)
            return Stage::neutral;
        const auto* tower = board.lanes[wave.side].enemy;
        if (!tower || tower->tower_kind == "king")
            return Stage::neutral;
        const auto* c = find(wave.core);
        if (!c)
            return Stage::neutral;
        bool alive = false;
        for (const auto& u : board.units) {
            if (u.entity->owner != obs.owner) {
                if (s1::lane(u.point) != wave.side && u.point.y < 20. &&
                    u.entity->entity_kind == "character" && u.health >= 600. && u.dps() >= 100.)
                    return Stage::cover;
                continue;
            }
            if (s1::lane(u.point) != wave.side || u.point.y < 10.)
                continue;
            if (wave.core == GoblinBarrel.id || wave.core == Graveyard.id || wave.core == GoblinDrill.id)
                alive |= u.point.y > 20. && u.dps() > 0.;
            else
                alive |= !c->stats.unit.empty() && u.entity->name.starts_with(c->stats.unit);
        }
        if (alive)
            return Stage::convert;
        const int travel = s1::remote(wave.core) ? 95 : 45;
        if (obs.tick < wave.start + travel)
            return Stage::probe;
        return wave.answer ? Stage::recover : Stage::neutral;
    }

    // Buy a real defense for the return wave. Recompute its issue
    // time after the proposed expenditure, including the preview draw.
    struct Cover {
        Order order{};
        double damage = 0.;
    };
    Cover cover(const Option& start, const Result& exposed, const std::array<CardInHand,5>& cards) {
        Cover best{{},exposed.loss[1]};
        if (exposed.loss[1] < 350.)
            return best;
        for (auto b : cards) {
            if (!b.card || b.slot == detail::slot_of(start) || (b.slot < 0 && !start.card) ||
                b.card->kind == Kind::spell || s1::remote(b.card->id) ||
                b.stats->buildings_only.value_or(false) || b.card->id == ElixirCollector.id)
                continue;
            const double issue = std::max(start.card ? 1.25 : 0.,
                                           race.clock.ready(start.cost + b.cost - race.bank));
            if (issue + 1.25 >= exposed.end || issue > exposed.first[1] + .75)
                continue;
            for (int side : {1-ledger.assault.side,ledger.assault.side}) {
                const auto* foe = board.lanes[side].threat;
                if (!foe || foe->point.y > 21. || (foe->flying && b.card->kind != Kind::building &&
                    !b.stats->targets_air.value_or(false)) || Timer::now() >= micro.stop || work >= 34)
                    continue;
                const bool ranged = b.stats->range.value_or(0) >= 3500;
                Point aim = b.card->kind == Kind::building ? Point{side ? 10.5 : 7.5,10.5} :
                    Point{side ? 13.5 : 4.5,ranged ? 8.5 : 11.5};
                if (b.slot >= 0 && obs.hand_slots[b.slot]) {
                    auto cell = s1::nearest(obs,obs.legal_cells(b.slot),{aim.x,aim.y},2.);
                    if (!cell)
                        continue;
                    auto p = s1::cell_position(obs,*cell);
                    aim = {p.x,p.y};
                }
                auto f = micro.initial;
                micro.add(f,start);
                Order stop{b,aim,issue};
                stop.place(f);
                ++work;
                const auto r = contact::project(f,obs,65);
                if (r.won < 0 || r.loss[1] > best.damage)
                    continue;
                if (r.loss[1] < best.damage || (best.order.hand.card && b.cost < best.order.hand.cost))
                    best = {stop,r.loss[1]};
            }
        }
        return best;
    }

    // Estimate the time at which a known rush could be answered
    // after the purchase. The preview draw belongs only to a play.
    bool funded(const Option& a, const std::array<CardInHand,5>& cards) const {
        if (!a.card)
            return true;
        if (!race.threat || race.their_order > 2.5)
            return race.bank - a.cost + race.clock.earn(1.25) >= std::min(2.,ledger.upper);
        const auto* c = race.threat;
        const bool air = c->stats.flying.value_or(false);
        const bool pull = c->stats.buildings_only.value_or(false);
        const double deadline = race.their_order + (s1::remote(c->id) ? 1.5 : 2.5);
        for (auto b : cards) {
            if (!b.card || b.slot == detail::slot_of(a) || s1::remote(b.card->id) ||
                b.cost + a.cost > race.bank + race.clock.earn(deadline))
                continue;
            if (pull && b.card->kind == Kind::building && b.card->id != ElixirCollector.id)
                return true;
            if (b.stats->buildings_only.value_or(false) || (air && !b.stats->targets_air.value_or(false)))
                continue;
            if (b.card->kind == Kind::spell) {
                if (s1::spell_damage(*b.card,*b.stats) >= c->stats.ranked_hitpoints.value_or(500))
                    return true;
            } else if (s1::hit_rate(*b.stats) * b.stats->count.value_or(1) >= 150.)
                return true;
        }
        return false;
    }

    // Compare what the next exchange can actually achieve against
    // standing defenders, a new response, and a refusal to spend.
    int exchange(const std::vector<Evaluation>& bids, Stage phase) {
        if (phase == Stage::neutral || phase == Stage::probe || left < 12. ||
            micro.finish || micro.screen || micro.initial.size() > 24 || Timer::now() >= micro.stop)
            return -1;
        const auto& local = bids.front();
        const auto& move = micro.options[local.index];
        if (local.open.won || micro.waiting.won || local.losing_race || move.intent == Intent::ability ||
            micro.waiting.loss[1] > local.open.loss[1] + 180. || micro.waiting.first[1] <= 3.)
            return -1;
        const auto side = ledger.assault.side;
        if (phase == Stage::recover && mission.anchor == ledger.assault.core)
            mission = {};
        const auto idle = test({}, {}, 65);
        if (idle.fatal)
            return -1;
        const auto cards = hand();
        const auto defense = cover(micro.options[0],idle.open,cards);
        const bool needed = defense.order.hand.card && defense.damage + 350. <= idle.open.loss[1];
        if (needed && move.card) {
            auto play = test(order(move),{},65);
            const auto protect = cover(move,play.open,cards);
            if (protect.damage > defense.damage + 350. && play.open.loss[0] < idle.open.loss[0] +
                protect.damage - defense.damage && !play.open.won && Timer::now() < micro.stop && work < 34) {
                if (!defense.order.time) {
                    const auto* stop = locate(bids,defense.order,2.5);
                    if (!stop || stop->open.loss[1] > local.open.loss[1])
                        return -1;
                    return stop->index;
                }
                return 0;
            }
        }
        if (needed || phase == Stage::cover || micro.waiting.loss[1] > 200. || idle.open.loss[1] > 350.)
            return -1;
        const bool lost = phase == Stage::recover;
        const bool exposed = !funded(move,cards);
        const bool spent = lost && ledger.out_of_cycle(ledger.assault.answer);
        const auto base = move.card ? test(order(move),{},65) : idle;
        // Keep a live defense and avoid restarting into a standing
        // answer when the purchase neither removes it nor scores.
        const bool stop = move.card && race.bank < 9.5 && move.p.y >= 11.5 &&
                          local.open.destroyed[0] <= micro.waiting.destroyed[0] &&
                          (exposed || (spent && detail::lane(move.p) == side && race.bank < 7.)) &&
                          base.open.loss[0] < idle.open.loss[0] + 300. &&
                          base.open.destroyed[0] <= idle.open.destroyed[0] &&
                          base.loss >= idle.loss && local.open.loss[1] >= micro.waiting.loss[1] &&
                          base.open.survivors[0] + .75 >= idle.open.survivors[0];
        if (lost && !spent)
            return stop ? 0 : -1;
        int result = stop ? 0 : -1;
        const auto& original = stop ? idle : base;
        double best = std::max(original.floor_damage,idle.floor_damage);
        std::array<std::array<bool,2>,4> tried{};
        for (const auto& bid : bids) {
            if (work >= 30 || Timer::now() >= micro.stop)
                break;
            const auto& a = micro.options[bid.index];
            const int slot = detail::slot_of(a);
            const int lane = detail::lane(a.p);
            if (!a.card || slot < 0 || tried[slot][lane] || bid.losing_race || bid.open.won < 0 ||
                a.p.y < 11.5 || bid.open.loss[1] > local.open.loss[1] + 100.)
                continue;
            // Match the surviving formation, or switch to a new entry.
            if ((lost || lane != side) && !runner(*a.card) && !s1::siege(a.card->id) &&
                a.stats->ranked_hitpoints.value_or(0) < 1400)
                continue;
            if (bid.open.loss[0] < micro.waiting.loss[0] + 250. && !bid.open.destroyed[0])
                continue;
            if (!funded(a,cards) && !bid.open.won && a.cost > (stop ? 0. : move.cost))
                continue;
            tried[slot][lane] = true;
            const auto buy = test(order(a),{},65);
            if (buy.fatal || buy.loss > std::min(idle.loss,original.loss) + 150. ||
                buy.open.destroyed[0] < original.open.destroyed[0] ||
                buy.open.live[0] > original.open.live[0] + 150. ||
                buy.open.loss[0] < original.open.loss[0] ||
                buy.floor_damage < best + 400. || buy.floor_damage < idle.floor_damage + 150.*a.cost)
                continue;
            result = bid.index;
            best = buy.floor_damage;
        }
        return result;
    }

    int choose(const std::vector<Evaluation>& bids) {
        const int branch = exchange(bids,stage());
        if (branch >= 0) {
            mission = {};
            return branch;
        }
        work = 0;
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
        if (race.bank < 2. || Timer::now() >= micro.stop)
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
        auto timing = [&](const Script& p) {
            return 2. * (p.lane != board.focus) + p.first.time + .15 * p.second.time;
        };
        combat::rank_small(plans.begin(),plans.end(),
                           [&](const auto& a, const auto& b) { return timing(a) < timing(b); });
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

    // Losing a princess changes the opponent's deployment area. Find
    // the most dangerous follow-up in the known hand by playing it
    // against the actual board, including troops already in contact.
    struct Breach {
        const Card* card = nullptr;
        Point p{};
        double issue = 0.;
        void add(Field& field) const {
            contact::deploy(field,*card,card->stats,p,card->base_cost,false,issue);
        }
    };

    Breach danger() const {
        Breach worst;
        double loss = 0.;
        const auto rotation = Rotation::theirs(race);
        for (int side : {0,1}) {
            const auto* target = board.lanes[side].own;
            if (!target || target->tower_kind != "king")
                continue;
            for (const auto& h : rotation.hand) {
                if (!h.card || h.card->kind != Kind::troop || s1::remote(h.card->id))
                    continue;
                const double issue = std::max(.25,race.clock.ready(h.cost-ledger.estimate()));
                if (issue > 2.)
                    continue;
                for (double x : {side ? 9.5 : 8.5,s1::lane_x(side)}) {
                    Point p{x,11.5};
                    if (std::ranges::any_of(micro.initial,[&](const auto& unit) {
                        return unit.building && unit.hp > 0. && unit.p.gap2(p) < 2.25;
                    }))
                        continue;
                    if (Timer::now() >= micro.stop)
                        return {};
                    const Breach drop{h.card,p,issue};
                    auto field = micro.initial;
                    drop.add(field);
                    auto push = contact::project(field,obs,Search::horizon);
                    const double extra = micro.value(micro.waiting,0.) - micro.value(push,0.,h.cost);
                    if (extra > loss && (push.won < 0 || push.loss[1] > micro.waiting.loss[1]+400.)) {
                        worst = drop;
                        loss = extra;
                    }
                }
            }
        }
        return worst;
    }

    // After the reveal we can spend the drawn card, but not the card we
    // just used. Compare a new guard with letting the first order stand.
    double hold_line(const Option& root, const Breach& drop) const {
        auto field = micro.initial;
        micro.add(field,root);
        drop.add(field);
        const auto r = contact::project(field,obs,Search::horizon);
        double best = micro.value(r,root.cost,drop.card->base_cost);
        const double reveal = drop.issue + 1.25;
        for (auto h : hand()) {
            if (!h.card || (h.slot < 0 && !root.card) || h.slot == detail::slot_of(root) ||
                h.card->kind == Kind::spell || s1::remote(h.card->id) ||
                h.stats->buildings_only.value_or(false) || h.card->id == ElixirCollector.id ||
                (drop.card->stats.flying.value_or(false) && !h.stats->targets_air.value_or(false) &&
                 h.card->kind != Kind::building))
                continue;
            const double when = std::max(reveal,race.clock.ready(root.cost+h.cost-race.bank));
            if (when > reveal+1.5 || when+1.25 >= r.end || Timer::now() >= micro.stop)
                continue;
            const bool ranged = h.stats->range.value_or(0) >= 3500;
            const double x = h.card->kind == Kind::building ? (drop.p.x < 9. ? 7.5 : 10.5) : drop.p.x;
            auto after = field;
            Order{h,{x,ranged ? 6.5 : 9.5},when}.place(after);
            auto covered = contact::project(after,obs,Search::horizon);
            best = std::max(best,micro.value(covered,root.cost+h.cost,drop.card->base_cost));
        }
        return best;
    }

    // Choose one first action before seeing whether they reinforce.
    // Minimize the larger opportunity cost across those two decisions.
    int secure(const std::vector<Evaluation>& bids, int selected) const {
        if (micro.finish || micro.screen || micro.initial.size()>24 || micro.waiting.won ||
            Timer::now() >= micro.stop || !std::ranges::any_of(board.lanes,[](const auto& l) {
                return l.own && l.own->tower_kind == "king";
            }))
            return selected;
        const auto drop = danger();
        if (!drop.card)
            return selected;
        struct Route { int index; double ordinary, pushed; };
        std::vector<Route> routes;
        double best = -1.e9, safe = -1.e9;
        for (const auto& bid : bids) {
            const auto& a = micro.options[bid.index];
            if (bid.index != selected && bid.index && (routes.size() >= 7 || bid.losing_race))
                continue;
            const double defend = hold_line(a,drop);
            if (Timer::now() >= micro.stop)
                return selected;
            routes.push_back({bid.index,bid.score,defend});
            best = std::max(best,bid.score);
            safe = std::max(safe,defend);
        }
        auto regret = [&](const Route& r) {return std::max(best-r.ordinary,safe-r.pushed);};
        const auto& current = *std::ranges::find(routes,selected,&Route::index);
        const auto& next = *std::ranges::min_element(routes,{},regret);
        if (next.pushed <= current.pushed || regret(next)+250. >= regret(current))
            return selected;
        return next.index;
    }

    // On a quiet board prefer taking the first exchange under our own
    // towers. Release the initiative as soon as waiting would leak, the
    // opponent spends, or surviving defenders reach the bridge.
    bool invite(const Evaluation& bid) const {
        const auto& a = micro.options[bid.index];
        if (!a.card || bid.draw > 0. || micro.finish || micro.screen || bid.open.won || micro.waiting.won ||
            micro.waiting.loss[1] || micro.waiting.exposed || left <= 20. ||
            race.bank + race.clock.earn(1.25) >= 10. || ledger.upper < 4. ||
            race.bank >= ledger.upper + 2.)
            return false;
        for (const auto& u : micro.initial) {
            if (u.tower || u.hp <= 0.) continue;
            if (!u.own && (!u.building || u.p.y <= 20.)) return false;
            if (u.own && !u.building && u.p.y >= 9. && u.hp >= 350.) return false;
        }
        if (a.card->kind == Kind::spell && !s1::remote(a.card->id)) return false;
        if (runner(*a.card) && race.threat && funded(a,hand())) return false;
        return true;
    }

    // Wait for the ability to answer the next attack. A payment on an
    // empty lane is different from joining a surviving push or forcing
    // an immediate defense. Only count durable allies that can engage.
    bool rebuild(const Evaluation& bid) const {
        const auto& a = micro.options[bid.index];
        if (!a.card || micro.finish || micro.screen || left <= 15. || bid.open.won ||
            micro.waiting.won || race.bank >= 9.5 || micro.waiting.loss[1] > 0. ||
            micro.waiting.exposed > 0. || bid.open.destroyed[0] > micro.waiting.destroyed[0])
            return false;
        double escort = 0.;
        for (const auto& u : micro.initial) {
            if (u.tower || u.hp <= 0.) continue;
            if (!u.own) {
                if (u.p.y <= 19. || (!u.building && u.speed > 0. && u.p.y - 4.*u.speed <= 16.))
                    return false;
            } else if (!u.building && u.p.y >= 11. && (u.p.x >= 9.) == (a.p.x >= 9.)) {
                escort += std::min(u.worth, u.hp / 650.);
            }
        }
        const double liquid = race.bank - a.cost + race.clock.earn(1.5);
        const double need = std::min(4., ledger.estimate());
        if (liquid >= need || (escort >= 1.5 && liquid >= 1.5))
            return false;
        // Keep the ability to punish a depleted opponent and cash in
        // an attack before a new defender could reach the target.
        if (bid.open.first[0] <= 3. && bid.open.loss[0] > micro.waiting.loss[0] + 300.)
            return false;
        return ledger.estimate() >= 3. && (!runner(*a.card) || liquid < 2.75);
    }

    // With one crown to recover and only a few orders left, compare
    // the current line and affordable two-card attacks on the weakest
    // tower. Test the same guards on all lines. Recheck the second
    // order against the live hand after committing the first.
    int chase(const std::vector<Evaluation>& bids, int original) {
        if (lead != -1 || obs.phase != "normal" || left > 26. || left < 4. ||
            micro.finish || micro.waiting.destroyed[0] || micro.waiting.destroyed[1] ||
            micro.waiting.won > 0 || micro.initial.size() > 22 ||
            micro.options[original].intent == Intent::ability)
            return original;
        const auto until = std::min(micro.stop,Timer::now() + std::chrono::milliseconds(2));
        if (Timer::now() >= until) return original;
        std::array<int,cr::hand_size> starts{};
        for (const auto& bid : bids) {
            const auto& a = micro.options[bid.index];
            const int slot = detail::slot_of(a);
            if (slot < 0 || starts[slot] || !a.card || a.card->id == Mirror.id ||
                a.p.y < 12. || (a.card->kind == Kind::building && !s1::siege(a.card->id)))
                continue;
            const auto* tower = board.lanes[detail::lane(a.p)].enemy;
            if (!tower || tower->hitpoints.value_or(10000) > micro.waiting.low[0]+250.)
                continue;
            starts[slot] = bid.index;
        }
        if (starts == std::array<int,cr::hand_size>{}) return original;
        const int steps = std::min(60,int(std::ceil(5.*left)));
        auto score = [&](const Order& a,const Order& b) {
            const auto line = test(a,b,steps);
            return .65*line.floor_progress + .35*Estimate::progress(line.open)
                 - 70.*(a.hand.cost+b.hand.cost);
        };
        double best = std::max(score({},{}),score(order(micro.options[original]),{})) + 350.;
        int pick = original;
        for (int i : starts) {
            if (!i || Timer::now() >= until) continue;
            auto first = order(micro.options[i]);
            double value = score(first,{});
            for (int j : starts) {
                if (!j || i==j || Timer::now() >= until) continue;
                auto next = order(micro.options[j]);
                next.time = std::max(1.25,race.clock.ready(first.hand.cost+next.hand.cost-race.bank));
                if (next.time > 3.5 || next.time+1.25 >= left) continue;
                value = std::max(value,score(first,next));
            }
            if (value > best) {
                pick = i;
                best = value;
            }
        }
        return pick;
    }

    static bool can_stage(const Card& card, double cost, double bank, double remaining) {
        return bank >= 10. && bank-cost >= 5. && remaining >= 20. &&
               card.kind == Kind::troop && !s1::remote(card.id) &&
               !card.stats.buildings_only.value_or(false);
    }

    // With no contact and a full bar, a rear deployment can recover
    // its price before reaching the bridge. Keep a funded answer to
    // the fastest known attack, including the card about to be drawn.
    cr::Action stage_rear() const {
        if (race.bank < 10. || mission.phase != Phase::free || micro.finish || micro.screen ||
            micro.waiting.won || micro.waiting.loss[1] || micro.waiting.exposed ||
            !micro.initial.committed.empty() ||
            std::ranges::any_of(micro.initial,[](const auto& a) { return !a.tower; }))
            return cr::wait();
        const auto cards = hand();
        cr::Action action = cr::wait();
        double cheapest = 6.;
        for (auto h : cards) {
            if (!h.card || h.slot < 0 || !can_stage(*h.card,h.cost,race.bank,left) ||
                !obs.hand_slots[h.slot]) continue;
            const auto cell = s1::nearest(obs,obs.legal_cells(h.slot),
                                          {s1::lane_x(board.focus),1.5},1.5);
            if (!cell) continue;
            const auto p = s1::cell_position(obs,*cell);
            const Option rear{cr::play(h.slot,(*cell)[0],(*cell)[1]),h.card,h.stats,
                              {p.x,p.y},h.cost,Intent::cycle,0.};
            const double walk = (15.-p.y)*50./std::max(30,h.stats->move_speed.value_or(60));
            if (race.clock.ready(h.cost) > walk + 2. || !funded(rear,cards)) continue;
            if (h.cost < cheapest) {
                cheapest = h.cost;
                action = rear.action;
            }
        }
        return action;
    }

    cr::Action decide() {
        auto bids = micro.analyze();
        const auto primary = choose(bids);
        auto selected = secure(bids,primary);
        if (selected == primary) {
            const int attack = chase(bids,selected);
            if (attack != selected) {
                mission = {};
                return micro.options[attack].action;
            }
        }
        auto choice = std::ranges::find(bids, selected, &Evaluation::index);
        if (choice != bids.end() && (invite(*choice) || rebuild(*choice))) {
            mission = {};
            // A combined push can fail the reserve check even when
            // the best independent play still funds a full response.
            const auto& best = bids.front();
            const auto& a = micro.options[best.index];
            if (selected != primary || best.index == selected || !a.card || !runner(*a.card) ||
                best.losing_race || best.open.won < 0 || best.open.loss[1] > micro.waiting.loss[1] ||
                best.open.loss[0] < micro.waiting.loss[0]+300. || !funded(a,hand()) ||
                invite(best) || rebuild(best) || secure(bids,best.index) != best.index)
                return cr::wait();
            selected = best.index;
            choice = bids.begin();
        }
        if (!selected) return stage_rear();
        const auto& original = micro.options[selected].action;
        const auto action = choice == bids.end() ? original : micro.refine(*choice, bids);
        if (selected != primary || !same(original,action))
            mission = {};
        return action;
    }
};

// The first bridge order is paid for but not yet revealed. A second
// legal order can arrive alongside it. Require a gain over both holding
// the card and playing it after the opponent sees the lead.
inline bool can_join(const contact::Order& next, int used, double bank, double reserve) {
    return next.slot != used && next.p.y >= 12. && next.cost + reserve <= bank &&
           next.card->id != Mirror.id && (next.card->kind == Kind::troop || s1::remote(next.card->id));
}

inline cr::Action join_push(const cr::Observation& obs, const contact::History& history,
                            const s1::Ledger& ledger) {
    if (obs.pending_actions.size() != 1) return cr::wait();
    const auto& sent = obs.pending_actions.front();
    if (sent.kind != "play_card" || !sent.hand_slot || !sent.card_id || !sent.target_grid ||
        sent.owner != obs.owner || obs.tick != sent.requested_tick + 5 ||
        sent.expected_execution_tick <= obs.tick + 5) return cr::wait();
    const auto* anchor = find(*sent.card_id);
    const auto cell = *sent.target_grid;
    if (!anchor || anchor->kind != Kind::troop || obs.own_row(cell[1]) < 12 ||
        (anchor->stats.ranked_hitpoints.value_or(0) < 700 && !runner(*anchor))) return cr::wait();
    const double bank = obs.effective_elixir.value_or(0.);
    const double reserve = std::min(3.,ledger.estimate());
    if (bank < 1. + reserve) return cr::wait();
    const auto deadline = Timer::now() + std::chrono::milliseconds(4);
    auto field = contact::observe(obs,history);
    if (field.size() > 22) return cr::wait();
    const Point p{cell[0]+.5,obs.own_row(cell[1])+.5};
    contact::deploy(field,*anchor,anchor->stats,p,sent.effective_cost.value_or(anchor->base_cost),true,-.25);
    const s1::Board board(obs);
    const std::vector<Option> options{{cr::wait(),nullptr,nullptr,{},0.,Intent::wait,0.}};
    Search check{board,obs,ledger,field,options,deadline,{},{}};
    const auto idle = check.evaluate(0);
    if (idle.open.won || idle.open.loss[1] > 0. || idle.open.exposed > 0.) return cr::wait();
    const double delay = .25 * std::ceil((sent.expected_execution_tick-obs.tick)/5.);
    double now = idle.exchange, later = idle.exchange;
    cr::Action best = cr::wait();
    for (const auto& next : contact::orders(obs,field,true)) {
        if (!can_join(next,*sent.hand_slot,bank,reserve)) continue;
        const Option support{cr::play(next.slot,next.cell[0],next.cell[1]),next.card,next.stats,next.p,
                             next.cost,s1::remote(next.card->id) ? Intent::remote : Intent::support,0.};
        for (const double at : {0.,delay}) {
            if (check.expired()) return cr::wait();
            auto line = field;
            check.add(line,support,at);
            Evaluation e;
            e.open = contact::project(line,obs,Search::horizon);
            if (e.open.won < 0 || e.open.loss[1] || e.open.exposed ||
                e.open.loss[0] < idle.open.loss[0] + 300.) continue;
            const double gain = check.defend(support,line,e);
            if (at > 0.) later = std::max(later,gain);
            else if (gain > now) {
                best = support.action;
                now = gain;
            }
        }
    }
    return !check.expired() && now > later+250. && now > idle.exchange+450. ? best : cr::wait();
}
} // namespace plans
