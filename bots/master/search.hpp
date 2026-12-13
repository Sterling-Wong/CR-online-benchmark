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
    double exchange = 0., draw = 0.;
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
    // Keep room to start an attack. Once troops have been committed,
    // another payment must stand up to a timely defense of that wave.
    bool reinforcing(int side) const {
        return std::ranges::any_of(initial, [side](const contact::Piece& u) {
            return u.own && !u.building && u.hp > 0. && u.p.y >= 11. &&
                   (u.p.x >= 9.) == side;
        });
    }

    int work = 0;
    double idle = 0.;
    Result waiting{};
    double reserve = 0.;
    bool timely_cover = false;
    static constexpr int horizon = 48;
    // Cover a full first pass plus both lanes of the race and the
    // remaining hand. A slow board still respects the clock.
    static constexpr int max_work = 160;
    // Keep the finite work limits as the ordinary stopping rule. Allow
    // short scheduling interruptions before abandoning an entire pass.
    static constexpr auto search_time(std::size_t entities) {
        return std::chrono::milliseconds(entities < 12 ? 20 : 12);
    }
    Timer::time_point refine_until() const {
        constexpr auto extra = std::chrono::milliseconds(2);
        return std::min(stop,Timer::time_point::max()-extra) + extra;
    }
    bool expired() const { return work >= max_work || Timer::now() >= stop; }

    void add(Field& line, const Option& a, double delay = 0.) const {
        if (a.card) {
            if (a.card->kind == Kind::spell && !s1::remote(a.card->id))
                line.cast(a.card,a.stats,a.p,delay);
            else
                contact::deploy(line, *a.card, *a.stats, a.p, a.cost, true, delay);
        } else if (const auto* order = std::get_if<cr::ActivateAbility>(&a.action)) {
            for (const auto& ability : obs.own_player().abilities)
                if (order->source_entity == ability.source_entity && order->ability_id == ability.ability_id)
                    line.activation = contact::activation(line, ability);
        }
    }

    // In accelerated play the next purchase is funded sooner.
    // Keep four elixir at full value and price only the surplus by
    // its refill time. Overflow is already lost if we hold.
    static double spend(double cost, double bank, double income) {
        const double overflow = std::clamp(bank + income - 10.,0.,cost);
        const double surplus = std::max(0.,std::min(cost,bank - 4.) - overflow);
        const double refill = std::clamp((2./2.8) / income,1./3.,1.);
        return 235.*cost - 265.*overflow - 235.*(1.-refill)*surplus;
    }

    double price(double cost) const {
        return spend(cost,race.bank,race.clock.earn(2.));
    }

    // A crown advantage is secure only while our weakest remaining
    // tower can withstand chip damage. A tower trade reopens the race
    // on the live towers. A fallen tower must not stay the objective.
    static double lead_value(int lead, double own, double their) {
        if (lead > 0) return 2100. + .45 * std::min(own,4000.);
        if (lead < 0) return -2100. - .45 * std::min(their,4000.);
        return .45 * std::clamp(own-their,-3500.,3500.);
    }

    int crown_lead = [&] {
        int lead = 0;
        for (const auto& p : obs.players)
            lead += p.owner == obs.owner ? p.crowns : -p.crowns;
        return lead;
    }();

    // The regulation bell does not end a tied game. Keep a reserve
    // for the first overtime exchange. The combat projection still
    // adjudicates each crown against the real regulation clock.
    double planning_time() const {
        const double left = .001 * obs.remaining_ms.value_or(180000);
        return left + (obs.phase == "normal" && !crown_lead ? 120. : 0.);
    }

    // A small extra hit can leave an otherwise defensible tower in
    // range of one known spell. Check only the open line: a hypothetical
    // reply may already have consumed that spell or its elixir.
    double exposed_finish(const Result& r) const {
        if (r.won || r.destroyed[1] || r.nearest[1] > Rocket.ranked_crown_damage ||
            r.low[1] <= r.nearest[1])
            return 0.;
        const double left = planning_time();
        for (const auto& [id,last] : ledger.seen) {
            const auto* c = find(id);
            if (!c || ledger.plays-last < 4 || c->ranked_crown_damage < r.nearest[1] ||
                c->ranked_crown_damage >= r.low[1])
                continue;
            const double funded = race.clock.ready(c->base_cost-ledger.lower);
            const double arrival = s1::finish::arrival(*c,{3.5,25.5});
            if (arrival + std::max(funded,r.end) < std::min(left,r.end+6.))
                return obs.phase == "overtime" ? 2100. : 900.;
        }
        return 0.;
    }

    // Give the next exchange more weight when income can fund a new
    // response well inside the forecast. Keep the full price of both
    // orders, crowns, and any already-exposed attack on our tower.
    // Restore late damage if the side taking it has already paid for
    // its forecast orders and cannot buy another three-elixir answer.
    static double next_defense(const Result& r, int side, double remaining) {
        const double shortfall = std::clamp(1.-remaining/3.,0.,1.);
        return shortfall * (r.loss[side]-r.early[side]);
    }

    static double exchange_timing(const Result& r, double income,
                                  double ours, double theirs) {
        if (r.won || r.destroyed[0] || r.destroyed[1] || r.end < 6.)
            return 0.;
        const double material = r.survivors[1] - r.survivors[0];
        const double late = r.loss[0] - r.early[0] - (r.loss[1] - r.early[1]);
        const double change = 175. * (r.early_material-material) - late +
                              next_defense(r,0,theirs) - next_defense(r,1,ours);
        return std::clamp(income/10.,.12,.40) * std::clamp(change,-2400.,2400.);
    }

    // The four-second snapshot can precede a siege building's first
    // shot or a ground tank's split. Compare all deployments on the
    // full exchange while those options are in hand or setting up.
    static bool long_setup(const cr::Observation& view, const Field& field) {
        for (auto id : view.own_player().hand)
            if (id == Golem.id || id == ElixirGolem.id || s1::siege(id)) return true;
        for (const auto& u : field)
            if (u.own && u.hp > 0. && (u.spawn == contact::Spawn::golemites ||
                u.spawn == contact::Spawn::halves || u.spawn == contact::Spawn::blobs ||
                (u.building && !u.tower && u.range >= 10. && u.ready > 0.)))
                return true;
        return false;
    }

    bool short_exchange = obs.pending_actions.empty() && !long_setup(obs,initial);

    double value(const Result& r, double cost, double foe = 0.) const {
        const double utility = contact::utility(r, ledger.estimate(), true);
        if (r.won || finish) return utility + 200. * foe - price(cost);
        // When the next crown decides the game, only the damage that
        // advances the closest tower counts in full. Recompute the
        // minimum after each forecast so switching lanes can still pay.
        const auto race_gain = [&](int side) {
            return r.low[side] - r.nearest[side] - r.progress[side];
        };
        const double focus = obs.phase == "overtime" ? .85 :
            .55 * std::clamp((75000 - obs.remaining_ms.value_or(180000)) / 60000., 0., 1.);
        double result = utility + focus * (race_gain(0) - race_gain(1)) + 200. * foe - price(cost);
        // A queued pair compares two issue times for the same card. A
        // fixed checkpoint can straddle their arrivals and bias that race.
        if (short_exchange) {
            const double refill = race.clock.earn(4.);
            const double ours = race.bank + refill - cost + r.elixir_earned(true,4.);
            const double theirs = ledger.estimate() + refill - foe + r.elixir_earned(false,4.);
            result += exchange_timing(r,refill,ours,theirs);
        }
        if (obs.phase == "normal" && crown_lead) {
            const int next = crown_lead + r.destroyed[0] - r.destroyed[1];
            const double gain = lead_value(next,r.live[1],r.live[0])
                              - lead_value(crown_lead,r.low[1],r.low[0]);
            // Replace part of the static crown bonus. Keep the existing
            // clock premium for a crown just before regulation ends.
            result += gain - 1100. * (next - crown_lead);
        }
        return result - (foe > 0. ? 0. : exposed_finish(r));
    }

    // When both first responses have been seen, check if the second
    // defender can follow the first. Both need to be in rotation. Pay
    // from what remains, including income across a phase boundary.
    std::optional<contact::Intercept> reinforce(const contact::Intercept& guard,
                                                contact::Intercept other,
                                                const Result& stopped) const {
        if (stopped.loss[0] < 300. || stopped.won < 0 ||
            !ledger.seen.contains(guard.card->id) || !ledger.seen.contains(other.card->id) ||
            guard.card == other.card || ledger.out_of_cycle(guard.card->id) || ledger.out_of_cycle(other.card->id) ||
            (guard.card->kind == Kind::building && other.card->kind == Kind::building))
            return std::nullopt;
        const double bank = std::min(10., ledger.estimate() + race.clock.earn(guard.delay));
        if (bank < guard.card->base_cost)
            return std::nullopt;
        const double extra = guard.card->base_cost + other.card->base_cost - bank;
        const Timeline next{race.clock.elapsed + guard.delay};
        other.delay = std::max(other.delay, guard.delay + std::max(1.25, next.ready(extra)));
        if (other.delay + 1.5 >= stopped.end || other.delay > stopped.first[0] + .5)
            return std::nullopt;
        if (other.p.gap2(guard.p) < 2.25)
            other.p.x += other.p.x >= 9. ? -2. : 2.;
        return other;
    }

    // The attacker can usually keep one hit when a block is late.
    // A whole tower on the unanswered line is much less reliable. Give
    // waiting the same option value as adding a card to an existing push.
    static double attack_value(double open, double blocked, double confidence,
                               double budget, double first_hit) {
        const double window = std::clamp((first_hit - 2.) / 3., 0., 1.);
        const double capacity = std::clamp((budget - 1.) / 3., 0., 1.);
        const double upside = std::max(0., open - blocked);
        const double plausible = std::lerp(upside, std::min(upside, 600.), window * capacity);
        return std::min(open, blocked + (1. - confidence) * plausible);
    }

    // Before observing two exchanges, use the attacker's travel time.
    // Even an unknown hand can mount a defense if elixir is available
    // well before contact. Leave fast first hits at the ordinary prior.
    static double opening_guard(double prior, double funded, double first) {
        const double slack = std::clamp((first - funded - 2.) / 2., 0., 1.);
        return std::lerp(prior, std::max(prior, .65), slack);
    }

    // A late sequence of hits is exposed to a future block even
    // when the two sampled defenders miss. Cap only the unanswered
    // line. A simulated successful defense already removes that damage.
    static double open_risk(const Result& r, double funds, double time_to_fund) {
        const double late = std::max(0.,r.loss[0]-r.early[0]);
        const double baseline = std::min(.20,.02*funds) * late;
        if (r.priority <= 0. || r.won < 0 || !late) return baseline;
        const double window = std::clamp((r.first[0]-time_to_fund-1.)/4.,0.,1.);
        const double exposed = std::min(late,r.priority);
        return std::max(baseline,.5 * window * exposed);
    }

    // Revisit the first defense seen against this attacker. A remembered
    // placement must still be in rotation, affordable and timely.
    std::optional<s1::initiative::Reply> recall(const Option& a) const {
        if (!a.card || a.p.y < 12.5 || a.p.y > 15.5 || std::abs(a.p.x-9.)<1.75) return {};
        const auto& history = ledger.defenses.prior;
        const auto it = history.find(a.card->id);
        if (it==history.end()) return {};
        const auto& b = it->second;
        if (ledger.out_of_cycle(b.card)) return {};
        const auto* c = find(b.card);
        const double order = std::max(1.25,.05*b.lag);
        const double when = std::max(order,race.clock.ready(c->base_cost-ledger.estimate()));
        if (when > order + 1.) return {};
        const Point p{a.p.x >= 9. ? 18.-b.point.x : b.point.x, b.point.y};
        if (c->kind == Kind::building && std::ranges::any_of(initial,[&](const auto& u) {
                return u.building && u.hp > 0. && p.gap2(u.p)<2.25;
            })) return {};
        return s1::initiative::Reply{c,p,when};
    }

    // Waiting and committing face the same price of breaking through
    // a single defender, an alternative guard, or a funded second card.
    double defend(const Option& a, const Field& line, Evaluation& e, int steps = horizon) {
        const auto& r = e.open;
        const double free = value(r, a.cost);
        double defended = free;
        Result first_stop;
        auto test = [&](const auto& reply, Result* capture = nullptr) {
            auto after = line;
            reply.add(after);
            ++work;
            const auto stopped = contact::project(after, obs, steps);
            if (capture)
                *capture = stopped;
            // Do not promise an easy spell finish if that threshold
            // disappears as soon as the opponent buys a defense.
            e.future = std::min(e.future, .3 * race.progress(a, stopped));
            return value(stopped, a.cost, reply.card->base_cost);
        };
        const double rate = s1::beam::regen(board);
        const bool informed = ledger.reactions.size >= 2;
        bool known = false;
        const auto& drop = line.drops[r.objective.x >= 9.];
        if (auto guard = contact::intercept(line, r, model, rate)) {
            const double first = test(*guard, &first_stop);
            double result = first;
            // A slow approach gives a known guard time to set up.
            known = first < free && ledger.seen.contains(guard->card->id) &&
                    r.first[0] >= 6. && r.first[0] <= r.end && guard->delay + 3. <= r.first[0];
            if (auto other = contact::intercept(line, r, model, rate, guard->card)) {
                const double second = test(*other);
                result = drop.card || r.won || ledger.seen.size() >= 8 ?
                         std::min(first, second) : .5 * (first + second);
                if (auto follow = reinforce(*guard, *other, first_stop); follow && !expired()) {
                    auto after = line;
                    guard->add(after);
                    follow->add(after);
                    ++work;
                    const auto blocked = contact::project(after, obs, steps);
                    const double cost = guard->card->base_cost + follow->card->base_cost;
                    const double joint = value(blocked, a.cost, cost);
                    if (joint < result) {
                        result = joint;
                        known = true;
                        e.future = std::min(e.future, .3 * race.progress(a, blocked));
                    }
                }
            }
            defended = std::min(defended, result);
        }
        if (r.priority >= 150.) {
            // A spell can clear a wave that was already across the
            // bridge, irrespective of whether we spend or hold.
            s1::initiative::Reply spell;
            if (drop.card) {
                auto answers = s1::initiative::answers(ledger, *drop.card, drop.card->stats,
                                                        drop.center, rate, drop.reveal);
                spell = answers[1];
                known |= answers[0].card || spell.card;
                if (answers[2].card && !expired())
                    defended = std::min(defended, test(answers[2]));
                s1::initiative::meet_drop(spell, drop);
                if (answers[0].card && !expired())
                    defended = std::min(defended, test(answers[0]));
            } else if (a.card && (s1::remote(a.card->id) ||
                (a.p.y >= 13. && a.stats->count.value_or(1) > 1)))
                spell = s1::initiative::answers(ledger,*a.card,*a.stats, a.p, rate, 1.25)[1];
            if (!spell.card && wave.card && (wave.at.x >= 9.) == (r.objective.x >= 9.))
                spell = wave;
            if (spell.card)
                defended = std::min(defended, test(spell));
        }
        if (r.priority >= 240. && !expired()) {
            if (auto block = recall(a)) {
                const double repeat = test(*block);
                if (repeat < defended)
                    defended = .5 * (defended + repeat);
            }
        }
        // Recent reaction speed controls the discount on an open line.
        const bool early = ledger.seen.size() < 4 && !reinforcing(r.objective.x >= 9.);
        const double funding_time = informed || early ? race.clock.ready(3.-ledger.estimate()) : r.end;
        const double prior = .2 + .45 * std::min(1., ledger.seen.size() / 8.);
        const double confidence = informed ? .5 + .4 * ledger.reactions.quick() :
            early && r.priority > 0. ? opening_guard(prior, funding_time, r.first[0]) : prior;
        const double open = free - open_risk(r,ledger.estimate(),funding_time);
        return std::min(open, attack_value(free, defended, r.won > 0 || known ? .9 : confidence,
                                          reinforcing(r.objective.x >= 9.) ? ledger.estimate() : 0., r.first[0]));
    }

    // A counter previously used on this threat cannot be replayed
    // until the hand cycles. Exploit the opening only with a funded
    // reserve and fresh, near-term damage on the quiet board.
    double rotation_window(const Option& a, const Result& r) const {
        if (!a.card || !runner(*a.card) || a.p.y < 12.5 || r.won || r.loss[1] ||
            waiting.loss[1] || waiting.exposed || r.first[0] > 7. ||
            race.bank - a.cost + race.clock.earn(1.5) < 2.5) return 0.;
        const auto it = ledger.defenses.prior.find(a.card->id);
        if (it == ledger.defenses.prior.end() || !ledger.out_of_cycle(it->second.card)) return 0.;
        const int since = ledger.plays - ledger.seen.at(it->second.card);
        const double damage = std::max(0.,r.loss[0]-waiting.loss[0]);
        return std::min(500.,.4*damage) * (4-since)/4.;
    }

    // A low-cost threat at the tower forces a response without
    // tying up a bridge defender. Only use this way to avoid overflow
    // if it leaves a full reserve and creates new damage on its own.
    double force_response(const Option& a, const Result& r) const {
        if (a.intent != Intent::remote || a.cost > 4. || a.p.y < 20. ||
            race.bank - a.cost < 4. || race.bank + race.clock.earn(1.25) < 10. ||
            waiting.won || r.won || r.woke[0] || r.loss[1] || waiting.loss[1] ||
            waiting.exposed || r.exposed || r.first[0] > 6.) return 0.;
        const double fresh = r.loss[0] - waiting.loss[0];
        if (fresh < 250.) return 0.;
        const double leaked = race.bank + race.clock.earn(3.) - 10.;
        return std::min({235.*leaked, .5*fresh, 300.});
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
        extra += rotation_window(a,r) + force_response(a,r);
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
            planning_time() > 15.)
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

    // A low enemy bank can mean they have already paid for a large
    // advancing push. Estimate our shortfall at the river, before our
    // next response would have to be ordered.
    double funding(const Option& a) const {
        double loss = 0.;
        for (const auto& enemy : initial) {
            if (enemy.own || enemy.building || enemy.hp < 2500. || enemy.damage < 150. ||
                enemy.speed < .1 || enemy.p.y < 14. || enemy.p.y > 26.)
                continue;
            const bool right = enemy.p.x >= 9.;
            if (a.card->kind != Kind::spell && !s1::remote(a.card->id) &&
                (a.p.x >= 9.) == right && !a.stats->buildings_only.value_or(false) &&
                (!enemy.air || a.stats->targets_air.value_or(false) || a.card->kind == Kind::building))
                continue;
            const double crossing = enemy.ready + (enemy.p.y - 15.) / enemy.speed;
            const double deadline = std::max(.25, crossing - 1.25);
            double need = std::min(5., enemy.hp / 1100.);
            for (const auto& ally : initial)
                if (ally.own && !ally.tower && ally.hp > 0. && ally.p.y <= 16. &&
                    (ally.p.x >= 9.) == right && !ally.structures && (!enemy.air || ally.vs_air))
                    need -= std::min(ally.worth, ally.hp / 750.);
            // Compare the extra delay caused by spending this card.
            // A lost second matters more against a heavy melee attacker
            // than against an equally costly unit with little tower DPS.
            const double ready = race.clock.ready(need - race.bank);
            const double delayed = race.clock.ready(need + a.cost - race.bank);
            const double gap = std::max(0., delayed - std::max(deadline, ready));
            const auto* tower = board.lanes[right].own;
            if (!tower || !tower->hitpoints)
                continue;
            const double damage = gap * enemy.damage / enemy.period;
            const double cap = *tower->hitpoints;
            const double crown = damage >= cap ? 1800. : 0.;
            loss = std::max(loss, .45 * (std::min(cap, damage) + crown));
        }
        return loss;
    }

    // A fragile stop can lose part of its value after the defender
    // becomes visible. Only withdraw the credit for the hits that a
    // known affordable spell can actually restore in the forecast.
    s1::initiative::Reply removal(const Option& guard) const {
        if (!guard.card || guard.card->kind != Kind::troop || guard.p.y > 12.5 ||
            guard.stats->buildings_only.value_or(false) || s1::remote(guard.card->id))
            return {};
        const double hp = guard.stats->ranked_hitpoints.value_or(0);
        if (!hp || hp > 1100.) return {};
        const Card* best = nullptr;
        for (const auto& [id,last] : ledger.seen) {
            const auto* c = find(id);
            if (!c || ledger.plays-last < 4 || c->kind != Kind::spell ||
                s1::remote(id) || expert::rolling(id) || c->base_cost > ledger.estimate()+race.clock.earn(1.25) ||
                (guard.stats->flying.value_or(false) && !c->stats.targets_air.value_or(false)) ||
                expert::damage(id,c->stats) < hp || (best && best->base_cost <= c->base_cost))
                continue;
            best = c;
        }
        return {best,guard.p,1.25};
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
        if (!i) {
            waiting = e.open;
            // Keep a liquid reserve against an affordable counterattack.
            reserve = std::clamp(ledger.estimate(), 0., 3.5);
        } else if (!e.open.won && root.card) {
            const double liquid = race.bank + race.clock.earn(1.5);
            const double debt = std::max(0., reserve - liquid + root.cost) -
                                std::max(0., reserve - liquid);
            const bool saves = e.open.loss[1] + 150. < waiting.loss[1] ||
                               e.open.destroyed[1] < waiting.destroyed[1] ||
                               e.open.won > waiting.won || e.open.exposed + 300. < waiting.exposed;
            const bool covering = root.intent == Intent::guard && waiting.first[1] <= 6.;
            const bool push = board.lanes[root.p.x >= 9.].support >= 1.;
            const double saving = waiting.loss[1] - e.open.loss[1];
            if (saving >= 350. || waiting.destroyed[1] > e.open.destroyed[1]) {
                // Keep a confirmed interception when the alternative
                // depends on an unavailable card and a perfect arrival.
                timely_cover = true;
                double credit = std::min(320., .30 * saving);
                if (credit > 0. && !expired()) {
                    const auto spell = removal(root);
                    if (spell.card) {
                        spell.add(line);
                        ++work;
                        const auto hit = contact::project(line,obs,horizon);
                        credit -= std::clamp(.30*(hit.loss[1]-e.open.loss[1]-200.*spell.card->base_cost),0.,credit);
                    }
                }
                e.score += credit;
            } else if (!saves && !covering)
                e.score -= std::max((push ? 165. : 290.) * debt, funding(root));
            if (!saves && !covering && race.bank < 8. && !push &&
                !finish && ledger.estimate() >= 3. && planning_time() > 12.) {
                // Price the support conceded when launching into a
                // stocked defense without any nearby allies.
                e.score -= 125. + 50. * root.cost;
                if (waiting.loss[1] > 0. && root.p.y > 12.)
                    e.score -= .45 * std::min(2000., waiting.loss[1]);
            }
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
    double answer(const Option& root, const Field& line, const Option& incoming, double lead, bool& lost, double* damage = nullptr) {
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
            covered.cast(reply->card,reply->stats,p,when);
        else
            contact::deploy(covered,*reply->card,*reply->stats, p, reply->cost, true, when);
        ++work;
        const auto saved = contact::project(covered, obs, horizon);
        if (damage)
            *damage = std::min(*damage,breach_loss(saved));
        lost &= saved.won < 0;
        return value(saved, root.cost+reply->cost, incoming.cost);
    }

    Point launch(const Card& card, int side) const {
        if (s1::remote(card.id)) {
            const auto t = s1::position(obs,*board.lanes[side].own->position);
            return {t.x,t.y};
        }
        return {s1::lane_x(side),17.5};
    }

    double counter(Evaluation& e) {
        const auto& a = options[e.index];
        const auto* c = race.threat;
        if (!c || race.their_order > 2.5)
            return 0.;
        const double issue = std::max(.25, race.their_order);
        // Compare pure pressure and pressure followed by a funded
        // defense to the original exchange, without double charging it.
        double worst = 0.;
        const double reference = e.exchange;
        for (int side : {0, 1}) {
            const auto& lane = board.lanes[side];
            if (!lane.own || !lane.own->position)
                continue;
            const Point p = launch(*c,side);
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
            // They can still pull our runner after sending their own.
            // Use the same hand rotation, reveal and payment rules as
            // two successive guards. Keep the option to cover at home.
            if (pushed.priority >= 300. && pushed.loss[1] > e.open.loss[1]+100. && !lost) {
                const auto guard = contact::intercept(line,pushed,model,s1::beam::regen(board));
                const contact::Intercept attack{c,p,issue};
                if (auto follow = guard ? reinforce(attack,*guard,pushed) : std::nullopt) {
                    follow->add(line);
                    auto both = pressure;
                    both.cost += follow->card->base_cost;
                    ++work;
                    const auto covered = contact::project(line,obs,horizon);
                    bool fails = covered.won < 0;
                    double defended = value(covered,a.cost,both.cost);
                    defended = std::max(defended,answer(a,line,both,issue,fails));
                    // This branch relies on both revealed cards staying
                    // available. A speculative second purchase alone
                    // cannot veto an immediate win.
                    v += .65 * std::min(0.,defended-v);
                }
            }
            worst = std::min(worst, v-reference);
        }
        // A known affordable winning race with no timely cover can
        // invalidate even a projected win on the undefended line.
        if (e.losing_race)
            return .85 * worst;
        return std::max(-4000., worst)*.4;
    }

    // Evaluate the same legal response window after holding or drawing.
    // Only the current root is issued. The next observation supplies the
    // actual placement mask, cost and form of a newly drawn card.
    double delayed_cover(const Option& root, const Result& baseline, const Card* card,
                         const Stats& stats, double cost, double delay) {
        double gain = 0.;
        const auto id = card->id;
        const bool building = card->kind == Kind::building;
        const bool spell = card->kind == Kind::spell;
        if ((!building && stats.buildings_only.value_or(false)) ||
            (spell && expert::damage(id, stats) <= 0.))
            return 0.;
        for (const auto& lane : board.lanes) {
            const auto* foe = lane.threat;
            if (!foe || foe->point.y > 19. || expired() ||
                (foe->flying && !building && !stats.targets_air.value_or(false)))
                continue;
            const double x = foe->point.x, inner = x < 9. ? 1. : -1.;
            const double speed = foe->stats ? foe->stats->move_speed.value_or(60) / 50. : 1.2;
            const double y = std::clamp(foe->point.y - speed * (delay + 1.), 5., 13.);
            const bool ranged = stats.range.value_or(0) >= 3500;
            const Point center{9. - 1.5 * inner, 10.5};
            std::array<Point, 2> points{{{x + inner * (ranged ? 2. : .5), y - (ranged ? 3. : 1.)}, center}};
            if (building)
                points[0] = {x + 2. * inner, std::clamp(y, 9., 12.)};
            if (spell)
                points = {{{x, y - (expert::rolling(id) ? 3. : 0.)}, {x, foe->point.y}}};
            for (auto q : points) {
                if (expired())
                    return gain;
                q.x = std::floor(std::clamp(q.x, 1., 16.)) + .5;
                q.y = std::floor(std::clamp(q.y, 2., 14.)) + .5;
                if (!spell && std::ranges::any_of(initial, [&](const contact::Piece& a) {
                        return a.building && a.p.gap2(q) < (building ? 9. : 2.25);
                    }))
                    continue;
                const Option guard{cr::wait(), card, &stats, q, cost, Intent::guard, 0.};
                auto try_at = [&](double at) {
                    auto line = initial;
                    add(line,root);
                    add(line, guard, at);
                    ++work;
                    auto projected = contact::project(line, obs, horizon);
                    if (projected.won < 0 || projected.loss[1] + 180. > baseline.loss[1])
                        return 0.;
                    return value(projected, cost+root.cost) - value(baseline,root.cost) - 100. * at;
                };
                const double saving = try_at(delay);
                if (saving > gain && !expired())
                    gain = std::max(gain, std::min(saving, try_at(delay + .25)));
            }
        }
        return gain;
    }

    double draw_cover(const Evaluation& e) {
        const auto& root = options[e.index];
        const auto* card = race.preview;
        if (!root.card || root.cost > 2. || !card || card->id == Mirror.id ||
            s1::remote(card->id) || card->id == ElixirCollector.id || e.losing_race ||
            e.open.won > 0 || e.open.loss[1] < 450. || e.open.loss[1] > waiting.loss[1]+100.)
            return 0.;
        const double delay = std::max(1.25,race.clock.ready(root.cost+card->base_cost-race.bank));
        if (delay > 2.5 || delay + 1.5 >= e.open.end)
            return 0.;
        const double saving = delayed_cover(root,e.open,card,*race.preview_stats(),card->base_cost,delay);
        return .65 * std::min(saving,3000.);
    }

    double bank_for_defense() {
        if (timely_cover || waiting.won > 0 || waiting.loss[1] < 300.)
            return 0.;
        double gain = 0.;
        for (const auto& mask : obs.placements) {
            if (!mask || !mask->effective_cost || *mask->effective_cost <= race.bank || expired())
                continue;
            const double cost = *mask->effective_cost;
            const double delay = race.clock.ready(cost - race.bank);
            const auto id = mask->effective_card_id.value_or(mask->visible_card_id.value_or(0));
            const auto* card = find(id);
            if (!card || s1::remote(id) || id == Mirror.id || id == ElixirCollector.id ||
                delay > 2. || delay + 1.25 >= waiting.end)
                continue;
            const auto* variant = find_stats(id, mask->form_code.value_or(0));
            const auto& stats = variant ? *variant : card->stats;
            gain = std::max(gain,delayed_cover(options[0],waiting,card,stats,cost,delay));
        }
        return gain;
    }

    // Price an optional spell *after* seeing the intercept. The first
    // card has left the hand by then and its draw is available. Only
    // credit damage recovered from the block, never the whole push.
    static double recovered(double open, double blocked, double rescue) {
        const double saved = std::min(open,rescue) - blocked;
        return .5 * std::clamp(saved - 150.,0.,2000.);
    }

    double punish(const Evaluation& e) {
        const auto& a = options[e.index];
        if (!a.card || e.losing_race || e.open.won < 0 || e.open.priority < 400. ||
            a.p.y < 12. || e.open.loss[1] > waiting.loss[1] || e.open.loss[0] < waiting.loss[0]+350.)
            return 0.;
        auto f = initial;
        add(f,a);
        const auto guard = contact::intercept(f,e.open,model,s1::beam::regen(board));
        if (!guard || !ledger.seen.contains(guard->card->id))
            return 0.;
        guard->add(f);
        const auto fee = guard->card->base_cost;
        double best = 0.;
        std::optional<double> blocked;
        for (int slot = -1; slot < cr::hand_size; ++slot) {
            if (slot == detail::slot_of(a) || expired()) continue;
            const Card* spell = race.preview;
            double fee_after_draw = spell ? spell->base_cost : 0.;
            if (slot >= 0) {
                const auto& mask = obs.placements[slot];
                if (!mask || mask->visible_card_id == Mirror.id) continue;
                spell = find(mask->effective_card_id.value_or(mask->visible_card_id.value_or(0)));
                if (!spell) continue;
                fee_after_draw = mask->effective_cost.value_or(spell->base_cost);
            }
            if (!spell || spell->kind != Kind::spell || s1::remote(spell->id) ||
                (!spell->ranked_crown_damage && spell->id != Freeze.id) ||
                (guard->card->stats.flying.value_or(false) && !spell->stats.targets_air.value_or(false)))
                continue;
            const double cost = a.cost + fee_after_draw;
            const double at = std::max({1.25,guard->delay+1.25,race.clock.ready(cost-race.bank)});
            if (at > 4.5 || at+1.25 >= e.open.end ||
                race.bank + race.clock.earn(at+1.5) < cost + std::min(2.,reserve))
                continue;
            if (!blocked) {
                ++work;
                blocked = value(contact::project(f,obs,horizon),a.cost,fee);
                if (*blocked >= e.exchange - 150.) break;
            }
            Point aim = guard->p;
            if (expert::rolling(spell->id)) aim.y = std::min(14.5,aim.y-4.);
            else {
                const double reach = spell->stats.spell_radius.value_or(0)*.001;
                const double gap = std::sqrt(aim.gap2(e.open.objective));
                if (gap > 0. && gap <= 2.*reach)
                    aim = {(aim.x+e.open.objective.x)*.5,(aim.y+e.open.objective.y)*.5};
            }
            aim = {std::floor(aim.x)+.5,std::floor(aim.y)+.5};
            auto after = f;
            const auto* stats = slot >= 0 ? find_stats(spell->id,obs.placements[slot]->form_code.value_or(0))
                                         : race.preview_stats();
            after.cast(spell,stats,aim,at);
            ++work;
            const auto r = contact::project(after,obs,horizon);
            if (r.won < 0 || r.loss[1] > e.open.loss[1]) continue;
            best = std::max(best,recovered(value(e.open,a.cost),*blocked,value(r,cost,fee)));
        }
        return best;
    }

    // The next card can be an affordable attack even when every
    // affordable root is a defender. Spend to draw it only while a
    // previously observed counter is still out of rotation.
    double preview_pressure(const Evaluation& e) {
        const auto& a = options[e.index];
        const auto* next = race.preview;
        if (!a.card || a.card->kind != Kind::troop || a.cost > 2. || a.p.y >= 14. ||
            s1::remote(a.card->id) || runner(*a.card) || !next || !runner(*next) ||
            next->base_cost > 4 || e.losing_race || e.open.won || e.open.loss[0] ||
            e.open.loss[1] || e.open.exposed || expired())
            return 0.;
        const auto known = ledger.defenses.prior.find(next->id);
        if (known == ledger.defenses.prior.end() || !ledger.out_of_cycle(known->second.card))
            return 0.;
        const double fee = a.cost + next->base_cost;
        constexpr double issue = 1.25;
        const double income = race.clock.earn(issue);
        const double remainder = std::min(10.,race.bank-a.cost+income)-next->base_cost;
        if (remainder < std::max(2.5,reserve))
            return 0.;
        const auto* guard = find(known->second.card);
        const double recall = Rotation::theirs(race).ready(guard);
        double gain = 0.;
        for (int lane : {board.focus, 1-board.focus}) {
            const auto* tower = board.lanes[lane].enemy;
            if (!tower || !tower->position || tower->tower_kind == "king" || expired())
                continue;
            const bool direct = s1::remote(next->id);
            Point aim{s1::lane_x(lane),14.5};
            if (direct) {
                const auto p = s1::position(obs,*tower->position);
                aim = {p.x,p.y};
            }
            const Option attack{cr::wait(),next,race.preview_stats(),aim,fee,
                                direct ? Intent::remote : Intent::rush,0.};
            auto line = initial;
            add(line,a);
            auto follow = attack;
            follow.cost = next->base_cost;
            add(line,follow,issue);
            Evaluation pair;
            ++work;
            pair.open = contact::project(line,obs,horizon);
            if (pair.open.won < 0 || pair.open.loss[1] || pair.open.exposed || pair.open.woke[0] ||
                pair.open.loss[0] < 300. || pair.open.first[0] > recall + 1.25)
                continue;
            const double contested = defend(attack,line,pair);
            gain = std::max(gain,.75 * (contested - std::max(idle,e.exchange)));
        }
        return expired() ? 0. : std::min(600.,gain);
    }

    // A tank may draw the other princess while the best solo runner
    // targets the weaker tower. Reuse a legal placement in its wake.
    int escort(const Evaluation& lead, const std::vector<Evaluation>& lines, int count) const {
        const auto& a = options[lead.index];
        if (!a.card || a.p.y < 12.5 || lead.losing_race || lead.open.won ||
            (!lead.open.loss[0] && !lead.open.follow) ||
            (a.intent != Intent::remote && a.intent != Intent::rush && a.intent != Intent::support))
            return -1;
        std::array<bool,cr::hand_size> seen{}, opposite{};
        int best = -1;
        for (int j = 0; j < int(lines.size()); ++j) {
            const auto& b = options[lines[j].index];
            const int slot = detail::slot_of(b);
            if (slot < 0 || slot == detail::slot_of(a)) continue;
            if (!seen[slot]) {
                seen[slot] = true;
                opposite[slot] = j < count && detail::lane(a.p) != detail::lane(b.p);
                continue;
            }
            if (!opposite[slot] || b.intent != Intent::rush || lines[j].losing_race ||
                detail::lane(a.p) != detail::lane(b.p) ||
                a.cost + b.cost > race.bank + race.clock.earn(2.)) continue;
            if (best < 0 || lines[j].score > lines[best].score) best = j;
        }
        return best;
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
        if (!a.card) {
            if (timely_cover && pair.open.loss[1] + 250. >= next.open.loss[1])
                return 0.;
            const double deferred = score + next.score - next.exchange - next.future;
            // Waiting half a second gains information. Give it full
            // credit only if the same action still prevents the hit.
            const bool safe = !pair.open.won && !next.open.won &&
                              pair.open.loss[1] <= next.open.loss[1] + 50. &&
                              pair.open.destroyed[1] <= next.open.destroyed[1] &&
                              race.bank + race.clock.earn(1.5) < 9.5 &&
                              race.bank < b.cost + reserve && !finish && !screen &&
                              board.lanes[b.p.x >= 9.].support < 1. &&
                              planning_time() > 10.;
            if (safe && waiting.first[1] > 6. && !waiting.won && !waiting.destroyed[1] &&
                b.intent != Intent::guard && race.bank - b.cost < 2.)
                return std::max(0., deferred - e.score + 50.);
            return .55 * std::max(0., deferred - e.score - 150. * delay);
        }
        const double advantage = score - std::max(e.score, next.score) - 100. * delay;
        return .35 * std::max(0., advantage - 165. * std::max(0., reserve + both.cost -
                                                       race.bank - race.clock.earn(delay + 1.5)));
    }

    // A deployment can miss an interception by one cell. Rescore nearby
    // legal cells both on schedule and with one observation of delay. Do
    // not trade a guaranteed save for a fragile improvement in tower DPS.
    static double defense_cost(const Result& r) {
        return r.loss[1] + .6*r.exposed - r.king_cover + 2400.*r.destroyed[1] + (r.won < 0 ? 12000. : 0.)
             + 150.*(r.survivors[0] - r.survivors[1]);
    }

    // Pull a melee attacker across the midpoint so both princesses
    // can shoot. Ranged defenders also get a protected firing line
    // behind the opposite shoulder of the threatened tower.
    static std::array<cr::Cell,8> cover_cells(int lane) {
        std::array<cr::Cell,8> cells{{{7,10},{8,9},{9,10},{8,12},
                                      {6,7},{6,5},{2,8},{3,11}}};
        if (lane) for (auto& cell : cells) cell[0] = cr::columns-1-cell[0];
        return cells;
    }

    static bool cheaper_cover(const Option& a, const Option& base,
                              const Result& r, const Result& original) {
        return a.cost + 1. <= base.cost && r.exposed <= original.exposed &&
               r.loss[1] <= original.loss[1] && r.loss[0] >= original.loss[0] &&
               r.survivors[0] <= original.survivors[0] + .5;
    }

    static bool tanking(const Field& field,int side) {
        for (const auto& t : field) {
            if (!t.tower || t.king || t.own || !t.in_range || detail::lane(t.p) != side ||
                t.destination < 0 || t.destination >= int(field.size()))
                continue;
            const auto& ally = field[t.destination];
            if (ally.own && !ally.building && ally.hp >= 350. && detail::lane(ally.p) == side)
                return true;
        }
        return false;
    }

    // For a committed attack compare the same purchase at nearby cells.
    // Let the same opponent answer each deployment. A baited tower can
    // cover more distant landing cells, particularly behind the target.
    cr::Action approach(const Evaluation& chosen) const {
        const auto& root = options[chosen.index];
        const int slot = detail::slot_of(root);
        if (slot < 0 || finish || screen || chosen.losing_race || chosen.open.won < 0 ||
            waiting.destroyed[1] || waiting.exposed > 0. || initial.size() > 26 ||
            chosen.open.loss[1] > waiting.loss[1] || root.p.y < 12. ||
            (root.intent != Intent::remote && root.intent != Intent::rush &&
             root.intent != Intent::pocket && root.intent != Intent::siege &&
             root.intent != Intent::support))
            return root.action;
        const int side = detail::lane(root.p);
        const bool direct = s1::remote(root.card->id);
        const bool locked = direct && tanking(initial,side);
        if (root.card->id == Graveyard.id && !locked) return root.action;
        auto probe = *this;
        probe.stop = refine_until();
        probe.work = 0;
        if (probe.expired()) return root.action;
        auto score = [&](const Option& a, const Field& line, const Result& r) {
            Evaluation e;
            e.open = r;
            e.future = .3 * race.progress(a,r);
            const auto price = probe.defend(a,line,e);
            return price + e.future;
        };
        auto base = initial;
        add(base,root);
        double best = score(root,base,chosen.open) + 180.;
        cr::Action action = root.action;
        constexpr std::array<cr::Cell,16> moves{{{1,0},{-1,0},{0,1},{0,-1},
            {1,1},{-1,1},{1,-1},{-1,-1},{2,0},{-2,0},{0,-2},{0,2},
            {2,1},{-2,1},{1,2},{-1,2}}};
        for (auto [dx,dy] : moves) {
            if (probe.expired()) break;
            if (direct && !locked && std::abs(dx)+std::abs(dy)>2) continue;
            int x = int(root.p.x)+dx, y = int(root.p.y)+dy;
            if (x<0 || x>=cr::columns || y<0 || y>=cr::rows || (x>=9)!=side ||
                !obs.is_legal_cell(slot,x,obs.own_row(y))) continue;
            auto trial = root;
            trial.action = cr::play(slot,x,obs.own_row(y));
            trial.p = {x+.5,y+.5};
            auto f = initial;
            add(f,trial);
            const auto r = contact::project(f,obs,horizon);
            if (r.won < chosen.open.won || r.destroyed[1] > chosen.open.destroyed[1] ||
                r.destroyed[0] < chosen.open.destroyed[0] || r.loss[1] > chosen.open.loss[1] ||
                r.loss[0]+100. < chosen.open.loss[0] || r.exposed > chosen.open.exposed+100.) continue;
            const double gain = score(trial,f,r);
            if (!probe.expired() && gain > best) {
                best = gain;
                action = trial.action;
            }
        }
        return action;
    }

    // Let a defender meet the push under tower fire. A delayed
    // interception must still work if the timing slips by one frame.
    static bool saves_by_waiting(const Result& now, const Result& later) {
        return later.won >= now.won && later.destroyed[1] <= now.destroyed[1] &&
               later.destroyed[0] >= now.destroyed[0] && later.loss[0]+100. >= now.loss[0] &&
               later.loss[1]+200. <= now.loss[1] && later.exposed <= now.exposed &&
               defense_cost(later)+250. < defense_cost(now);
    }

    cr::Action time_cover(const Option& a, const Result& now, Timer::time_point until) const {
        if (!a.card || now.loss[1] < 200. || now.won || waiting.first[1] < 2.5 ||
            race.bank + race.clock.earn(.5) >= 10. || planning_time() < 10. ||
            a.p.y >= 16. || s1::remote(a.card->id))
            return a.action;
        bool previous = false;
        for (const double delay : {.25,.5,.75,1.,1.25}) {
            if (Timer::now() >= until) break;
            auto line = initial;
            add(line,a,delay);
            const bool better = saves_by_waiting(now,contact::project(line,obs,horizon));
            if (previous && better) return cr::wait();
            previous = better;
        }
        return a.action;
    }

    // If no single answer is good enough, the next decision can
    // queue a second card before the first one appears. Compare
    // both orders. Only issue the lead, then recheck on the live board.
    static bool safer_pair(const Result& solo, const Result& pair) {
        return pair.won >= 0 && pair.destroyed[1] <= solo.destroyed[1] &&
               pair.destroyed[0] >= solo.destroyed[0] && pair.loss[0]+200. >= solo.loss[0] &&
               pair.exposed <= solo.exposed+100. &&
               (pair.loss[1]+300. <= solo.loss[1] || pair.destroyed[1] < solo.destroyed[1]);
    }

    cr::Action tandem(const Option& selected, const Result& outcome,
                      const std::vector<Evaluation>& bids, Timer::time_point until) const {
        if (outcome.won > 0 || race.bank < 2. || initial.size() > 24 ||
            (!outcome.destroyed[1] && outcome.loss[1] < 550.) || Timer::now() >= until)
            return selected.action;
        std::array<const Option*,cr::hand_size> cards{};
        for (const auto& bid : bids) {
            const auto& a = options[bid.index];
            const int slot = detail::slot_of(a);
            if (slot < 0 || cards[slot] || bid.losing_race || a.p.y >= 16. ||
                s1::remote(a.card->id) || a.card->id == Mirror.id ||
                a.card->id == ElixirCollector.id || a.stats->buildings_only.value_or(false))
                continue;
            cards[slot] = &a;
        }
        double best = defense_cost(outcome)+price(selected.cost)-150.;
        auto action = selected.action;
        for (auto* a : cards) for (auto* b : cards) {
            if (!a || !b || a == b || race.bank < a->cost + b->cost ||
                (a->card->kind == Kind::building && b->card->kind != Kind::spell && a->p.gap2(b->p) < 4.))
                continue;
            if (Timer::now() >= until) return action;
            auto project_pair = [&](double gap) {
                auto f = initial;
                add(f,*a);
                add(f,*b,gap);
                return contact::project(f,obs,horizon);
            };
            const auto quick = project_pair(.25);
            const double cost = price(a->cost+b->cost);
            if (!safer_pair(outcome,quick) || cost+defense_cost(quick) >= best) continue;
            const auto late = project_pair(.5);
            if (!safer_pair(outcome,late)) continue;
            const double total = cost+std::max(defense_cost(quick),defense_cost(late));
            if (total < best) {
                best = total;
                action = a->action;
            }
        }
        return action;
    }

    static double breach_loss(const Result& r) {
        return r.loss[1] + 2400.*r.destroyed[1] + (r.won < 0 ? 6000. : 0.);
    }

    // Recheck the actual slot after local placement refinement. A
    // cheaper interception can use up the only answer to the far lane.
    double flank_loss(const Option& root, int side) const {
        const auto& card = *race.threat;
        const double at = std::max(.25,race.their_order);
        const auto p = launch(card,side);
        auto f = initial;
        add(f,root);
        contact::deploy(f,card,card.stats,p,card.base_cost,false,at);
        const auto pushed = contact::project(f,obs,horizon);
        double loss = breach_loss(pushed);
        if (loss > 0.) {
            auto probe = *this;
            bool lost = pushed.won < 0;
            const Option attack{cr::wait(),&card,&card.stats,p,double(card.base_cost),Intent::rush,0.};
            probe.answer(root,f,attack,at,lost,&loss);
        }
        return loss;
    }

    int far_guard(const Option& root, const Result& current, const std::vector<Evaluation>& bids,
                  Timer::time_point until) const {
        if (!root.card || !race.threat || race.their_order > 1.5 || current.won ||
            current.destroyed[1] || Timer::now() >= until) return -1;
        int side = -1;
        for (int i : {0,1}) {
            const auto* u = board.lanes[i].threat;
            if (!u || u->point.y > 18.5) continue;
            if (side >= 0) return -1;
            side = 1-i;
        }
        if (side < 0 || !board.lanes[side].own || !board.lanes[side].own->position ||
            board.lanes[side].own->tower_kind == "king") return -1;
        const double risk = flank_loss(root,side);
        if (risk < current.loss[1] + 400.) return -1;
        double best = .55*risk + .45*current.loss[1] + price(root.cost) - 220.;
        int selected = -1;
        std::array<bool,cr::hand_size> tried{};
        const int spent = detail::slot_of(root);
        if (spent < 0) return -1;
        tried[spent] = true;
        for (const auto& bid : bids) {
            if (Timer::now() >= until) break;
            const auto& a = options[bid.index];
            const int slot = detail::slot_of(a);
            if (slot < 0 || tried[slot] || bid.losing_race || bid.open.won < 0 ||
                bid.open.destroyed[1] || bid.open.loss[1] > current.loss[1]+120. ||
                bid.open.loss[0]+150. < current.loss[0] || a.p.y > 16. ||
                (a.intent != Intent::guard && a.intent != Intent::spell)) continue;
            tried[slot] = true;
            const double harm = flank_loss(a,side);
            const double cost = .55*harm + .45*bid.open.loss[1] + price(a.cost);
            if (harm+350. < risk && cost < best) {
                best = cost;
                selected = bid.index;
            }
        }
        return selected;
    }

    cr::Action refine(const Evaluation& chosen, const std::vector<Evaluation>& bids) const {
        const auto& root = options[chosen.index];
        if (waiting.loss[1] < 250.) return approach(chosen);
        if (finish || screen || chosen.open.won > 0 ||
            chosen.losing_race || initial.size() > 30 || root.intent == Intent::ability ||
            (root.card && (s1::remote(root.card->id) || root.p.y > 16.)))
            return root.action;
        const auto until = refine_until();
        auto cost = [&](const Option& a, const Result& r) {
            if (!a.card) return defense_cost(r);
            auto line = initial;
            add(line,a,.25);
            const auto late = contact::project(line,obs,horizon);
            const double now = defense_cost(r);
            return price(a.cost) + now + .4 * std::max(0.,defense_cost(late) - now);
        };
        if (Timer::now() >= until) return root.action;
        double best = cost(root,chosen.open) - 160.;
        Option selected = root;
        Result outcome = chosen.open;
        std::array<bool,cr::hand_size> tried{};
        for (const auto& bid : bids) {
            const auto& base = options[bid.index];
            const int slot = detail::slot_of(base);
            if (slot < 0 || tried[slot] || base.p.y > 16. || bid.losing_race ||
                s1::remote(base.card->id) || (base.intent != Intent::guard &&
                base.intent != Intent::spell && bid.index != chosen.index))
                continue;
            tried[slot] = true;
            const int side = detail::lane(base.p);
            const auto cover = cover_cells(side);
            constexpr std::array<cr::Cell,13> near{{{0,0},{1,0},{-1,0},{0,-1},{0,1},
                    {1,-1},{-1,-1},{1,1},{-1,1},{2,0},{-2,0},{0,-2},{0,2}}};
            const int extra = base.card->kind != Kind::spell && board.lanes[side].threat ? cover.size() : 0;
            for (int i = -extra; i < int(near.size()); ++i) {
                if (Timer::now() >= until) return selected.action;
                const int x = i < 0 ? cover[i+extra][0] : int(base.p.x) + near[i][0];
                const int y = i < 0 ? cover[i+extra][1] : int(base.p.y) + near[i][1];
                if (i < 0 && std::abs(x-int(base.p.x)) + std::abs(y-int(base.p.y)) <= 2)
                    continue;
                if (x < 0 || x >= cr::columns || y < 0 || y >= 16 ||
                    !obs.is_legal_cell(slot,x,obs.own_row(y))) continue;
                auto a = base;
                a.action = cr::play(slot,x,obs.own_row(y));
                a.p = {x+.5,y+.5};
                auto line = initial;
                add(line,a);
                const auto r = contact::project(line,obs,horizon);
                if (r.won < chosen.open.won || r.destroyed[1] > chosen.open.destroyed[1] ||
                    r.destroyed[0] < chosen.open.destroyed[0] ||
                    r.loss[1] > chosen.open.loss[1] || r.loss[0]+200. < chosen.open.loss[0] ||
                    (slot != detail::slot_of(root) && r.loss[1]+300. > chosen.open.loss[1] &&
                     !cheaper_cover(a,root,r,chosen.open)) ||
                    defense_cost(r)+price(a.cost) >= best || Timer::now() >= until)
                    continue;
                const double score = cost(a,r);
                if (score < best) {
                    selected = a;
                    outcome = r;
                    best = score;
                }
            }
        }
        if (const int guard = far_guard(selected,outcome,bids,until); guard >= 0)
            return options[guard].action;
        const auto lead = tandem(selected,outcome,bids,until);
        if (!same(lead,selected.action)) return lead;
        return time_cover(selected,outcome,until);
    }

    // Reprice the part of the exchange that happens after the short
    // forecast. Compare against passing on both clocks, so that an
    // existing wave is never credited in full to a new order.
    static double extension(double played, double idle) {
        return .35 * std::clamp(played-idle,-1800.,1800.);
    }

    static constexpr int finalists = 7;
    void look_ahead(std::vector<Evaluation>& lines, int count) const {
        if (finish || screen || waiting.won || waiting.first[1] < 4. ||
            initial.size() > 20 || planning_time() < 16. ||
            Timer::now() >= stop)
            return;
        auto probe = *this;
        probe.work = 0;
        constexpr int steps = 75;
        std::array<double,finalists> gain{};
        double hold = 0.;
        for (int i = 0; i < count; ++i) {
            const auto& e = lines[i];
            const auto& a = options[e.index];
            if (!e.index && e.losing_race) return;
            if (e.open.won || e.losing_race) continue;
            auto f = initial;
            add(f,a);
            Evaluation far;
            far.open = contact::project(f,obs,steps);
            gain[i] = probe.defend(a,f,far,steps) - e.exchange;
            // A partial second pass must not favor the first few slots.
            if (probe.expired()) return;
            if (!e.index) hold = gain[i];
        }
        for (int i = 0; i < count; ++i)
            if (!lines[i].open.won && !lines[i].losing_race)
                lines[i].score += extension(gain[i],hold);
    }

    std::vector<Evaluation> analyze() {
        std::vector<Evaluation> lines;
        for (int i = 0; i < int(options.size()); ++i) {
            if (i && expired())
                break;
            lines.push_back(evaluate(i));
            if (!i) idle = lines.back().score;
        }
        const auto order = [](const auto& a, const auto& b) { return a.score>b.score; };
        combat::rank_small(lines.begin(),lines.end(),order);
        const int shortlist = std::min(finalists, int(lines.size()));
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
        combat::rank_small(lines.begin(),lines.begin()+shortlist,order);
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
        auto& hold = *std::ranges::find(lines, 0, &Evaluation::index);
        hold.follow = bank_for_defense();
        if (!timely_cover && waiting.loss[1] >= 450. && race.preview) {
            std::array<bool,cr::hand_size> tried{};
            for (int i = 0; i < shortlist && !expired(); ++i) {
                const int slot = detail::slot_of(options[lines[i].index]);
                if (slot < 0 || tried[slot]) continue;
                tried[slot] = true;
                lines[i].draw = draw_cover(lines[i]);
            }
        }
        if (obs.phase == "normal" && !finish && !screen && !waiting.won && !waiting.loss[0] &&
            !waiting.loss[1] && !waiting.exposed && initial.size() <= 20 &&
            obs.remaining_ms.value_or(180000) >= 15000) {
            std::array<bool,cr::hand_size> offered{};
            for (int i = 0; i < shortlist && !expired(); ++i) {
                const int slot = detail::slot_of(options[lines[i].index]);
                if (slot < 0 || offered[slot])
                    continue;
                offered[slot] = true;
                lines[i].draw = preview_pressure(lines[i]);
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
        if (!finish && !screen && !waiting.won && !waiting.loss[1] && !waiting.exposed) {
            const int n = std::min(3,shortlist);
            std::array<double,3> gain{};
            for (int i = 0; i < n && !expired(); ++i) {
                if (lines[i].score + 500. < lines.front().score) break;
                const int j = escort(lines[i],lines,shortlist);
                if (j >= 0) gain[i] = continuation(lines[i],lines[j]);
            }
            if (!expired())
                for (int i = 0; i < n; ++i)
                    lines[i].follow = std::max(lines[i].follow,gain[i]);
        }
        if (!finish && !screen && !waiting.won && waiting.loss[1] < 250. &&
            !waiting.exposed) {
            auto replies = *this;
            replies.work = 0;
            for (int i = 0; i < shortlist && replies.work < 16 && !replies.expired(); ++i)
                lines[i].follow = std::max(lines[i].follow,replies.punish(lines[i]));
        }
        for (int i = 0; i < shortlist; ++i)
            lines[i].score += std::max(lines[i].draw,lines[i].follow);
        look_ahead(lines,shortlist);
        combat::rank_small(lines.begin(),lines.begin()+shortlist,order);
        return lines;
    }
};
} // namespace plans
