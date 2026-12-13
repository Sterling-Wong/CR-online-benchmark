// Tactical evaluation for the official Expert and Master packages.
#pragma once
#include "cards.hpp"
#include "cr_arena.hpp"
#include "profile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace s1 {
using namespace cr::cards;

struct Position {
    double x, y;
};
inline int lane(Position p) { return p.x >= 9; }
inline double lane_x(int side) { return side ? 14.5 : 3.5; }
inline double distance_squared(Position a, Position b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}
inline Position position(const cr::Observation& obs, cr::Point point) {
    return {point[0] / 1000., obs.own_y(point[1]) / 1000.};
}
inline Position cell_position(const cr::Observation& obs, cr::Cell cell) {
    return {cell[0] + .5, obs.own_row(cell[1]) + .5};
}
inline double hit_rate(const Stats& stats) {
    return 1000. * stats.ranked_damage.value_or(120) / std::max(550, stats.hit_speed_ms.value_or(1250));
}
inline bool remote(cr::Id id) {
    return id == Miner.id || id == GoblinDrill.id || id == GoblinBarrel.id || id == Graveyard.id;
}
inline bool siege(cr::Id id) { return id == Mortar.id || id == Xbow.id; }

// Forecast a future draw from our own revealed cycle counter. A
// known form never makes the preview available as a first play.
inline const Stats* draw_stats(const cr::Player& player, const Card* next) {
    if (!next) return nullptr;
    for (const auto& e : player.evolutions)
        if (e.card_id == next->id && e.ready.value_or(false))
            if (const auto* evolved = find_stats(next->id,1))
                return evolved;
    return &next->stats;
}

// Only completed, publicly visible exchanges contribute to the prior.
// Repeated pushes in one lane must not count a single defense twice.
struct Reactions {
    struct Attack {
        int tick = -1;
        bool answered = false;
        int side = 0;
    };
    std::array<Attack, 2> pending{};
    std::array<Attack, 4> recent{};
    int size = 0;
    void settle(int tick) {
        for (auto& a : pending) {
            if (a.tick < 0 || tick <= a.tick + 50)
                continue;
            std::rotate(recent.begin(), recent.begin() + 1, recent.end());
            recent.back() = a;
            size = std::min(4, size + 1);
            a = {};
        }
    }
    double quick() const {
        return (1. + std::ranges::count(recent, true, &Attack::answered)) / (2. + size);
    }
    void observe(const cr::Observation& obs, const cr::Event& event) {
        const auto* c = find(event.card_id.value_or(0));
        if (!c || !event.position || !event.owner)
            return;
        const Position p = position(obs, *event.position);
        const int side = lane(p);
        if (*event.owner == obs.owner) {
            const bool direct = remote(c->id) && p.y >= 20.;
            const bool fast = c->id == Prince.id || c->id == Assassin.id ||
                              (c->stats.buildings_only.value_or(false) && c->id != IceGolemite.id);
            if ((direct || (fast && c->kind == Kind::troop && p.y >= 13.)) &&
                std::abs(p.x - 9.) > 1.85 && pending[side].tick < 0)
                pending[side] = {event.tick, false, side};
            return;
        }
        if (remote(c->id) || c->stats.buildings_only.value_or(false))
            return;
        const double depth = 32. - p.y;
        const bool guard = c->kind == Kind::spell ? depth >= 4. && depth <= 22. :
                                                     depth >= 4. && depth <= 15.75;
        if (!guard)
            return;
        // A spell can reveal its destination after the response
        // window closed. Revisit its original exchange without
        // charging the spell or incrementing the sample count again.
        auto match = [&](Attack& a) {
            const int lag = event.tick - a.tick;
            if (a.tick < 0 || a.answered || lag < 20 || lag > 50 ||
                (a.side != side && std::abs(p.x - 9.) > 1.85)) return false;
            a.answered = true;
            return true;
        };
        if (match(pending[side]) || match(pending[1-side])) return;
        if (event.event_type == "action_position_revealed")
            for (auto& a : recent)
                if (match(a)) break;
    }
};

// Record the start and the observed cost of a response separately.
// A sunk payment does not tell us that the lane is open.
struct Assault {
    cr::Id core = 0, answer = 0;
    int side = 0, start = -1, answered_at = -1;

    bool active(int tick) const {
        return core && start <= tick && tick - start <= 240;
    }
    void update(const cr::Observation& obs, const cr::Event& event) {
        const Card* c = find(event.card_id.value_or(0));
        if (!event.position || !event.owner || !c)
            return;
        const auto p = position(obs,*event.position);
        if (*event.owner == obs.owner) {
            if (std::abs(p.x - 9.) < 1.75)
                return;
            const bool direct = remote(c->id) && p.y >= 20.;
            const bool bridge = p.y >= 12.5 && c->kind == Kind::troop &&
                ((c->stats.buildings_only.value_or(false) && c->id != IceGolemite.id) ||
                 c->id == Prince.id || c->id == Assassin.id || c->stats.ranked_hitpoints.value_or(0) >= 2500);
            if (direct || bridge || (siege(c->id) && p.y >= 11.))
                *this = {c->id,0,lane(p),event.tick};
            return;
        }
        if (!active(event.tick) || event.tick - start > 130 || remote(c->id) ||
            c->stats.buildings_only.value_or(false) || (lane(p) != side && std::abs(p.x-9.) > 2.) ||
            p.y < (c->kind == Kind::spell ? 11. : 16.))
            return;
        if (event.tick >= answered_at) {
            answer = c->id;
            answered_at = event.tick;
        }
    }
};

// Remember a possible reply, never an order. A card in the other
// lane can teach the same placement after reflecting its column.
struct Defenses {
    struct Attack { cr::Id card = 0; int tick = 0; };
    struct Block { cr::Id card; Position point; int lag; };
    std::array<Attack,2> pending{};
    // One most recent response per distinct attacking card.
    std::vector<std::pair<cr::Id, Block>> prior;

    const Block* response(cr::Id attack) const {
        for (const auto& [id, block] : prior)
            if (id == attack) return &block;
        return nullptr;
    }

    void remember(cr::Id attack, Block reply) {
        for (auto& [id, block] : prior)
            if (id == attack) {
                block = reply;
                return;
            }
        prior.emplace_back(attack,reply);
    }

    void observe(const cr::Observation& obs,const cr::Event& e) {
        const auto* c = find(e.card_id.value_or(0));
        if (!c || !e.owner || !e.position) return;
        auto p = position(obs,*e.position);
        const int side = lane(p);
        if (*e.owner == obs.owner) {
            if (p.y >= 12.5 && std::abs(p.x-9.) >= 1.75 &&
                (c->kind == Kind::troop || remote(c->id))) {
                // An escort sent before the first response arrives is
                // part of the same push. Remember what drew the guard.
                auto& lead = pending[side];
                const auto* core = find(lead.card);
                if (core && core->base_cost >= 3 && c->base_cost <= 2 &&
                    e.tick >= lead.tick && e.tick-lead.tick <= 25)
                    return;
                lead = {c->id,e.tick};
            }
            return;
        }
        if (remote(c->id) || p.y < (c->kind == Kind::spell ? 11. : 16.) || c->stats.buildings_only.value_or(false) ||
            c->id == ElixirCollector.id || c->id == Mirror.id)
            return;
        for (int i : {side,1-side}) {
            auto& attack = pending[i];
            const int lag = e.tick-attack.tick;
            if (!attack.card || lag<20 || lag>80 || (side!=i && std::abs(p.x-9.)>2.)) continue;
            if (i) p.x = 18.-p.x;
            remember(attack.card,{c->id,p,lag});
            attack = {};
            break;
        }
    }
};

struct Ledger {
    Defenses defenses;
    Assault assault;
    Reactions reactions;
    int tick = 0;
    cr::Id sequence = 0;
    int plays = 0;
    int own_remote_plays = 0;
    std::array<cr::Id, 4> recent{};
    double lower = 6., upper = 6.;
    // One receipt per public order. Only a delayed location needs
    // its original tick, and revealing it never pays for a second play.
    struct Payment { std::string id; int pending_tick; };
    std::vector<Payment> paid_events;
    std::map<cr::Id, int> seen;

    // Confirm the visible hand and four recent draws form one
    // unambiguous cycle. The preview fixes the order of the queue.
    bool full_cycle(const cr::Player& player) const {
        if (player.hand.size() != 4 || player.next_card != recent.front())
            return false;
        cr::Id ids[8];
        int used = 0;
        for (int i = 0; i < 4; ++i)
            for (auto id : {player.hand[i], recent[i]}) {
                if (!id || id == Mirror.id || std::find(ids,ids+used,id) != ids+used)
                    return false;
                ids[used++] = id;
            }
        return true;
    }

    void refill(int next, double multiplier) {
        double gained = std::max(0, next - tick) * multiplier / 56.;
        lower = std::min(10., lower + gained);
        upper = std::min(10., upper + gained);
        tick = std::max(tick, next);
    }

    void update(const cr::Observation& obs) {
        const double multiplier = obs.elixir_multiplier.value_or(1.);
        const bool active_frame = obs.tick >= tick;
        const double death_income = active_frame ? observe_our_deaths(obs) : 0.;
        // A death and a revealed purchase can share a frame. Pay first for
        // the lower bound and last for the upper bound to allow either order.
        lower = std::min(10., lower + death_income);
        for (const auto& event : obs.events) {
            if (event.seq <= sequence)
                continue;
            sequence = event.seq;
            const auto& native = event.data.get("native_event_id");
            // A spell can reveal its target after it has already been
            // charged. Credit the original timing without paying twice.
            if (event.event_type == "action_position_revealed" && !native.is_null() &&
                event.owner == 1-obs.owner && event.position) {
                const auto it = std::ranges::find(paid_events,native.as<std::string>(),&Payment::id);
                if (it != paid_events.end() && it->pending_tick >= 0) {
                    auto located = event;
                    located.tick = it->pending_tick;
                    defenses.observe(obs,located);
                    reactions.observe(obs,located);
                    assault.update(obs,located);
                    it->pending_tick = -1;
                }
                continue;
            }
            if (event.event_type != "action_executed" && event.event_type != "card_revealed")
                continue;
            if (!native.is_null()) {
                auto id = native.as<std::string>();
                if (std::ranges::find(paid_events,id,&Payment::id) != paid_events.end())
                    continue;
                const bool pending = !event.position && event.owner == 1-obs.owner;
                paid_events.push_back({std::move(id),pending ? event.tick : -1});
            }
            if (!event.owner)
                continue;
            const auto id = event.card_id.value_or(0);
            reactions.settle(event.tick);
            reactions.observe(obs, event);
            defenses.observe(obs,event);
            assault.update(obs,event);
            if (*event.owner == obs.owner) {
                own_remote_plays += remote(id);
                std::rotate(recent.begin(), recent.begin() + 1, recent.end());
                recent.back() = id;
                continue;
            }
            refill(std::min(event.tick, obs.tick), multiplier);
            const auto& cost = event.data.get("effective_cost");
            if (const auto* card = find(id)) {
                seen[id] = ++plays;
                // A concealed Mirror reveal leaves the copied card and its cost unknown.
                const double low_cost = id == Mirror.id ? 2. : std::max(0, card->base_cost);
                const double high_cost = id == Mirror.id ? 10. : low_cost;
                lower = std::max(0., lower - (cost.is_null() ? high_cost : cost.number()));
                upper = std::max(0., upper - (cost.is_null() ? low_cost : cost.number()));
            } else if (!event.data.get("ability_id").is_null()) {
                lower = std::max(0., lower - (cost.is_null() ? 3. : cost.number()));
                upper = std::max(0., upper - (cost.is_null() ? 1. : cost.number()));
            }
        }
        reactions.settle(obs.tick);
        refill(obs.tick, multiplier);
        if (active_frame)
            debit_observed_skills(obs);
        upper = std::min(10., upper + death_income);
    }

    bool out_of_cycle(cr::Id id) const {
        auto it = seen.find(id);
        return it != seen.end() && plays - it->second < 4;
    }
    double estimate() const { return (lower + upper) * .5; }

private:
    struct DeathReward { cr::Id id; double amount; };
    std::vector<DeathReward> our_rewards;
    int reward_tick = -1;

    double observe_our_deaths(const cr::Observation& obs) {
        if (obs.tick <= reward_tick)
            return 0.;
        double income = 0.;
        if (obs.tick == reward_tick + 5)
            for (const auto& prior : our_rewards) {
                const auto live = std::ranges::find_if(obs.entities, [&](const auto& unit) {
                    return unit.owner == obs.owner && unit.entity_id == prior.id &&
                           unit.hitpoints.value_or(unit.max_hitpoints.value_or(1)) > 0;
                });
                // Our own visible bodies cannot leave scope in ordinary play.
                // The paying forms have no expiry and split into new IDs.
                if (live == obs.entities.end())
                    income += prior.amount;
            }
        our_rewards.clear();
        reward_tick = obs.tick;
        for (const auto& unit : obs.entities)
            if (unit.owner == obs.owner && unit.entity_kind == "character" && unit.position &&
                unit.hitpoints.value_or(unit.max_hitpoints.value_or(0)) > 0)
                if (const double amount = combat::death_elixir(unit.name); amount > 0.)
                    our_rewards.push_back({unit.entity_id, amount});
        return income;
    }

    struct SkillMarker {
        std::string_view name, kind;
        int cost;
    };

    // Only effects tied to a paid skill in this ruleset. Do not infer
    // a purchase from movement, lost visibility or ordinary projectiles.
    static constexpr std::array skill_markers{
        SkillMarker{"BerserkerHero_BearForm", "character", 3},
        SkillMarker{"DarkPrinceHero_Walking", "character", 3},
        SkillMarker{"EliteArcherHero_Dummy", "character", 2},
        SkillMarker{"MightyMinerBomb", "building", 1},
        SkillMarker{"MusketeerTurret", "building", 3},
        SkillMarker{"ChampionGuard", "character", 3},
        SkillMarker{"BarbLogHeroProjectileReRolling", "projectile", 1},
    };

    static constexpr int duplicate_window = 32;
    struct MarkersSeen {
        std::vector<cr::Id> entities;
        int last_first_seen = -duplicate_window;
    };
    std::array<MarkersSeen, skill_markers.size()> seen_markers{};

    // Normal hits can only deplete the Hero Knight's shield. The
    // first positive sample or a refill identifies a two-elixir cast.
    std::map<cr::Id,int> knight_shields;

    void debit_observed_skills(const cr::Observation& obs) {
        for (const auto& entity : obs.entities) {
            if (entity.owner != 1 - obs.owner)
                continue;
            if (entity.name == "KnightHero" && entity.shield) {
                auto& last = knight_shields[entity.entity_id];
                if (*entity.shield > last) {
                    lower = std::max(0.,lower-2.);
                    upper = std::max(0.,upper-2.);
                }
                last = *entity.shield;
                continue;
            }
            for (std::size_t i = 0; i < skill_markers.size(); ++i) {
                const auto& marker = skill_markers[i];
                if (entity.name != marker.name || entity.entity_kind != marker.kind)
                    continue;
                auto& history = seen_markers[i];
                if (std::ranges::find(history.entities,entity.entity_id) == history.entities.end()) {
                    history.entities.push_back(entity.entity_id);
                    if (obs.tick - history.last_first_seen >= duplicate_window) {
                        lower = std::max(0., lower - marker.cost);
                        upper = std::max(0., upper - marker.cost);
                    }
                    history.last_first_seen = obs.tick;
                }
                break;
            }
        }
    }
};

struct Unit {
    const cr::Entity* entity;
    const Stats* stats;
    Position point;
    bool flying;
    double health;
    double material;
    double dps() const { return stats ? hit_rate(*stats) : 150.; }
};

struct Lane {
    const cr::Tower* own = nullptr;
    const cr::Tower* enemy = nullptr;
    const Unit* threat = nullptr;
    double danger = 0.;
    double support = 0.;
    double defense = 0.;
    double attack = 0.;
};

struct Board {
    const cr::Observation& obs;
    std::vector<Unit> units;
    std::array<Lane, 2> lanes;
    bool late;
    int focus = 0;

    explicit Board(const cr::Observation& view) : obs(view),
        late(view.phase == "overtime" || view.remaining_ms.value_or(180000) < 25000) {
        for (const auto& tower : obs.towers) {
            if (!tower.active.value_or(false) || !tower.position || tower.tower_kind == "king")
                continue;
            auto& side = lanes[lane(position(obs, *tower.position))];
            (tower.owner == obs.owner ? side.own : side.enemy) = &tower;
        }
        for (const auto& tower : obs.towers) {
            if (!tower.active.value_or(false) || !tower.position || tower.tower_kind != "king")
                continue;
            for (auto& side : lanes) {
                auto& slot = tower.owner == obs.owner ? side.own : side.enemy;
                if (!slot)
                    slot = &tower;
            }
        }

        for (const auto& entity : obs.entities) {
            if (!entity.position || (entity.entity_kind != "character" && entity.entity_kind != "building"))
                continue;
            const auto* stats = find_by_unit(entity.name);
            if (!stats)
                stats = combat::elixir_split_stats(entity.name);
            const bool deploying = entity.deployment_runtime &&
                                   entity.deployment_runtime->remaining_native_ms.value_or(0) > 0;
            const int estimated = deploying && stats ? stats->ranked_hitpoints.value_or(0) : 0;
            // Visible characters sometimes lack a current HP sample even after deployment.
            const int hitpoints = entity.hitpoints.value_or(entity.max_hitpoints.value_or(estimated));
            if (hitpoints <= 0)
                continue;
            const double health = hitpoints + entity.shield.value_or(0);
            double material = std::clamp((health / 950. + (stats ? hit_rate(*stats) : 150.) / 245.) * .85,
                                         .20, 5.);
            if (stats && stats->buildings_only.value_or(false))
                material *= 1.18;
            units.push_back({&entity, stats, position(obs, *entity.position), airborne(entity.name),
                             health, material});
        }
        for (const auto& unit : units) {
            const auto p = unit.point;
            auto& side = lanes[lane(p)];
            if (unit.entity->owner == obs.owner) {
                if (p.y > 10.5)
                    side.support += unit.material * (p.y > 15 ? 1. : .55);
                if (p.y < 15.5 && unit.entity->entity_kind == "character")
                    side.defense += unit.material;
                continue;
            }
            // A siege building can acquire our tower without crossing the
            // river. Offer a screen during deployment, before it locks on.
            bool covers_tower = false;
            if (unit.entity->entity_kind == "building" && unit.stats && side.own &&
                unit.stats->ranked_damage.value_or(0) > 0 && unit.stats->targets_ground.value_or(false)) {
                const auto d = distance_squared(p, position(obs, *side.own->position));
                const double reach = unit.stats->range.value_or(0) / 1000. + 1.5;
                const double blind = unit.stats->minimum_range.value_or(0) / 1000.;
                covers_tower = d <= reach * reach && d >= blind * blind;
            }
            if (covers_tower || (p.y < 19 && (unit.entity->entity_kind == "character" || p.y < 14))) {
                const double range = unit.stats ? unit.stats->range.value_or(1500) / 1000. : 1.5;
                const double urgency = covers_tower ? 1.35 : std::clamp((19. + std::min(3., range) - p.y) / 10., .12, 1.5);
                const double pressure = unit.material * urgency;
                side.danger += pressure;
                if (!side.threat || unit.point.y < side.threat->point.y)
                    side.threat = &unit;
            }
            if (p.y > 15)
                side.attack += unit.material * std::clamp((p.y - 12.) / 8., .2, 1.);
        }
        auto priority = [&](int index) {
            const auto& side = lanes[index];
            const double hp = side.enemy ? side.enemy->hitpoints.value_or(4858) : 7500.;
            double king = side.enemy && side.enemy->tower_kind == "king" ? 3.4 : 0.;
            return (4858. - hp) / (late ? 850. : 1300.) + .43 * side.support - .34 * side.attack -
                   .32 * residual(side) - king;
        };
        focus = priority(1) > priority(0);
    }

    static double residual(const Lane& side) {
        if (!side.threat)
            return 0.;
        const double support = side.threat->flying ? .18 : .56;
        return std::max(0., side.danger - support * side.defense);
    }
};

struct Candidate {
    cr::Action action;
    const Card* card = nullptr;
    const Stats* stats = nullptr;
    Position point{};
    double score = 0.;
    double cost = 0.;
    double spell_damage = 0.;
};

inline std::optional<cr::Cell> nearest(const cr::Observation& obs, const std::vector<cr::Cell>& cells,
                                       Position ideal, double tolerance) {
    const auto delta = [&](cr::Cell cell) { return distance_squared(cell_position(obs, cell), ideal); };
    const auto cell = std::ranges::min_element(cells, {}, delta);
    if (cell == cells.end() || delta(*cell) > tolerance * tolerance)
        return std::nullopt;
    return *cell;
}

inline double deploy_distance(const Unit& unit, Position point, const Stats& stats) {
    double range = stats.range.value_or(1000) / 1000.;
    return std::max(0., std::sqrt(distance_squared(unit.point, point)) - range);
}

inline double defense_value(const Board& board, const Card& card, const Stats& stats,
                            Position point, int side, double cost) {
    const auto& lane = board.lanes[side];
    if (!lane.threat)
        return -5.;
    const Unit& threat = *lane.threat;
    const bool building = card.kind == Kind::building;
    // A ground building can divert a Balloon without dealing any damage.
    const bool pull = building && threat.stats && threat.stats->buildings_only.value_or(false);
    const bool can_hit = !threat.flying || stats.targets_air.value_or(false);
    if (!can_hit && !pull)
        return -5.;
    if (stats.buildings_only.value_or(false))
        return -5.;
    const double residual = Board::residual(lane);
    const double distance = deploy_distance(threat, point, stats);
    if (building && !pull && distance > 3.5)
        return -5.;
    const bool swarm = stats.count.value_or(1) >= 3;
    const bool vulnerable = swarm && threat.stats && threat.stats->splash.value_or(false);
    const bool safe_air = stats.flying.value_or(false) && threat.stats &&
                          !threat.stats->targets_air.value_or(false);
    const double damage = hit_rate(stats) * std::min(4, stats.count.value_or(1));
    const double coverage = can_hit ? std::clamp(damage / std::max(160., threat.dps()), .2, 2.5) : 0.;
    const double urgent = std::clamp((14.5 - threat.point.y) * .44, -.8, 3.2);
    const double own_hp = lane.own ? lane.own->hitpoints.value_or(4858) : 4858;
    return -2.9 + std::min(7.5, residual * 1.9) + urgent + coverage * 1.6 +
           (pull ? 2.5 : 0.) + (safe_air ? 1.8 : 0.) - (vulnerable ? 2.4 : 0.) -
           .74 * cost - .63 * distance + (own_hp < 1000 ? 1. : 0.);
}

inline double spell_damage(const Card& card, const Stats& stats) {
    if (card.id == Poison.id)
        return 750.;
    if (card.id == Earthquake.id)
        return 3. * 130.;
    if (card.id == Tornado.id)
        return 130.;
    if (card.id == Rage.id)
        return 190.;
    return stats.ranked_damage.value_or(0) * std::clamp(stats.damage_waves.value_or(1), 1, 3);
}

inline double unit_damage(const Card& card, double damage, bool building) {
    return card.id == Earthquake.id && building ? 3.5 * damage : damage;
}

inline bool spell_hits(const Card& card, Position point, Position target, double radius, double padding = 0.) {
    if (card.id == Log.id || card.id == BarbLog.id) {
        const double path = card.id == Log.id ? 10.1 : 4.5;
        const double forward = target.y - point.y;
        return std::abs(point.x - target.x) <= radius + padding &&
               forward >= -.6 - padding && forward <= path + .6 + padding;
    }
    const double reach = radius + padding;
    return distance_squared(point, target) <= reach * reach;
}

inline Position barrel_target(const Unit& unit) {
    auto point = unit.point;
    if (unit.stats && unit.entity->entity_kind == "character" && point.y > 8. &&
        unit.stats->buildings_only.value_or(false)) {
        // Fast tower attackers keep approaching while the barrel starts rolling.
        point.y -= std::min(1.05, unit.stats->move_speed.value_or(0) * .008);
    }
    return point;
}

// Approximate the three successive strikes with a snapshot. Each target
// can be hit once. HP includes shields, with closer targets first on ties.
struct LightningTarget {
    double hp = 0., distance = 0.;
    const Unit* unit = nullptr;
    const cr::Tower* tower = nullptr;
};

inline auto lightning_targets(const Board& board, Position point, double radius) {
    std::array<LightningTarget, 3> targets{};
    auto offer = [&](LightningTarget hit) {
        for (auto& other : targets)
            if (hit.hp > other.hp || (hit.hp == other.hp && hit.distance < other.distance))
                std::swap(hit, other);
    };
    for (const auto& unit : board.units)
        if (unit.entity->owner != board.obs.owner && spell_hits(Lightning, point, unit.point, radius))
            offer({unit.health, distance_squared(point, unit.point), &unit, nullptr});
    for (const auto& t : board.obs.towers) {
        if (t.owner == board.obs.owner || !t.position || !t.active.value_or(false) || t.hitpoints.value_or(0) <= 0)
            continue;
        auto p = position(board.obs, *t.position);
        if (spell_hits(Lightning, point, p, radius, .9))
            offer({double(*t.hitpoints), distance_squared(point, p), nullptr, &t});
    }
    return targets;
}

inline double spell_score(const Board& board, const Ledger& ledger, const Card& card,
                          const Stats& stats, Position point, double cost, double damage) {
    const double radius = stats.spell_radius.value_or(2000) / 1000.;
    double value = -1.48 * cost;
    std::array<LightningTarget, 3> hits{};
    if (card.id == Lightning.id)
        hits = lightning_targets(board, point, radius);
    for (const auto& unit : board.units) {
        if (unit.entity->owner == board.obs.owner ||
            (unit.flying && !stats.targets_air.value_or(card.id == Rage.id)) ||
            !spell_hits(card, point, card.id == BarbLog.id ? barrel_target(unit) : unit.point, radius))
            continue;
        if (card.id == Lightning.id && std::ranges::find(hits, &unit, &LightningTarget::unit) == hits.end())
            continue;
        const bool building = unit.entity->entity_kind == "building";
        const double damage_fraction = std::min(1., unit_damage(card, damage, building) / unit.health);
        value += std::min(3.5, unit.material) * damage_fraction * (unit.point.y < 15. ? 2.7 : 1.85);
    }
    for (const auto& tower : board.obs.towers) {
        if (tower.owner == board.obs.owner || !tower.position || !tower.active.value_or(false) ||
            !tower.hitpoints || !spell_hits(card, point, position(board.obs, *tower.position), radius, .9))
            continue;
        if (card.id == Lightning.id && std::ranges::find(hits, &tower, &LightningTarget::tower) == hits.end())
            continue;
        const bool king = tower.tower_kind == "king";
        const bool awake = !king || tower.hitpoints != tower.max_hitpoints ||
                           board.obs.own_player().crowns > 0;
        const double crown_damage = card.ranked_crown_damage;
        if (crown_damage > 0 && *tower.hitpoints <= crown_damage)
            return king ? 180. : 100.;
        if (!awake)
            value -= 4.5;
        else {
            const bool finishing = board.late && *tower.hitpoints <= 2.5 * crown_damage;
            value += crown_damage / (finishing ? 75. : 190.);
            if (finishing && ledger.estimate() < 5.)
                value += 1.;
        }
    }
    const auto& side = board.lanes[lane(point)];
    if (card.id == Freeze.id && point.y > 20.)
        value += std::min(8.5, side.support * 1.45);
    if (card.id == Rage.id && point.y > 13.)
        value += std::min(5.2, side.support * .8);
    return value;
}

inline double skill_score(const Board& board, const cr::Ability& ability, const Unit& source) {
    double allies = 0., enemies = 0.;
    for (const auto& unit : board.units) {
        if (&unit == &source || distance_squared(source.point, unit.point) > 18.)
            continue;
        if (unit.entity->owner == board.obs.owner)
            allies += unit.material;
        else
            enemies += unit.material;
    }
    double value = -1.8 * ability.elixir_cost.value_or(2.);
    const auto& side = board.lanes[lane(source.point)];
    const double tower_distance = side.enemy && side.enemy->position
        ? distance_squared(source.point, position(board.obs, *side.enemy->position)) : 999.;
    const auto& id = ability.ability_id;
    if (id == "MightyMinerLaneSwitch")
        return value + (tower_distance > 16. ? std::min(8., 2.6 * enemies) : -3.);
    if (id == "MiniPekkHeroAbility")
        return value + (enemies < 2. && tower_distance > 14. ? 5.5 : -2.);
    if (id == "Knight_hero_Ability")
        return value + std::min(8., 1.8 * enemies + 1.1 * allies);
    if (source.health < 200.)
        return -5.;
    return value + std::min(7.5, 1.6 * enemies + .38 * allies) + (tower_distance < 25. ? 3.8 : 0.);
}

inline double attack_value(const Board& board, const Ledger& ledger, const Card& card,
                           const Stats& stats, int side, double elixir, double cost, Position p) {
    const auto& push = board.lanes[side];
    const double risk = std::max(Board::residual(board.lanes[0]), Board::residual(board.lanes[1]));
    const bool win_condition = remote(card.id) || siege(card.id) || stats.buildings_only.value_or(false) ||
                               card.id == RamRider.id;
    const bool committed = ledger.upper < 4.5 || push.support > 2.3;
    const double reserve = win_condition && committed ? 6.3 : 8.3;
    double value = (elixir - reserve) * 1.15 - .33 * cost - std::min(7., .62 * risk);
    value += side == board.focus ? 1.0 : -.53;
    const double own_recovery = std::min(10., elixir - cost +
                                         board.obs.elixir_multiplier.value_or(1.));
    if (risk > 1.5)
        value -= std::max(0., 3.5 - own_recovery) * .85;
    if (win_condition) {
        value += .9 + std::min(2.1, push.support * .44) - .38 * push.attack;
        value += std::clamp((4.5 - ledger.estimate()) * .42, -.8, 1.65);
        if (ledger.out_of_cycle(Log.id) && (card.id == GoblinBarrel.id || card.id == GoblinDrill.id))
            value += .85;
        if (ledger.out_of_cycle(Cannon.id) && stats.buildings_only.value_or(false))
            value += .75;
        if (card.id == Graveyard.id && push.support < 2.4)
            value -= 3.0;
        if (p.y < 8. && cost >= 5. && !remote(card.id))
            value += .7 - .22 * push.support;
        if (p.y > 13. && p.y < 18. && cost >= 6. && !committed)
            value -= 2.4;
    } else if (push.support > 2. && p.y > 8. && p.y < 16.) {
        value += std::min(1.7, push.support * .3);
        if (stats.range.value_or(0) > 3500)
            value += .65;
    }
    if (elixir > 9.4)
        value += (elixir - 9.4) * 4.;
    return value;
}

inline std::vector<Candidate> candidates(const Board& board, const Ledger& ledger) {
    const auto& obs = board.obs;
    const double elixir = obs.effective_elixir.value_or(0.);
    std::vector<Candidate> actions;
    for (const auto& ability : obs.own_player().abilities) {
        const double cost = ability.elixir_cost.value_or(0.);
        if (cost > elixir || !ability.available.value_or(true) ||
            ability.remaining_cooldown_ms.value_or(0) > 0 || ability.charges.value_or(1) < 1 ||
            std::ranges::find(obs.ability_sources, ability.source_entity) == obs.ability_sources.end())
            continue;
        for (const auto& unit : board.units) {
            if (unit.entity->owner == obs.owner && unit.entity->entity_id == ability.source_entity) {
                actions.push_back({cr::activate_ability(ability.source_entity, ability.ability_id), nullptr,
                                   nullptr, unit.point, skill_score(board, ability, unit), cost});
                break;
            }
        }
    }

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& placement = obs.placements[slot];
        if (!obs.hand_slots[slot] || !placement)
            continue;
        const auto id = placement->effective_card_id.value_or(placement->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card || id == Mirror.id)
            continue;
        const int form = placement->form_code.value_or(0);
        const auto* variant = find_stats(id, form);
        const auto& stats = variant ? *variant : card->stats;
        const double cost = placement->effective_cost.value_or(card->base_cost);
        if (cost > elixir)
            continue;

        const auto cells = obs.legal_cells(slot);
        const std::size_t first = actions.size();
        auto add = [&](cr::Cell cell, double score, double damage = 0.) {
            if (form > 0 && score < 90.)
                score += .48;
            const auto action = cr::play(slot, cell[0], cell[1]);
            for (std::size_t i = first; i < actions.size(); ++i) {
                const auto& play = std::get<cr::Play>(actions[i].action);
                if (play.cell == cell) {
                    actions[i].score = std::max(actions[i].score, score);
                    return;
                }
            }
            actions.push_back({action, card, &stats, cell_position(obs, cell), score, cost, damage});
        };

        if (card->kind == Kind::spell && !remote(id)) {
            const double damage = spell_damage(*card, stats);
            if (damage <= 0.)
                continue;
            auto cast = [&](Position ideal) {
                if (id == Log.id)
                    ideal.y = std::max(0., ideal.y - 7.4);
                if (const auto cell = nearest(obs, cells, ideal, 2.5)) {
                    const Position point = cell_position(obs, *cell);
                    add(*cell, spell_score(board, ledger, *card, stats, point, cost, damage), damage);
                }
            };
            for (const auto& tower : obs.towers) {
                if (tower.owner == obs.owner || !tower.position || !tower.active.value_or(false))
                    continue;
                auto p = position(obs, *tower.position);
                if (id == Log.id) {
                    // The frontmost legal row can reach a princess tower.
                    // One row farther back cannot. Score every unit in the path.
                    if (const auto cell = nearest(obs, cells, {p.x, p.y - 11.}, 1.5)) {
                        const auto start = cell_position(obs, *cell);
                        add(*cell, spell_score(board, ledger, *card, stats, start, cost, damage), damage);
                    }
                    continue;
                }
                cast(p);
                // Cast just in front of the Princess Tower to catch support troops.
                p.y -= 1.55;
                cast(p);
            }
            int considered = 0;
            for (const auto& unit : board.units) {
                if (unit.entity->owner == obs.owner)
                    continue;
                if (considered++ >= 18)
                    break;
                if (id == BarbLog.id) {
                    const auto target = barrel_target(unit);
                    cast({target.x, std::max(.5, target.y - 1.45)});
                    cast({target.x, std::max(.5, target.y - 3.05)});
                    continue;
                }
                const double lead = unit.entity->entity_kind == "character" && id != Log.id ? .9 : 0.;
                cast({unit.point.x, unit.point.y - lead});
            }
            continue;
        }

        for (int side : {board.focus, 1 - board.focus}) {
            const auto& push = board.lanes[side];
            const bool building = card->kind == Kind::building;
            const double x = lane_x(side);
            if (remote(id)) {
                if (!push.enemy || !push.enemy->position)
                    continue;
                auto target = position(obs, *push.enemy->position);
                const bool alternate = (ledger.own_remote_plays % 2) != 0;
                const double outward = side ? 1. : -1.;
                target.x += outward * (alternate ? -.8 : 1.);
                target.y += alternate ? .8 : -.75;
                if (id == Graveyard.id) {
                    target.x += outward * 1.4;
                    target.y -= 1.1;
                }
                if (const auto cell = nearest(obs, cells, target, 2.8))
                    add(*cell, attack_value(board, ledger, *card, stats, side, elixir, cost, target));
                continue;
            }

            if (push.threat) {
                const auto threat = push.threat->point;
                const double reach = std::clamp(stats.range.value_or(1000) / 1000., 1.4, 4.3);
                const double forward = std::clamp(threat.y - reach, 2.5, 14.5);
                const double inside = (threat.x + 9.) / 2.;
                const std::array spots = {
                    Position{building ? (side ? 9.5 : 8.5) : threat.x, building ? 11.5 : forward},
                    Position{building ? (side ? 10.5 : 7.5) : inside, building ? 9.5 : forward},
                    Position{building ? (side ? 10.5 : 7.5) : x, std::max(3.5, forward - 2.)},
                    // A cheap middle pull is also a candidate when a fast unit
                    // is crossing and the line toward our tower is exposed.
                    Position{side ? 9.5 : 8.5, 10.5},
                };
                for (auto spot : spots) {
                    if (const auto cell = nearest(obs, cells, spot, 2.8)) {
                        const auto p = cell_position(obs, *cell);
                        add(*cell, defense_value(board, *card, stats, p, side, cost) -
                                   .09 * distance_squared(p, spot));
                    }
                }
            }
            if (building) {
                if (siege(id)) {
                    const Position spot{x, 14.5};
                    if (const auto cell = nearest(obs, cells, spot, 1.6))
                        add(*cell, attack_value(board, ledger, *card, stats, side, elixir, cost, spot) + .3);
                } else if (id == ElixirCollector.id || id == GoblinHut.id || id == FirespiritHut.id) {
                    const Position spot{side ? 11.5 : 6.5, id == ElixirCollector.id ? 4.5 : 8.5};
                    if (!board.late && Board::residual(push) < 1.4) {
                        if (const auto cell = nearest(obs, cells, spot, 2.5))
                            add(*cell, (elixir - 8.3) * 1.85 - .2 * cost);
                    }
                }
                continue;
            }
            if (id == ZapMachine.id || stats.ranked_hitpoints.value_or(0) > 3500) {
                const Position back{x, 3.5};
                if (const auto cell = nearest(obs, cells, back, 2.2))
                    add(*cell, attack_value(board, ledger, *card, stats, side, elixir, cost, back) + 1.1);
            }
            const double rear = stats.range.value_or(0) > 3500 ? 10.5 : 12.5;
            const bool wide = id == RoyalHogs.id || id == RoyalRecruits.id;
            const std::array spots = {
                Position{wide ? 9. : x, 14.5}, Position{x, rear}, Position{x, 5.5},
            };
            for (auto spot : spots) {
                if (const auto cell = nearest(obs, cells, spot, 2.8)) {
                    const auto p = cell_position(obs, *cell);
                    double bonus = 0.;
                    if (stats.buildings_only.value_or(false) && cost <= 5. && p.y > 13.)
                        bonus += 1.0;
                    if (p.y < 8. && cost <= 3. && elixir > 9.4)
                        bonus += .45;
                    if (p.y < 8. && board.late)
                        bonus -= 1.2;
                    add(*cell, attack_value(board, ledger, *card, stats, side, elixir, cost, p) + bonus -
                               .12 * distance_squared(p, spot));
                }
            }
        }
    }
    combat::rank_small(actions.begin(),actions.end(),
                       [](const auto& a, const auto& b) { return a.score > b.score; });
    return actions;
}
}  // namespace s1
