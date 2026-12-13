#pragma once
#include "search.hpp"

namespace plans {

// Store obligations, never a stale action, slot, entity or mask.
enum class Phase { free, muster, cover, convert };

struct Mission {
    Phase phase = Phase::free;
    cr::Id card = 0;
    int lane = 0, due = 0, expires = 0, revealed = 0;
    int lead = 0;
    double reserve = 0.;
    bool live(int tick, int crowns) const {
        return phase != Phase::free && tick <= expires && lead == crowns;
    }
};

// An attack cycle buys the core and the four intervening cards that
// bring it back. Use the cheapest legal cycle as an optimistic clock.
// Unknown opposing slots contribute a cost, never a playable card.
struct Route {
    double cycle = 0., hit = 0., core = 0., flight = 0.;
    cr::Id id = 0;

    void consider(const Card* c) {
        if (!c || c->id == Mirror.id)
            return;
        const auto& s = c->stats;
        const bool direct = s1::remote(c->id), siege = s1::siege(c->id);
        const bool troop = c->kind == Kind::troop;
        if (!runner(*c) && !siege && !troop)
            return;
        double burst = direct ? 650. : std::clamp(s1::hit_rate(s) * std::min(3, s.count.value_or(1)) *
                       (runner(*c) || siege ? 3. : 1.4), 160., 1450.);
        if (burst / (c->base_cost + 5.) > hit / (core + 5.)) {
            hit = burst;
            core = c->base_cost;
            flight = direct ? 3.5 : siege ? 5. : 2. + 450. / std::max(30, s.move_speed.value_or(60));
            id = c->id;
        }
    }

    explicit Route(const std::vector<const Card*>& cards) {
        for (auto* c : cards)
            consider(c);
        if (!id) {
            hit = 650.;
            core = 4.;
            flight = 7.;
        }
        std::array<double, 8> cost;
        cost.fill(100.);
        double chip = 0.;
        int n = 0;
        for (auto* c : cards) {
            if (!c || c->id == id || n == 8)
                continue;
            cost[n++] = c->base_cost;
            chip = std::max(chip, double(c->ranked_crown_damage));
        }
        while (n < 7)
            cost[n++] = 3.;
        std::ranges::sort(cost);
        for (int i = 0; i < 4; ++i)
            cycle += cost[i];
        cycle += core;
        hit += chip;
    }

    double turns(double hp, double resources, double access, const Timeline& time) const {
        const double further = std::max(0., hp / hit - 1.);
        const double buy = std::max(access, time.ready(core - resources));
        const double bill = core + further * cycle;
        return std::max(buy + further * 6.25, time.ready(bill - resources)) + flight;
    }
};

struct Campaign {
    Search& micro;
    Mission& mission;
    const cr::Observation& obs = micro.obs;
    const s1::Board& board = micro.board;
    const Race& race = micro.race;
    const s1::Ledger& ledger = micro.ledger;
    int lead = 0;
    double left = .001 * obs.remaining_ms.value_or(180000);
    int target = board.focus;
    Route us, them;

    static std::vector<const Card*> deck(const Search& m, bool ours) {
        std::vector<const Card*> out;
        if (ours) {
            for (auto id : m.obs.own_player().deck)
                out.push_back(find(id));
        } else {
            for (auto [id, _] : m.ledger.seen)
                out.push_back(find(id));
        }
        return out;
    }

    Campaign(Search& search, Mission& memory) : micro(search), mission(memory),
        us(deck(search, true)), them(deck(search, false)) {
        for (const auto& player : obs.players)
            lead += player.owner == obs.owner ? player.crowns : -player.crowns;
        if (!mission.live(obs.tick, lead))
            mission = {};
        if (mission.phase == Phase::convert || mission.phase == Phase::muster)
            target = mission.lane;
    }

    // Compare the race after the exchange, with a crown lead at 180s
    // and the lowest living tower at 300s as separate win conditions.
    double margin(const Result& r, const Rotation& ours, const Rotation& theirs) const {
        if (r.won)
            return r.won * (300. - r.end);
        const int crowns = lead + r.destroyed[0] - r.destroyed[1];
        const Timeline next{race.clock.elapsed + r.end};
        auto reach = [&](Rotation hand, const Route& path, int side) {
            hand.wait_until(r.end);
            const double liquid = hand.bank + .7 * r.survivors[1-side] + .3 * r.pressure[1-side];
            const double ready = hand.ready(find(path.id));
            // A broken or partial rotation cannot name a draw.
            const double access = ready < 100. ? std::max(0., ready - r.end) : 0.;
            const double hp = r.live[side] - (side ? r.exposed : 0.);
            return path.turns(std::max(1., hp), liquid, access, next);
        };
        const double a = reach(ours, us, 0);
        const double b = reach(theirs, them, 1);
        const double remaining = left - r.end;
        if (obs.phase == "normal" && crowns != 0) {
            const double chase = crowns > 0 ? b : a;
            if (chase > remaining)
                return std::copysign(130. + std::min(60., chase - remaining), crowns);
        }
        const double ahead = std::clamp(b - a, -60., 60.) + crowns * 65.;
        if (obs.phase != "overtime" || remaining > std::min(a, b))
            return ahead;
        return (r.live[1] - r.exposed - r.live[0]) / 40.;
    }

    struct Move {
        const Card* card = nullptr;
        const Stats* stats = nullptr;
        double cost = 0.;
        Point at{};
        double issue = 0.;
        bool attack = false;
    };

    struct Line {
        int first = 0;
        Move next{};
        double floor = -1.e9, open = -1.e9;
        bool safe = false;
    };

    struct Threat {
        int side = -1;
        const contact::Piece* body = nullptr;
        double crossing = 100.;
    };

    Threat threat() const {
        Threat result;
        for (const auto& a : micro.initial) {
            if (a.own || a.building || a.speed < .1 || a.hp < 800. || a.damage < 80. ||
                a.p.y < 8. || a.p.y > 28. || (a.hp < 2000. && a.damage < 450. && !a.structures))
                continue;
            const double at = a.ready + std::max(0., a.p.y - 14.) / a.speed;
            if (at < result.crossing)
                result = {int(a.p.x >= 9.), &a, at};
        }
        return result;
    }

    // Build the second order from the hand that will exist after the
    // first order clears. The preview is never available after waiting.
    Move continuation(const Option& first, const Threat& danger, bool attack, int side) const {
        Move best;
        double strength = 0.;
        auto offer = [&](const Card* c, const Stats* stats, double cost) {
            if (!c || !stats || c->id == Mirror.id || c->id == ElixirCollector.id ||
                (first.card && c->id == first.card->id))
                return;
            const auto& s = *stats;
            double when = std::max(first.card ? 1.25 : .5, race.clock.ready(first.cost + cost - race.bank));
            double power = 0.;
            const double x = s1::lane_x(side);
            Point p{x, 14.5};
            if (attack) {
                if (!runner(*c) && !s1::siege(c->id) && c->id != us.id)
                    return;
                if (s1::remote(c->id)) {
                    const auto* t = board.lanes[side].enemy;
                    if (!t || !t->position)
                        return;
                    const auto q = s1::position(obs,*t->position);
                    p = {q.x + (side ? 1. : -1.), q.y};
                }
                power = (c->id == us.id ? 2. : 1.) / (1. + when);
                if (first.card && first.p.y < 11.)
                    when = std::max(when, 3.);
            } else {
                const auto* foe = danger.body;
                const bool building = c->kind == Kind::building;
                if (!foe || c->kind == Kind::spell || s1::remote(c->id) ||
                    (!building && s.buildings_only.value_or(false)) ||
                    (foe->air && !s.targets_air.value_or(false) && !(building && foe->structures)))
                    return;
                const double impact = foe->air && !s.targets_air.value_or(false) ? 0. :
                    s1::hit_rate(s) * std::min(4, s.count.value_or(1));
                power = (impact + (building && foe->structures ? 350. : 0.) +
                         std::min(180., .06 * s.ranked_hitpoints.value_or(0))) / (cost + 1.);
                if (building)
                    p = {side ? 10.5 : 7.5, 10.5};
                else
                    p = {x + (side ? -1. : 1.), s.range.value_or(0) >= 3500 ? 8.5 : 11.5};
                const double close = danger.crossing - (building ? 1. : 1.75);
                if (when > std::max(1.5, close + 1.5))
                    return;
                when = std::max(when, .25 * std::floor(4. * close));
            }
            if (when <= (attack ? 4.5 : 7.) && power > strength) {
                best = {c, stats, cost, p, when, attack};
                strength = power;
            }
        };
        for (int i = 0; i < cr::hand_size; ++i) {
            const auto& p = obs.placements[i];
            if (!p || i == detail::slot_of(first))
                continue;
            const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
            if (const auto* c = find(id)) {
                const auto* s = find_stats(id, p->form_code.value_or(0));
                offer(c, s ? s : &c->stats, p->effective_cost.value_or(c->base_cost));
            }
        }
        if (first.card && race.preview)
            offer(race.preview, &race.preview->stats, race.preview->base_cost);
        return best;
    }

    double acceptable = 0.;
    int conceded = 0;
    Line trial(int index, const Move& next) {
        const auto& order = micro.options[index];
        auto field = micro.initial;
        micro.add(field, order);
        if (next.card)
            contact::deploy(field, *next.card, *next.stats, next.at, next.cost, true, next.issue);
        const auto run = [&](const Field& f) {
            ++micro.work;
            return contact::project(f, obs, 70);
        };
        const auto idle = run(field);
        auto ours = Rotation::ours(race);
        auto theirs = Rotation::theirs(race);
        auto spend = [](Rotation& hand, const Card* card, double time, double cost) {
            hand.wait_until(time);
            if (card)
                for (int i = 0; i < 4; ++i)
                    if (hand.hand[i].card && hand.hand[i].card->id == card->id) {
                        hand.hand[i].cost = cost;
                        hand.play(i);
                        return;
                    }
            // Skills and proxy defenders consume resources without
            // revealing a slot in the projected rotation.
            hand.bank = std::max(0., hand.bank - cost);
        };
        spend(ours, order.card, 0., order.cost);
        spend(ours, next.card, next.issue, next.cost);
        Line line{index, next};
        line.floor = line.open = margin(idle, ours, theirs);
        line.safe = idle.won > 0 || (idle.won == 0 && idle.destroyed[1] <= conceded &&
                    idle.loss[1] + idle.exposed <= acceptable);
        auto contest = [&](const Field& f, const Card& card, double when) {
            const auto r = run(f);
            auto response = theirs;
            spend(response, &card, when, card.base_cost);
            line.floor = std::min(line.floor, margin(r, ours, response));
            line.safe &= r.won >= 0;
        };
        const double rate = s1::beam::regen(board);
        if (auto guard = contact::intercept(field, idle, micro.model, rate)) {
            auto f = field;
            guard->add(f);
            contest(f, *guard->card, guard->delay);
        }
        if (race.threat && race.their_order <= 2.5) {
            const auto& c = *race.threat;
            int side = 0;
            const auto hp = [&](int s) {
                const auto* t = board.lanes[s].own;
                return t ? t->hitpoints.value_or(5000) : 5000;
            };
            if (hp(1) < hp(0))
                side = 1;
            const auto* t = board.lanes[side].own;
            Point p{s1::lane_x(side), 17.5};
            if (s1::remote(c.id) && t && t->position) {
                const auto q = s1::position(obs, *t->position);
                p = {q.x, q.y};
            }
            auto f = field;
            contact::deploy(f, c, c.stats, p, c.base_cost, false, std::max(.25, race.their_order));
            contest(f, c, std::max(.25, race.their_order));
        }
        return line;
    }

    // A commitment survives across observations, but the tactical layer
    // can revoke it on a new threat, an intercepted push or a missed draw.
    int execute(const std::vector<Evaluation>& bids, const Threat& danger) {
        if (mission.phase == Phase::free)
            return -1;
        const bool push = mission.phase == Phase::convert || mission.phase == Phase::muster;
        if (push && (micro.waiting.loss[1] > 300. || danger.body ||
                     (ledger.plays != mission.revealed && ledger.estimate() >= 2.)))
            return -1;
        if (!push && (!danger.body || danger.side != mission.lane))
            return -1;
        // A booked deployment is conditional. Waiting must still leave a
        // legal card in hand and enough income to release before expiry.
        const double remaining = .05 * (mission.due - obs.tick);
        if (std::ranges::find(obs.own_player().hand, mission.card) == obs.own_player().hand.end() ||
            race.clock.ready(mission.reserve - race.bank) > std::max(0., remaining) + .25)
            return -1;
        if (remaining > 0. && micro.waiting.first[1] > remaining + 2.25 && race.bank < 9.8)
            return 0;
        for (const auto& e : bids) {
            const auto& a = micro.options[e.index];
            if (!a.card || a.card->id != mission.card || int(a.p.x >= 9.) != mission.lane ||
                e.losing_race || e.open.won < 0 || e.open.destroyed[1] > bids[0].open.destroyed[1])
                continue;
            if (push && (a.p.y < 12. || (ledger.plays != mission.revealed && e.open.loss[0] < 350.)))
                continue;
            if (push && e.exchange < bids[0].exchange - 550.)
                continue;
            if (!push && (a.p.y > 14. || e.open.loss[1] > bids[0].open.loss[1] + 250.))
                continue;
            return e.index;
        }
        return -1;
    }

    enum class Aim { hold_lead, break_through, counter, build, race };
    Aim aim = Aim::build;
    void plan() {
        const auto incoming = threat();
        if (lead > 0 && left < 45.)
            aim = Aim::hold_lead;
        else if (lead < 0 && left < 45.)
            aim = Aim::race;
        else if (incoming.body || board.lanes[0].danger + board.lanes[1].danger > 1.)
            aim = Aim::counter;
        else if (board.lanes[target].support >= 1. || ledger.estimate() < 2.)
            aim = Aim::break_through;
    }

    int choose(const std::vector<Evaluation>& bids) {
        const auto& local = bids.front();
        if (micro.finish || micro.screen || local.open.won || micro.waiting.won ||
            left < 10. || obs.own_player().deck.size() != 8) {
            mission = {};
            return local.index;
        }
        const auto danger = threat();
        const int follow = execute(bids, danger);
        if (follow >= 0) {
            if (follow)
                mission = {};
            return follow;
        }
        mission = {};
        target = board.focus;
        if (micro.initial.size() > 24 || micro.expired() || micro.waiting.first[1] < 2.)
            return local.index;

        const bool behind = lead < 0 || (!lead && micro.waiting.low[1] + 700. < micro.waiting.low[0]);
        const bool protect = aim == Aim::hold_lead;
        const bool exchange = aim == Aim::counter || danger.body || micro.waiting.loss[1] >= 300.;
        const bool support = board.lanes[target].support >= 1.;
        if (!exchange && !support && race.bank < 5. && !behind && aim != Aim::break_through)
            return local.index;

        // Keep one implementation of each first card and a separate
        // hold plan. The tactical order breaks ties between placements.
        std::vector<int> starts{local.index};
        if (local.index)
            starts.push_back(0);
        for (const auto& e : bids) {
            const auto& a = micro.options[e.index];
            if (e.losing_race || !a.card || e.open.won < 0 || e.open.destroyed[1] > local.open.destroyed[1])
                continue;
            if (std::ranges::any_of(starts, [&](int i){return micro.options[i].card == a.card;}))
                continue;
            if (exchange && e.open.loss[1] > local.open.loss[1] + 600. && a.intent != Intent::guard)
                continue;
            starts.push_back(e.index);
            if (starts.size() == 5)
                break;
        }
        // Retain the immediate rescue unless a competing route also
        // saves the tower. Selling chip is allowed within the margin.
        acceptable = local.open.loss[1] + local.open.exposed + (behind ? 700. : protect ? 120. : 380.);
        conceded = local.open.destroyed[1];
        Line best = trial(local.index, {});
        const double local_floor = best.floor;
        const auto better = [&](const Line& a, const Line& b) {
            if (a.safe != b.safe)
                return a.safe;
            if (behind && !protect && a.floor > -120. && b.floor > -120. &&
                std::abs(a.floor - b.floor) < 5.)
                return a.open > b.open + 1.;
            return a.floor > b.floor + 1.;
        };
        for (int i : starts) {
            if (micro.expired())
                break;
            const auto& a = micro.options[i];
            if (a.intent == Intent::ability)
                continue;
            if (i != local.index && (danger.body || protect || aim == Aim::race)) {
                const auto alone = trial(i, {});
                if (better(alone, best))
                    best = alone;
            }
            for (bool push : {false, true}) {
                if (micro.expired() || (push ? protect : !danger.body))
                    continue;
                const int side = push ? target : danger.side;
                auto move = continuation(a, danger, push, side);
                if (!move.card || (push && !i && move.issue <= .5) ||
                    (push && danger.body && i == 0) ||
                    (push && i && a.intent == Intent::spell && !s1::remote(a.card->id)) ||
                    (push && i && a.card->kind == Kind::building && !exchange) ||
                    (push && i && a.p.y > 11. && int(a.p.x >= 9.) != target && !exchange))
                    continue;
                const auto plan = trial(i, move);
                if (better(plan, best))
                    best = plan;
            }
        }
        if (!best.safe || (best.first != local.index && best.floor < local_floor + 2.))
            return local.index;
        if (best.next.card) {
            const auto& next = best.next;
            const int due = obs.tick + int(20. * next.issue);
            const auto phase = next.attack ? (best.first ? Phase::convert : Phase::muster) : Phase::cover;
            mission = {phase, next.card->id, int(next.at.x >= 9.), due, due + 20, ledger.plays, lead, next.cost};
        }
        return best.first;
    }

    cr::Action decide() {
        plan();
        auto bids = micro.analyze();
        const auto selected = choose(bids);
        return micro.options[selected].action;
    }
};
} // namespace plans
