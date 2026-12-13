#pragma once
#include "search.hpp"

namespace plans {

// Store obligations, never a stale action, slot, entity or mask.
enum class Phase { free, muster, cover, convert, observe, respond };

struct Alternative {
    cr::Id seen = 0;
    int side = 0;
    cr::Id card = 0;
    int lane = 0, due = 0;
    double reserve = 0.;
    bool attack = false;
};

struct Mission {
    Phase phase = Phase::free;
    cr::Id card = 0;
    int lane = 0, due = 0, expires = 0, revealed = 0;
    int lead = 0;
    double reserve = 0.;
    std::array<Alternative,2> when{};
    bool live(int tick, int crowns) const {
        return phase != Phase::free && tick <= expires && lead == crowns;
    }
};

// A clock for a sequence of purchases, not a second combat simulator.
// Count a spell only when it is drawn and paid. Troop connections are
// uncertain; their damage is an estimate for comparing race deadlines.
struct Route {
    cr::Id id = 0;

    static double hit(const Card* c) {
        if (!c || c->id == Mirror.id)
            return 0.;
        if (s1::remote(c->id))
            return 650.;
        if (c->kind == Kind::spell)
            return c->ranked_crown_damage;
        if (c->kind != Kind::troop && !s1::siege(c->id))
            return 0.;
        const auto& s = c->stats;
        return std::clamp(s1::hit_rate(s) * std::min(3, s.count.value_or(1)) *
                          (runner(*c) || s1::siege(c->id) ? 3. : 1.4), 160., 1450.);
    }

    explicit Route(const std::vector<const Card*>& cards) {
        double best = 0.;
        for (auto c : cards) {
            if (!c || (c->kind == Kind::spell && !s1::remote(c->id)))
                continue;
            double potential = hit(c) / (c->base_cost + 5.);
            if (potential > best) {
                id = c->id;
                best = potential;
            }
        }
    }

    static double travel(const Card* c) {
        if (!c)
            return 7.;
        if (s1::remote(c->id))
            return 3.5;
        if (c->kind == Kind::spell)
            return c->id == Poison.id ? 9.5 : c->id == Rocket.id ? 4.5 : 3.;
        if (s1::siege(c->id))
            return 5.;
        return 2. + 450. / std::max(30, c->stats.move_speed.value_or(60));
    }

    struct Finish {
        double eta, left;
    };

    Finish race(Rotation hand, double hp, double begin, double deadline) const {
        struct Hit { double at, damage; };
        std::array<Hit, 14> attacks{};
        int n = 0;
        hand.wait_until(begin);
        const auto available = [&](int i) { return hand.hand[i].card; };
        const double window = std::min(60., std::max(0., deadline));
        for (int turn = 0; turn < 14 && hand.now < begin + window; ++turn) {
            int select = -1;
            double earliest = 1.e9;
            for (int i = 0; i < 4; ++i) {
                auto c = available(i);
                const double cost = hand.hand[i].cost;
                if (cost <= 0. || (c && c->id == Mirror.id))
                    continue;
                const bool win = c && hit(c) >= hp && (s1::remote(c->id) || c->id == id || c->kind == Kind::spell);
                const double issue = Timeline{hand.clock.elapsed + hand.now}.ready(cost - hand.bank);
                const double rank = win ? issue + travel(c) : c && c->id == id ? 30. :
                                    c && c->ranked_crown_damage ? 40. + cost : 60. + cost;
                if (rank < earliest) {
                    select = i;
                    earliest = rank;
                }
            }
            if (select < 0)
                break;
            auto c = available(select);
            const bool known = c && (c->id == id || c->ranked_crown_damage ||
                                     runner(*c) || s1::siege(c->id));
            // In incomplete cycles estimate a generic pressure window,
            // without assigning any named card to the hidden slot.
            const bool unknown = !c && !id && turn % 5 == 0;
            if (unknown)
                hand.hand[select].cost = 4.;
            hand.play(select);
            if (known || unknown)
                attacks[n++] = {hand.now - 1.25 + travel(c) - begin, known ? hit(c) : 600.};
        }
        std::sort(attacks.begin(), attacks.begin()+n, [](auto a, auto b) {return a.at < b.at;});
        for (int i = 0; i < n && attacks[i].at <= window; ++i) {
            hp -= attacks[i].damage;
            if (hp <= 0.)
                return {attacks[i].at, 0.};
        }
        // When no tower falls within the window, compare the remaining
        // HP deficit. Do not turn that extrapolation into a forced win.
        return {window + hp / 50., hp};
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
        const double remaining = std::max(0., left - r.end);
        const double horizon = obs.phase == "normal" && !crowns ? remaining + 120. : remaining;
        const auto a = us.race(ours, r.live[0], r.end, horizon);
        const auto b = them.race(theirs, std::max(1., r.live[1] - r.exposed), r.end, horizon);
        if (obs.phase == "normal" && crowns && remaining <= 60.) {
            const auto& chase = crowns > 0 ? b : a;
            if (chase.left > 0.)
                return std::copysign(130. + std::min(60., chase.left / 60.), crowns);
        }
        if (obs.phase == "overtime" && remaining <= 60. && a.left > 0. && b.left > 0.)
            return (b.left - a.left) / 40.;
        return std::clamp(b.eta - a.eta, -60., 60.) + crowns * 65.;
    }

    struct Move {
        const Card* card = nullptr;
        const Stats* stats = nullptr;
        double cost = 0.;
        Point at{};
        double issue = 0.;
        bool attack = false;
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

    struct Response {
        const Card* card = nullptr;
        Point p{};
        double at = 0.;
        bool raid = false;
    };

    struct Branch {
        Move reply{};
        double eta = -1.e9;
        bool saved = false;
        double damage = 0.;
    };

    struct Policy {
        int root = 0;
        Branch quiet{};
        std::array<Alternative, 2> when{};
        double floor = 1.e9;
        bool safe = true;
        bool prepared() const {
            return quiet.reply.card || std::ranges::any_of(when, [](const auto& x) {return x.card != 0;});
        }
        int count = 0;
    };

    // A hypothetical play gets exactly the issue time paid by this
    // hand. A guard standing in for an unseen slot is never our draw.
    static bool spend(Rotation& hand, const Card* card, double time, double cost, bool proxy = false) {
        if (time < hand.now - 1.e-6)
            return false;
        hand.wait_until(time);
        if (hand.bank + 1.e-6 < cost)
            return false;
        if (card)
            for (int i = 0; i < 4; ++i)
                if (hand.hand[i].card && hand.hand[i].card->id == card->id) {
                    hand.hand[i].cost = cost;
                    hand.play(i);
                    return true;
                }
        if (card && !proxy)
            return false;
        hand.bank = std::max(0., hand.bank - cost);
        return true;
    }

    Result project(const Field& f) {
        ++micro.work;
        return contact::project(f, obs, 70);
    }

    // An opponent who is free to move can already be aiming at our
    // vulnerable tower. They cannot see the order we have yet to issue.
    Response raid() const {
        if (!race.threat || race.their_order > 2.5)
            return {};
        const auto hp = [&](int side) {
            const auto* t = board.lanes[side].own;
            return t ? t->hitpoints.value_or(5000) : 5000;
        };
        const int side = hp(1) < hp(0);
        const auto* t = board.lanes[side].own;
        Point p{s1::lane_x(side), 17.5};
        if (s1::remote(race.threat->id) && t && t->position) {
            const auto q = s1::position(obs, *t->position);
            p = {q.x, q.y};
        }
        return {race.threat, p, std::max(.25, race.their_order), true};
    }

    // A reply to a newly visible deployment must wait for the reveal.
    // A pre-existing guard or a decision to do nothing is also allowed.
    Branch branch(const Option& root, const Field& start, const Result& before, const Response& other,
                  const Threat& danger, double limit, int conceded) {
        auto ours = Rotation::ours(race);
        auto theirs = Rotation::theirs(race);
        if (!spend(ours, root.card, 0., root.cost))
            return {};
        if (other.card && !spend(theirs, other.card, other.at, other.card->base_cost,
                                 !ledger.seen.contains(other.card->id)))
            return {};
        auto quote = [&](const Result& r, const Rotation& us, const Rotation& foe, Move m) {
            const double damage = r.loss[1] + r.exposed;
            const bool saved = r.won > 0 || (r.won == 0 && r.destroyed[1] <= conceded && damage <= limit);
            return Branch{m, margin(r, us, foe), saved, damage};
        };
        Branch best = quote(before, ours, theirs, {});
        const double reveal = other.card ? other.at + 1.25 : 0.;
        auto try_move = [&](Move m) {
            if (!m.card || micro.expired())
                return;
            m.issue = std::max(m.issue, reveal);
            if (m.issue > (m.attack ? 5. : 7.) || m.issue + 1. >= before.end)
                return;
            auto hand = ours;
            if (!spend(hand, m.card, m.issue, m.cost))
                return;
            auto f = start;
            if (m.card->kind == Kind::spell && !s1::remote(m.card->id))
                f.committed.push_back({m.card, m.at, m.issue, true});
            else
                contact::deploy(f, *m.card, *m.stats, m.at, m.cost, true, m.issue);

            const auto forecast = project(f);
            auto candidate = quote(forecast, hand, theirs, m);
            if (!m.attack && candidate.saved == best.saved && candidate.damage + 180. > before.loss[1] + before.exposed)
                return;
            // Silence before the second order is not a promise to
            // ignore it. Test the later intercept with unspent funds.
            if (m.attack && !other.card) {
                auto guard = contact::intercept(f, forecast, micro.model, s1::beam::regen(board));
                if (guard) {
                    guard->delay = std::max(guard->delay, m.issue + 1.25);
                    auto defense = theirs;
                    guard->delay = std::max(guard->delay, race.clock.ready(guard->card->base_cost - theirs.bank));
                    if (!spend(defense, guard->card, guard->delay, guard->card->base_cost,
                               !ledger.seen.contains(guard->card->id)))
                        return;
                    guard->add(f);
                    const auto covered = quote(project(f), hand, defense, m);
                    candidate.saved &= covered.saved;
                    candidate.eta = std::min(candidate.eta, covered.eta);
                }
            }
            if (candidate.saved != best.saved ? candidate.saved : candidate.eta > best.eta + 1.)
                best = candidate;
        };
        if (other.raid) {
            const s1::Candidate played{root.action, root.card, root.stats, {root.p.x, root.p.y}, 0., root.cost};
            const s1::beam::Reply rush{other.card, {other.p.x, other.p.y}};
            if (const auto guard = s1::beam::response_to(board, root.card ? &played : nullptr, rush,
                                      race.bank - root.cost + race.clock.earn(reveal + 1.))) {
                const auto when = race.clock.ready(root.cost + guard->cost - race.bank);
                try_move({guard->card, guard->stats, guard->cost, {guard->point.x, guard->point.y}, when, false});
            }
        }
        if (danger.body)
            try_move(continuation(root, danger, false, danger.side));
        if (aim != Aim::hold_lead && (root.card || other.card || !danger.body)) {
            const int side = other.card && !other.raid && board.lanes[1-target].support > 1. ?
                             1 - target : target;
            auto attack = continuation(root, danger, true, side);
            if (other.card || root.card || attack.issue > .5)
                try_move(attack);
        }
        return best;
    }

    std::optional<Policy> policy(int index, const Threat& danger, double limit, int conceded) {
        const auto& first = micro.options[index];
        auto field = micro.initial;
        micro.add(field, first);
        const auto open = project(field);
        Policy plan;
        plan.root = index;
        plan.quiet = branch(first, field, open, {}, danger, limit, conceded);
        plan.floor = plan.quiet.eta;
        plan.safe = plan.quiet.saved;
        auto respond = [&](Response play) {
            if (!play.card || micro.expired())
                return;
            play.at = std::max(play.at, race.clock.ready(play.card->base_cost - ledger.upper));
            if (play.at + 1. > open.end)
                return;
            auto f = field;
            contact::deploy(f, *play.card, play.card->stats, play.p, play.card->base_cost, false, play.at);
            auto r = project(f);
            const auto reply = branch(first, f, r, play, danger, limit, conceded);
            const auto& m = reply.reply;
            const auto due = obs.tick + int(m.issue * 20.);
            plan.when[plan.count++] = {play.card->id, int(play.p.x >= 9.), m.card ? m.card->id : 0,
                                       int(m.at.x >= 9.), due, m.cost, m.attack};
            plan.floor = std::min(plan.floor, reply.eta);
            plan.safe &= reply.saved;
        };
        respond(raid());
        if (auto guard = contact::intercept(field, open, micro.model, s1::beam::regen(board)))
            respond({guard->card, guard->p, guard->delay, false});
        if (micro.expired())
            return std::nullopt;
        return plan;
    }

    // A commitment survives across observations, but the tactical layer
    // can revoke it on a new threat, an intercepted push or a missed draw.
    int execute(const std::vector<Evaluation>& bids, const Threat& danger) {
        if (mission.phase == Phase::free)
            return -1;
        if (ledger.plays != mission.revealed) {
            if (ledger.plays != mission.revealed + 1)
                return -1;
            const auto hit = std::ranges::find_if(mission.when, [&](const auto& alt) {
                if (!alt.seen || !alt.card || alt.side != ledger.last_side)
                    return false;
                const auto it = std::ranges::find_if(ledger.seen, [&](const auto& m) {
                    return m.second == ledger.plays;
                });
                if (it == ledger.seen.end())
                    return false;
                if (it->first == alt.seen)
                    return true;
                // A different defender of the same role still closes
                // the lane. Validate the actual board before following.
                const auto* a = find(alt.seen);
                const auto* b = find(it->first);
                return a && b && a->kind == b->kind && runner(*a) == runner(*b) &&
                       s1::remote(a->id) == s1::remote(b->id) &&
                       a->stats.flying.value_or(false) == b->stats.flying.value_or(false);
            });
            if (hit == mission.when.end() || obs.tick > hit->due + 15)
                return -1;
            mission = {hit->attack ? Phase::convert : Phase::respond, hit->card, hit->lane,
                       hit->due, hit->due + 15, ledger.plays, lead, hit->reserve};
        }
        if (mission.phase == Phase::observe)
            return !bids.front().index ? 0 : -1;
        const bool push = mission.phase == Phase::convert || mission.phase == Phase::muster;
        if (push && (micro.waiting.loss[1] > 300. || micro.waiting.exposed > 300.))
            return -1;
        if (mission.phase == Phase::cover && (!danger.body || danger.side != mission.lane))
            return -1;
        // A booked deployment is conditional. Waiting must still leave a
        // legal card in hand and enough income to release before expiry.
        const double remaining = .05 * (mission.due - obs.tick);
        if (std::ranges::find(obs.own_player().hand, mission.card) == obs.own_player().hand.end() ||
            race.clock.ready(mission.reserve - race.bank) > std::max(0., remaining) + .25)
            return -1;
        if (remaining > 0. && micro.waiting.first[1] > remaining + 2.25 && race.bank < 9.8 &&
            micro.waiting.exposed <= bids.front().open.exposed + 200.)
            return 0;
        for (const auto& e : bids) {
            const auto& a = micro.options[e.index];
            if (!a.card || a.card->id != mission.card || int(a.p.x >= 9.) != mission.lane ||
                e.losing_race || e.open.won < 0 || e.open.destroyed[1] > bids[0].open.destroyed[1])
                continue;
            if (push && a.p.y < 12.)
                continue;
            if (push && e.exchange < bids[0].exchange - 550.)
                continue;
            if (!push && (a.p.y > 14. || e.open.loss[1] + e.open.exposed >
                          bids[0].open.loss[1] + bids[0].open.exposed + 120.))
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
            if (std::ranges::any_of(starts, [&](int i) {
                    const auto& b = micro.options[i];
                    return a.card == b.card && a.intent == b.intent && detail::lane(a.p) == detail::lane(b.p);
                }))
                continue;
            if (exchange && e.open.loss[1] > local.open.loss[1] + 600. && a.intent != Intent::guard)
                continue;
            starts.push_back(e.index);
            if (starts.size() == 7)
                break;
        }
        // Retain the immediate rescue unless a competing route also
        // saves the tower. Selling chip is allowed within the margin.
        const double limit = local.open.loss[1] + local.open.exposed + (behind ? 700. : protect ? 120. : 380.);
        if (micro.options[local.index].intent == Intent::ability)
            return local.index;
        auto best = policy(local.index, danger, limit, local.open.destroyed[1]);
        if (!best)
            return local.index;
        const auto reference = *best;
        for (int i : starts) {
            if (i == local.index || micro.expired())
                continue;
            auto path = policy(i, danger, limit, local.open.destroyed[1]);
            if (!path || !path->safe)
                continue;
            // Change a sound local exchange only if its replacement
            // survives both refusal and the most dangerous contest.
            if (reference.safe && (path->quiet.eta < reference.quiet.eta ||
                (!path->prepared() && !reference.prepared() && !protect && aim != Aim::race)))
                continue;
            if (!best->safe || path->floor > best->floor + 2. ||
                (behind && path->floor >= best->floor && path->quiet.eta > best->quiet.eta + 5.))
                best = path;
        }
        if (!best->safe)
            return local.index;
        const auto& next = best->quiet.reply;
        if (next.card) {
            const int due = obs.tick + int(20. * next.issue);
            const auto phase = next.attack ? (best->root ? Phase::convert : Phase::muster) : Phase::cover;
            mission = {phase, next.card->id, int(next.at.x >= 9.), due, due + 20, ledger.plays, lead, next.cost};
        } else if (best->prepared()) {
            mission = {Phase::observe, 0, target, obs.tick + 80, obs.tick + 80, ledger.plays, lead, 0.};
        }
        mission.when = best->when;
        return best->root;
    }

    cr::Action decide() {
        plan();
        auto bids = micro.analyze();
        const auto selected = choose(bids);
        return micro.options[selected].action;
    }
};
} // namespace plans
