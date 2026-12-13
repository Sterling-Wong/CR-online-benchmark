#pragma once
#include "world.hpp"

namespace strategy {

enum class Goal { protect, pressure, counterpush, rotate, close, exploit };

struct Agenda {
    Goal goal;
    int lane, roots, finalists, pairs;
    std::vector<Request> tasks;
};

// Select the race, then ask for deployments. Every frame may reverse the
// plan if the other lane breaks, a counter is revealed or a tower falls.
inline Agenda allocate(const World& w, const ValueHead& v, bool finish, bool screen) {
    const bool urgent = screen || v.deadline <= 6. || v.danger >= 1.5;
    const bool backed = w.board.lanes[v.target].support >= 1.;
    const bool cycle = !backed && v.opportunity < 1. && w.race.bank < 8.5 && v.access > .25;
    Goal goal = finish ? Goal::close : urgent ? Goal::protect :
                v.window.card ? Goal::exploit : backed ? Goal::counterpush :
                cycle ? Goal::rotate : Goal::pressure;
    const int lane = goal == Goal::protect ? v.flank : v.target;
    const bool crowded = w.field.size() > 20;
    Agenda a{goal, lane, crowded ? 12 : urgent ? 21 : 17, crowded ? 3 : 5,
             crowded ? 2 : urgent ? 5 : 9, {}};
    if (goal == Goal::exploit) {
        a.tasks.push_back({Task::attack,v.window.lane,3,v.window.card->id});
        if (!crowded) { a.roots = 19; a.pairs = 7; }
    }
    if (urgent) a.tasks.push_back({Task::defend, v.flank, 7});
    if (w.board.lanes[1-v.flank].threat) a.tasks.push_back({Task::defend, 1-v.flank, 3});
    if (w.board.lanes[v.flank].threat) {
        if (!urgent) a.tasks.push_back({Task::defend, v.flank, 3});
        a.tasks.push_back({Task::defend, v.flank, 1, 0, Method::conserve});
        const auto* threat = w.board.lanes[v.flank].threat->stats;
        if (threat && threat->buildings_only.value_or(false))
            a.tasks.push_back({Task::defend, v.flank, 1, 0, Method::lure});
    }
    if (cycle) a.tasks.push_back({Task::cycle, v.target, 3});
    a.tasks.push_back({backed ? Task::counter : Task::attack, v.target, urgent ? 3 : 6});
    a.tasks.push_back({Task::micro, lane, urgent ? 5 : 3});
    a.tasks.push_back({Task::attack, 1-v.target, v.risk > .5 ? 4 : 2});
    if (!urgent && !cycle) a.tasks.push_back({Task::cycle, 1-v.target, 2});
    for (int side : {v.target,1-v.target}) {
        if (plans::detail::opens(w.board,side))
            a.tasks.push_back({Task::attack,side,1,0,Method::pocket});
        for (auto method : {Method::bridge, Method::remote, Method::siege, Method::support})
            a.tasks.push_back({Task::attack,side,1,0,method});
    }
    a.tasks.push_back({Task::attack,v.target,1,0,Method::spell});
    return a;
}

struct Line {
    plans::Evaluation local;
    double worth;
    Contingency next{};
    std::optional<double> forecast{};
    double extra = 0.;
};

// Do not award a continuation merely for improving on a weak first
// move. Compare complete lines to holding at the same clock, or keep the
// short evaluation for everyone if a forecast was interrupted.
inline void compare(std::vector<Line>& lines, int count) {
    const Line* wait = nullptr;
    for (int i=0; i<count; ++i) {
        if (!lines[i].forecast) return;
        if (!lines[i].local.index) wait = &lines[i];
    }
    if (!wait) return;
    for (int i=0; i<count; ++i) {
        auto& line = lines[i];
        if (!line.local.index || line.local.losing_race || line.local.open.won || wait->local.open.won)
            continue;
        const double short_edge = line.local.exchange - wait->local.exchange;
        const double long_edge = *line.forecast + line.extra - *wait->forecast;
        line.worth += std::clamp(.48*(long_edge-short_edge),-950.,950.);
    }
}

struct Planner {
    const World& w;
    Contingency& policy;
    Timer::time_point stop;
    Plan plan{};
    const cr::Observation& o = w.obs;

    // Compare a follow-up and stopping after the first order under the
    // same opposition. The second order is shared until a reply is public.
    void extend(Line& line, plans::Search& micro, const ValueHead& v, int& budget) const {
        const auto& root = micro.options[line.local.index];
        if (line.local.open.won || line.local.losing_race) {
            line.forecast = line.local.exchange;
            return;
        }
        const int side = root.p.x >= 9.;
        const auto& lane = w.board.lanes[side];
        contact::Field start = w.field;
        micro.add(start,root);
        const int steps = 65;
        const auto baseline = contact::project(start,o,steps);
        ++micro.work;
        if (micro.expired()) return;
        const auto guard = contact::intercept(start,baseline,micro.model,s1::beam::regen(w.board));
        const double hold = v.future(baseline,root.cost,0.);
        double defended = hold;
        if (guard) {
            auto defense = start;
            guard->add(defense);
            const auto stopped = contact::project(defense,o,steps);
            ++micro.work;
            defended = v.future(stopped,root.cost,guard->card->base_cost);
        }
        const double weight = guard ? .8 - .4*v.risk : 0.;
        line.forecast = std::lerp(hold, std::min(hold,defended), weight);
        if (!root.card || baseline.won || budget <= 0) return;
        // A cheap cycle into a push cannot also supply the blocker
        // against a known, immediately affordable counterattack.
        if (root.intent == Intent::cycle && w.race.threat && w.race.their_order <= 1. &&
            w.race.bank - root.cost <= v.reserve && !lane.threat && lane.support < 1.) return;
        const double reveal = guard ? guard->delay + 1.25 : 0.;
        // The preview enters the vacated slot only after a real card play.
        // Its estimated position must be re-requested from a future mask.
        std::vector<Option> later;
        if (const auto* draw = w.race.preview; draw && draw->id != Mirror.id &&
            draw->id != root.card->id && (plans::runner(*draw) || draw->kind == Kind::troop)) {
            contact::Point p{s1::lane_x(side), plans::runner(*draw) ? 14.5 : 11.5};
            if (s1::remote(draw->id) && lane.enemy && lane.enemy->position) {
                auto aim = s1::position(o,*lane.enemy->position);
                p = {aim.x,aim.y};
            }
            later.push_back({cr::wait(),draw,&draw->stats,p,double(draw->base_cost),Intent::support,0.});
        }
        for (const auto& a : micro.options) {
            if (!a.card || plans::detail::slot_of(a) == plans::detail::slot_of(root) ||
                a.card->id == root.card->id || (a.p.x >= 9.) != side ||
                (a.card->kind == Kind::building && !s1::remote(a.card->id)) ||
                std::ranges::any_of(later, [&](const Option& b) { return b.card == a.card; })) continue;
            later.push_back(a);
        }
        // Keep a switch of lane available against a committed defender.
        if (guard) {
            auto switch_lane = std::ranges::find_if(micro.options,[&](const Option& a) {
                return a.card && plans::runner(*a.card) && a.card->id != root.card->id &&
                       plans::detail::slot_of(a) != plans::detail::slot_of(root) &&
                       (a.p.x >= 9.) != side && a.p.y >= 13.;
            });
            if (switch_lane != micro.options.end())
                later.insert(later.begin() + std::min<std::size_t>(1,later.size()),*switch_lane);
        }
        double common = 0., best_open = 0., best_blocked = 0.;
        Plan unopposed, opposed;
        int tried = 0;
        for (const auto& b : later) {
            if (budget <= 0 || tried == 3 || micro.expired()) break;
            const double paid = root.cost + b.cost;
            const double at = std::max(1.25, w.race.clock.ready(paid-w.race.bank));
            if (at > 5. || (w.remaining < at + 1. && w.lead != 0)) continue;
            --budget;
            ++tried;
            auto next = start;
            micro.add(next,b,at);
            const auto open = contact::project(next,o,steps);
            ++micro.work;
            const double debt = std::max(0., v.reserve + paid - w.race.bank - w.race.clock.earn(at+1.));
            const double fee = 100.*at + 180.*debt;
            double gain = v.future(open,paid,0.) - hold - fee;
            if (open.won < 0 || open.destroyed[1] > baseline.destroyed[1]) gain = -1.e8;
            // An unopposed first move can still draw a response to the second.
            if (!guard && gain > 0.) {
                if (auto reply = contact::intercept(next,open,micro.model,s1::beam::regen(w.board))) {
                    if (micro.expired()) break;
                    reply->add(next);
                    const auto stopped = contact::project(next,o,steps);
                    ++micro.work;
                    const double after = v.future(stopped,paid,reply->card->base_cost) - hold - fee;
                    gain = std::lerp(gain,std::min(gain,after),.8-.4*v.risk);
                }
            }
            double blocked = gain;
            if (guard) {
                if (micro.expired()) break;
                guard->add(next);
                const auto stopped = contact::project(next,o,steps);
                ++micro.work;
                blocked = stopped.won < 0 ? -1.e8 :
                    v.future(stopped,paid,guard->card->base_cost) - defended - fee;
            }
            const int due = o.tick + int(std::round(20.*at));
            const Plan follow{b.intent == Intent::guard ? Task::defend : Task::attack,
                              int(b.p.x >= 9.),due,due+45,w.lead,w.enemy.plays,b.card->id,b.cost};
            if (guard && at >= reveal) {
                // Both branches may stop for zero incremental value.
                if (gain > best_open) { best_open = gain; unopposed = follow; }
                if (blocked > best_blocked) { best_blocked = blocked; opposed = follow; }
            } else {
                const double shared = std::lerp(gain,blocked,weight);
                if (shared > common && shared >= 160.) {
                    common = shared;
                    line.next = {follow};
                }
            }
        }
        const double conditional = std::lerp(best_open,best_blocked,weight);
        if (guard && conditional > common && conditional >= 160.) {
            line.next = {unopposed,opposed,guard->card->id,
                         o.tick + int(std::ceil(20.*reveal)),w.enemy.plays};
            common = conditional;
        }
        line.extra = std::min(1800., common);
    }

    double strategic(const plans::Evaluation& e, const Option& a, const ValueHead& v,
                     const Agenda& agenda, const contact::Result& idle) const {
        const auto& r = e.open;
        double value = e.score;
        // A building unable to hit a free-targeting flyer is not a
        // reliable interception. Do not spend it solely on the predicted lure.
        if (a.card && a.card->kind == Kind::building && !s1::siege(a.card->id) &&
            !s1::remote(a.card->id) && !a.stats->targets_air.value_or(false) && w.race.bank < 9. &&
            std::ranges::any_of(w.board.lanes, [](const auto& l){return l.threat;}) &&
            std::ranges::none_of(w.board.lanes, [](const auto& l){
                return l.threat && (!l.threat->flying ||
                       (l.threat->stats && l.threat->stats->buildings_only.value_or(false)));
            })) return -1.e8;
        if (r.won) return value;
        const bool covered = r.loss[1]+100. < idle.loss[1] || r.destroyed[1]<idle.destroyed[1];
        const int side = a.p.x >= 9.;
        const bool forward = a.card && (plans::runner(*a.card) || a.intent == Intent::siege);
        const double free = w.race.bank + w.race.clock.earn(1.5) - a.cost;
        if (agenda.goal == Goal::protect)
            value += .42*(idle.loss[1]-r.loss[1]) + 1100.*(idle.destroyed[1]-r.destroyed[1]);
        if (a.card && !covered && a.intent != Intent::guard) {
            const double debt = std::max(0.,v.reserve-free);
            value -= 180.*(1.-v.risk)*debt;
            if (agenda.goal == Goal::exploit && a.card == v.window.card && side == v.window.lane &&
                a.p.y >= 12. && r.loss[1] <= idle.loss[1]+100. && r.destroyed[1] <= idle.destroyed[1]) {
                // A window is perishable. Require projected progress, and
                // cap the premium so a losing exchange can still be refused.
                const double damage = std::max(0.,r.loss[0]-idle.loss[0]);
                value += std::min(1050., std::min(.65*damage,260.*v.window.edge));
            }
            if (forward && side == v.target)
                value += 65. * std::clamp(v.opportunity,-2.,3.) + 120.*v.risk;
            // Prefer taking the window immediately over cycling into
            // exactly the same attack when a cheap defense stays funded.
            if ((agenda.goal == Goal::pressure || agenda.goal == Goal::rotate) && forward && side == v.target &&
                a.p.y >= 13. && free >= 2.5 && r.loss[0] > idle.loss[0] + 150.)
                value += std::min(450., .24*(r.loss[0] - idle.loss[0]));
            if (agenda.goal == Goal::counterpush && side == v.target && a.p.y >= 11.)
                value += 100.;
            if (agenda.goal == Goal::rotate && a.cost <= 2. && w.race.preview == v.win_card)
                value += 190.;
            if (v.win_card && v.access < 5. && a.card != v.win_card) {
                const double delay = w.race.return_time(*v.win_card,a) - v.access;
                value -= 65.*std::clamp(delay,0.,4.);
            }
        }
        if (plan.next && !covered) {
            if (a.card && a.card->id == plan.next && side == plan.lane && o.tick >= plan.due)
                value += 265.;
            else if (o.tick < plan.due && a.cost + plan.cost >
                     w.race.bank + w.race.clock.earn(.05*(plan.due-o.tick)))
                value -= 330.;
        }
        return value;
    }

    cr::Action decide(s1::Screen& screen, const contact::History& history) {
        if (w.race.bank < 1.) return cr::wait();
        if (!o.pending_actions.empty()) {
            auto save = contact::in_transit(o,history,w.enemy.estimate());
            if (!std::holds_alternative<cr::Wait>(save)) policy = {};
            return save;
        }
        const auto idle = contact::project(w.field,o,plans::Search::horizon);
        const ValueHead v(w,idle);
        plan = policy.observe(w,v);
        const auto tactical = s1::candidates(w.board,w.enemy);
        auto finish = s1::finish::choose(w.board,w.enemy,tactical,history);
        if (o.phase == "normal" && w.remaining <= 6.) {
            const auto chase = s1::forecast::last_chance(w.board,tactical);
            if (!std::holds_alternative<cr::Wait>(chase)) finish = chase;
        }
        if (!tactical.empty() && tactical.front().score >= 90.) finish = tactical.front().action;
        const auto block = screen.block(w.board);
        const auto agenda = allocate(w,v,finish.has_value(),block.has_value());
        auto requests = agenda.tasks;
        if (plan.next) requests.insert(requests.begin(),{plan.task,plan.lane,2});
        const auto options = generate(w.board,w.field,tactical,requests,block,finish,plan.next,plan.lane);
        if (options.size() <= 1) return cr::wait();
        plans::Search micro{w.board,o,w.enemy,w.field,options,stop,block,finish};
        std::vector<Line> lines;
        for (int i=0; i<int(options.size()) && i<=agenda.roots; ++i) {
            if (i>1 && (micro.expired() || micro.work >= 58)) break;
            auto e = micro.evaluate(i);
            if (!i) micro.idle = e.score;
            lines.push_back({e,strategic(e,options[i],v,agenda,idle)});
        }
        auto better = [](const Line& a,const Line& b) { return a.worth > b.worth; };
        std::ranges::stable_sort(lines,better);
        // Keep waiting as a reference in every attack race.
        const int count = std::min(agenda.finalists,int(lines.size()));
        auto wait = std::ranges::find_if(lines,[](const Line& l){return !l.local.index;});
        if (wait >= lines.begin()+count) std::iter_swap(wait,lines.begin()+count-1);
        if (w.race.threat && w.race.their_order <= 2.5) {
            std::vector<double> danger;
            for (int i=0; i<count && !micro.expired(); ++i)
                danger.push_back(micro.counter(lines[i].local));
            if (int(danger.size()) == count) {
                for (int i=0; i<count; ++i) lines[i].worth += (1.25-.5*v.risk)*danger[i];
            } else {
                for (int i=0; i<count; ++i) lines[i].local.losing_race = false;
            }
        }
        if (!micro.expired()) {
            auto& hold = *std::ranges::find_if(lines,[](const Line& l){return !l.local.index;});
            hold.worth += micro.bank_for_defense();
        }
        int budget = agenda.pairs;
        int left = count-1;
        for (int i=0; i<count && !micro.expired(); ++i) {
            int quota = lines[i].local.index ? std::min(3,(budget+left-1)/left) : 0;
            if (lines[i].local.index) --left;
            int available = quota;
            extend(lines[i],micro,v,available);
            budget -= quota-available;
        }
        compare(lines,count);
        const auto& winner = *std::max_element(lines.begin(),lines.begin()+count,
            [](const Line& a,const Line& b){return a.worth<b.worth;});
        const auto& selected = options[winner.local.index];
        if (winner.local.index) policy = winner.next;
        return selected.action;
    }
};
} // namespace strategy
