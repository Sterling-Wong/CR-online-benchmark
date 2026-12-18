#pragma once

#include "battle.hpp"

#include <array>
#include <map>
#include <optional>

namespace arena {

struct Contact {
    Vec at;
    int tick = 0;
};

struct Raid {
    cr::Id card = 0;
    int tick = 0;
    std::optional<Vec> at;
};

inline double arrival_time(cr::Id card, Vec where, int team) {
    if (card == Barrel) return barrel_flight(where, team);
    if (card == Miner || card == Drill) {
        const Vec origin = team == 0 ? Vec{9, 2.1} : Vec{9, 29.9};
        return (card == Miner ? 0.72 : 0.91) + dist(origin, where) / 12.5;
    }
    return 1.1;
}

struct Memory {
    std::map<cr::Id, Contact> contacts;
    std::map<cr::Id, int> foe_cards;
    double foe_elixir = 6;
    int foe_plays = 0;
    int tick = 0;
    std::vector<Raid> raids;
    std::vector<Raid> friendly_spells;

    void update(const cr::Observation& obs) {
        const double gain = obs.elixir_multiplier.value_or(1.0) / 56.0;
        int clock = tick;
        for (const auto& event : obs.events) {
            if (!event.card_id) continue;
            if (event.owner == obs.owner && event.event_type == "action_executed" && event.position) {
                const auto* card = cr::cards::find(*event.card_id);
                if (card && card->ranked_crown_damage > 0)
                    friendly_spells.push_back({*event.card_id, event.tick, position(obs, *event.position)});
            }
            if (event.owner != 1 - obs.owner) continue;
            if (event.event_type == "action_position_revealed") {
                if (!event.position) continue;
                const auto it = std::find_if(raids.rbegin(), raids.rend(), [&](const Raid& raid) {
                    return raid.card == *event.card_id && !raid.at;
                });
                if (it != raids.rend()) it->at = position(obs, *event.position);
                continue;
            }
            if (event.event_type != "action_executed") continue;
            const auto* card = cr::cards::find(*event.card_id);
            if (!card) continue;
            foe_elixir = std::min(10.0, foe_elixir + std::max(0, event.tick - clock) * gain);
            clock = std::max(clock, event.tick);
            foe_elixir = std::max(0.0, foe_elixir - card->base_cost);
            foe_cards[*event.card_id] = ++foe_plays;
            if (is_remote(*event.card_id)) {
                std::optional<Vec> at;
                if (event.position) at = position(obs, *event.position);
                raids.push_back({*event.card_id, event.tick, at});
            }
        }
        foe_elixir = std::min(10.0, foe_elixir + std::max(0, obs.tick - clock) * gain);
        std::erase_if(raids, [&](const Raid& raid) { return obs.tick - raid.tick > 195; });
        std::erase_if(friendly_spells, [&](const Raid& spell) { return obs.tick - spell.tick > 180; });
        tick = obs.tick;
    }

    bool can_cycle_to(cr::Id id) const {
        const auto it = foe_cards.find(id);
        return it != foe_cards.end() && foe_plays - it->second >= 4;
    }
};

inline void add_incoming(const cr::Observation& obs, const Raid& raid, Board& board) {
    const double age = (obs.tick - raid.tick) * 0.05;
    std::optional<Vec> at = raid.at;
    bool flying_barrel = false;
    if (raid.card == Barrel) {
        for (const auto& entity : obs.entities) {
            if (entity.owner == 1 - obs.owner && entity.name == "GoblinBarrelSpell") {
                flying_barrel = true;
                if (entity.visible_aim) at = position(obs, *entity.visible_aim);
            }
        }
        if (!at) {
            double least_hp = 1e6;
            for (const auto& b : board) {
                if (b.team != 0 || b.tower < 0 || b.hp <= 0) continue;
                const double hp = b.hp + (b.tower == 2 && !b.awake ? 3800 : 0);
                if (hp < least_hp) {
                    least_hp = hp;
                    at = b.at + Vec{0, 0.35};
                }
            }
        }
    }
    if (!at || at->y > 16.5) return;
    const double left = arrival_time(raid.card, *at, 1) - age;
    if (raid.card == Graveyard) {
        constexpr std::array<Vec, 9> ring{{
            {-1.3, 1.4}, {-2.1, -0.75}, {0.6, -2.3}, {1.3, 1.4}, {2.1, 0.6},
            {-0.2, 2.2}, {-1, 0}, {0.4, 0.6}, {1.4, -1.05}
        }};
        Profile skeleton = profile(Skeletons);
        skeleton.cost = 0.29;
        skeleton.count = 1;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const double delay = left + i * 0.82;
            if (delay > 0.15 && delay < 4.3)
                board.push_back(make_body(skeleton, *at + ring[i], 1, delay));
        }
        return;
    }
    if (left <= 0.14 && !flying_barrel) return;
    const auto visible = std::any_of(board.begin(), board.end(), [&](const Body& b) {
        const auto id = raid.card == Barrel ? Goblins : raid.card;
        return b.team == 1 && b.p.id == id && dist2(b.at, *at) < 9.0;
    });
    if (visible) return;
    const double when = std::max(0.22, left);
    if (raid.card == Barrel) {
        add_barrel(board, *at, 1, when);
    } else {
        const auto card = profile(raid.card);
        board.push_back(make_body(card, *at, 1, when));
        if (raid.card == Drill) {
            Profile goblin = profile(Goblins);
            goblin.cost = 0.36;
            goblin.count = 1;
            for (int i = 0; i < 3; ++i)
                board.push_back(make_body(goblin, *at + Vec{0, -0.65}, 1, when + 1.35 * i));
        }
    }
}

struct LaneInfo {
    const Body* ours = nullptr;
    const Body* theirs = nullptr;
    double pressure = 0;
    double air_pressure = 0;
    double enemy_back = 0;
    double advance = 0;
    double screen = 0;
    double support = 0;
    double air_cover = 0;
};

struct Situation {
    const cr::Observation& obs;
    const Memory& memory;
    Board board;
    std::array<LaneInfo, 2> lanes;
    std::array<const Body*, 2> kings{};
    std::vector<const Body*> enemies;
    double elixir;
    double rate;
    bool overtime;
    int crown_difference = 0;
    double weakest_ally = 4858;
    double weakest_enemy = 4858;
    double cycle_cost = 10;
    std::array<double, 3> damage_in_flight{};

    Situation(const cr::Observation& observation, Memory& state)
        : obs(observation), memory(state),
          elixir(obs.effective_elixir.value_or(0)), rate(obs.elixir_multiplier.value_or(1)),
          overtime(obs.phase == "overtime" || obs.phase == "tiebreaker") {
        std::array<bool, 2> king_awake{};
        for (const auto& tower : obs.towers) {
            if (tower.tower_kind != "king" && tower.hitpoints.value_or(1) <= 0)
                king_awake[tower.owner != obs.owner] = true;
        }
        board.reserve(obs.towers.size() + obs.entities.size());
        for (const auto& tower : obs.towers) {
            if (tower.position) board.push_back(make_tower(obs, tower, king_awake[tower.owner != obs.owner]));
        }
        std::map<cr::Id, Contact> contacts;
        for (const auto& entity : obs.entities) {
            if (!entity.position || entity.hitpoints.value_or(0) <= 0 ||
                (entity.owner != 0 && entity.owner != 1)) continue;
            auto body = make_entity(obs, entity);
            const auto previous = state.contacts.find(body.entity_id);
            if (previous != state.contacts.end() && obs.tick > previous->second.tick && !body.p.building) {
                const double seconds = (obs.tick - previous->second.tick) * 0.05;
                body.velocity = (body.at - previous->second.at) * (1.0 / seconds);
                if (norm2(body.velocity) > 16) body.velocity = {};
                if (body.p.charge && norm2(body.velocity) > 2.9) body.walking = 2.05;
            }
            contacts.emplace(body.entity_id, Contact{body.at, obs.tick});
            board.push_back(body);
        }
        state.contacts = std::move(contacts);

        for (const auto& raid : state.raids) add_incoming(obs, raid, board);

        for (const auto& player : obs.players)
            crown_difference += player.crowns * (player.owner == obs.owner ? 1 : -1);
        std::vector<int> costs;
        for (const auto id : obs.own_player().deck)
            if (const auto* card = cr::cards::find(id)) costs.push_back(card->base_cost);
        if (costs.size() >= 4) {
            std::sort(costs.begin(), costs.end());
            cycle_cost = costs[0] + costs[1] + costs[2] + costs[3];
        }
        for (const auto& body : board) {
            if (body.tower == 2) {
                kings[body.team] = &body;
            } else if (body.tower >= 0) {
                if (body.team == 0) lanes[body.tower].ours = &body;
                else lanes[body.tower].theirs = &body;
            }
            if (body.team != 1 || body.tower < 0 || body.hp <= 0) continue;
            for (const auto& cast : memory.friendly_spells) {
                if (!cast.at) continue;
                const auto spell = spell_for(profile(cast.card), *cast.at);
                if (!spell_covers(spell, body.at, body.p.radius * 0.32)) continue;
                const double age = 0.05 * (obs.tick - cast.tick);
                const double end = spell.delay + spell.duration;
                if (age >= end) continue;
                const double fraction = spell.duration > 0 ?
                    std::clamp((end - age) / spell.duration, 0.0, 1.0) : 1.0;
                damage_in_flight[body.tower] += fraction * spell.crown;
            }
        }
        for (auto& line : lanes) {
            if (line.ours && line.ours->hp > 0) weakest_ally = std::min(weakest_ally, line.ours->hp);
            if (line.theirs && line.theirs->hp > 0) weakest_enemy = std::min(weakest_enemy, line.theirs->hp);
        }
        if (kings[0] && kings[0]->hp > 0) weakest_ally = std::min(weakest_ally, kings[0]->hp);
        if (kings[1] && kings[1]->hp > 0) weakest_enemy = std::min(weakest_enemy, kings[1]->hp);
        for (const auto& body : board) {
            if (body.tower >= 0 || body.hp <= 0) continue;
            auto& line = lanes[lane(body.at)];
            const double strength = body.arrived ? body_value(body) : body.p.cost / body.p.count;
            if (body.team == 0) {
                if (body.at.y > 10.5 && !body.p.building) {
                    line.advance += strength;
                    line.screen += std::min(body.hp, 4500.0) * std::clamp((body.at.y - 10) / 9, 0.0, 1.0);
                }
                if (body.at.y < 19.5 && body.at.y > 3.0 && !body.p.building) line.support += strength;
                if (body.at.y < 16.5 && body.p.hits_air) line.air_cover += strength;
                continue;
            }
            enemies.push_back(&body);
            if (body.at.y > 20 && !body.p.building) line.enemy_back += strength;
            if (body.p.building && body.p.id != Drill && !is_siege(body.p.id)) continue;
            const double proximity = std::clamp((22.8 - body.at.y + (body.p.range - 1.2) * 0.48) / 11.5, 0.0, 1.15);
            const double focus = body.p.building_only || body.p.id == Drill ? 1.33 : 1;
            const Body* defended = line.ours && line.ours->hp > 0 ? line.ours : kings[0];
            const double weakness = defended ? std::clamp((2250 - defended->hp) / 1450.0, 0.0, 1.25) : 0;
            const double pressure = strength * proximity * focus * (1 + weakness);
            line.pressure += pressure;
            if (body.p.air) line.air_pressure += pressure;
        }
        std::sort(enemies.begin(), enemies.end(), [](const Body* a, const Body* b) {
            const double a_priority = a->at.y - 0.4 * a->p.range - 0.4 * body_value(*a);
            const double b_priority = b->at.y - 0.4 * b->p.range - 0.4 * body_value(*b);
            return a_priority < b_priority;
        });
    }

    const Body* target_tower(int side) const {
        if (const auto* tower = lanes[side].theirs; tower && tower->hp > 0) return tower;
        return kings[1];
    }

    double urgency(int side) const {
        const auto& line = lanes[side];
        const double air = std::max(0.0, line.air_pressure - 0.5 * line.air_cover);
        const double ground = std::max(0.0, line.pressure - line.air_pressure -
                                      0.34 * std::min(line.support, 7.0));
        return ground + air;
    }
};

enum class Intent { deploy, defend, attack, support, cycle, spell };

struct Choice {
    cr::Cell cell;
    int slot;
    Intent intent;
    double plan;
    double priority;
};

class Choices {
public:
    Choices(const Situation& situation, int hand_slot) : s(situation), slot(hand_slot) {}

    void add(Vec at, Intent intent, double plan, double merit, int search = 2) {
        const int col = std::clamp(static_cast<int>(at.x), 0, 17);
        const int row = std::clamp(static_cast<int>(at.y), 0, 31);
        cr::Cell cell{};
        double nearest = 100;
        for (int y = std::max(0, row - search); y <= std::min(31, row + search); ++y) {
            for (int x = std::max(0, col - search); x <= std::min(17, col + search); ++x) {
                const double distance = dist2(at, cell_position({x, y}));
                if (distance >= nearest || !s.obs.is_legal_cell(slot, x, s.obs.own_row(y))) continue;
                cell = {x, y};
                nearest = distance;
            }
        }
        if (nearest < 99) exact(cell, intent, plan - 0.12 * nearest, merit - 0.16 * nearest);
    }

    void exact(cr::Cell cell, Intent intent, double plan, double merit) {
        const auto existing = std::find_if(values.begin(), values.end(), [cell, intent](const Choice& c) {
            return c.cell == cell && c.intent == intent;
        });
        const Choice choice{cell, slot, intent, plan, plan + merit};
        if (existing == values.end()) values.push_back(choice);
        else if (existing->priority < choice.priority) *existing = choice;
    }

    std::vector<Choice> shortlist(int limit) {
        std::sort(values.begin(), values.end(), [](const Choice& a, const Choice& b) {
            return a.priority > b.priority;
        });
        std::vector<Choice> selected;
        for (const auto& c : values) {
            const Vec at = cell_position(c.cell);
            const bool duplicate = std::any_of(selected.begin(), selected.end(), [&](const Choice& other) {
                return other.intent == c.intent && dist2(at, cell_position(other.cell)) < 2.05;
            });
            if (!duplicate) selected.push_back(c);
            if (static_cast<int>(selected.size()) >= limit) break;
        }
        // Keep a second tactical option when attack and defense compete for the same card.
        for (const auto intent : {Intent::defend, Intent::attack, Intent::deploy}) {
            const bool available = std::any_of(selected.begin(), selected.end(), [intent](const Choice& c) {
                return c.intent == intent;
            });
            if (available) continue;
            const auto it = std::find_if(values.begin(), values.end(), [intent](const Choice& c) {
                return c.intent == intent;
            });
            if (it != values.end()) selected.push_back(*it);
        }
        return selected;
    }

private:
    const Situation& s;
    int slot;
    std::vector<Choice> values;
};

inline Vec enemy_projection(const Situation& s, const Body& b, double time) {
    if (b.p.building) return b.at;
    const double moving = std::max(0.0, time - b.ready);
    if (norm2(b.velocity) > 0.15) return native_position(b.at + b.velocity * moving);
    const Body* tower = s.lanes[lane(b.at)].ours;
    if (!tower || tower->hp <= 0) tower = s.kings[0];
    if (!tower || in_attack_range(b, *tower)) return b.at;
    const Vec path = walking_destination(b.at, tower->at, b.p.air) - b.at;
    const double d = std::max(0.1, std::sqrt(norm2(path)));
    const double speed = b.p.speed * (b.walking > 1.85 && b.p.charge ? 1.88 : 1);
    return native_position(b.at + path * (std::min(d, speed * moving * 0.65) / d));
}

inline double expenditure(const Situation& s, const Profile& p) {
    const double extra = p.cost >= 5 ? 0.075 * (p.cost - 4) : 0;
    return p.cost * (0.69 + extra * std::max(0.25, 1.2 - 0.25 * s.rate));
}

inline double tempo(const Situation& s, const Profile& p) {
    const double filled = std::max(0.0, s.elixir - 8.30);
    const double near_cap = std::max(0.0, s.elixir - 9.46);
    return filled * (0.38 + 0.04 * p.cost) + 0.93 * near_cap -
           std::max(0.0, 8.30 - s.elixir) * 0.20;
}

inline double risk(const Situation& s, const Profile& p, int side, bool back) {
    const double room = s.elixir - p.cost;
    const double incoming = std::max({s.urgency(0), s.urgency(1), 0.0});
    const double foe_bias = 0.17 * std::max(0.0, s.memory.foe_elixir - 4.0);
    const double reserve = 1.25 + 0.15 * p.cost + foe_bias;
    const double base = std::max(0.0, reserve - room) * (s.rate > 1 ? 0.23 : 0.43);
    const double split = std::max(0.0, s.urgency(1 - side) - 1.2) * (back ? 0.46 : 0.37);
    const double exposed = std::max(0.0, incoming - 1.4) * std::max(0.0, 4.2 - room) * 0.25;
    const double danger = s.weakest_ally < 1150 ? std::max(0.0, incoming - 0.75) *
                                               std::max(0.0, 4.3 - room) * 0.21 : 0;
    return base + split + exposed + danger;
}

inline double lane_value(const Situation& s, int side) {
    const auto& line = s.lanes[side];
    const Body* tower = s.target_tower(side);
    if (!tower) return -4;
    const double committed_elsewhere = 0.08 * s.lanes[1 - side].enemy_back;
    const double continuity = 0.12 * std::min(line.advance, 7.0);
    if (tower->tower == 2) return -0.75 + continuity + committed_elsewhere;
    if (s.damage_in_flight[tower->tower] >= tower->hp + 8) return -0.85 + continuity;
    const double hp_bonus = std::clamp((4858.0 - tower->hp) / 3300.0, 0.0, 1.25);
    return hp_bonus * (s.overtime ? 1.19 : 1.02) + continuity + committed_elsewhere;
}

inline void defense_choices(const Situation& s, const Profile& p, Choices& choices) {
    if (p.id == Pump || is_remote(p.id) || p.spell) return;
    const bool melee = p.range < 2.6 || p.id == Hunter;
    const bool distract = p.id == IceGolem || p.building;
    int examined = 0;
    for (const Body* enemy : s.enemies) {
        if (enemy->at.y > 20.5 || (enemy->p.building && !is_siege(enemy->p.id) && enemy->p.id != Drill))
            continue;
        if (!can_hit(p, *enemy) && !distract) continue;
        if (p.building_only && !distract && !enemy->p.building) continue;
        if (++examined > 8) break;
        const int side = lane(enemy->at);
        const double inside = side == 0 ? 1.0 : -1.0;
        const Vec pos = enemy_projection(s, *enemy, p.deploy + 0.32);
        const double urgency = std::clamp((19 - pos.y) / 6.5, 0.06, 1.2);
        const double size = std::min(5.0, body_value(*enemy));
        const double base = 0.04 + 0.24 * urgency +
            0.11 * std::min(s.urgency(side), 5.0) + (p.form == 1 ? 0.22 : 0);
        const double pull = p.building && enemy->p.building_only && pos.y > 9.5 ? 0.58 : 0;
        const double fit = 0.23 * size + 0.60 * urgency + pull +
            (p.splash > 0 && s.lanes[side].pressure > 4.0 ? 0.6 : 0);
        if (p.building) {
            const double x = side ? 10.5 : 7.5;
            const double pull_y = std::clamp(pos.y - 3.0, 8.5, 13.5);
            choices.add({x, pull_y}, Intent::defend, base + 0.13 + pull * 0.5, fit + 0.5);
            choices.add({x + inside, pull_y - 1.0}, Intent::defend, base, fit + 0.1);
            choices.add({x - inside, pull_y + 1.0}, Intent::defend, base, fit);
            choices.add({x - inside * 1.5, 10.5}, Intent::defend, base, fit - 0.15);
            if (enemy->p.building_only) {
                choices.add({x - inside, 12.5}, Intent::defend, base + 0.11, fit + 0.30);
                choices.add({enemy->at.x + inside * 1.7, pull_y - 0.85}, Intent::defend, base, fit + 0.19);
            }
            continue;
        }
        double follow = melee ? 0.75 : std::clamp(p.range - 0.9, 2.3, 4.5);
        if (p.id == IceGolem) follow = 1.6;
        const double y = std::clamp(pos.y - follow, 1.5, 14.5);
        choices.add({pos.x, y}, Intent::defend, base, fit + 0.33);
        choices.add({pos.x + inside * (melee ? 1.5 : 2.4), y + 0.35}, Intent::defend, base, fit + 0.30);
        choices.add({pos.x - inside * 1.6, y - 0.35}, Intent::defend, base - 0.04, fit + 0.12);
        if (melee && enemy->at.y < 15.2) {
            choices.add({pos.x + inside * 0.7, pos.y + 0.75}, Intent::defend, base, fit + 0.32);
            choices.add({pos.x + inside * 2.3, pos.y + 0.15}, Intent::defend, base, fit + 0.28);
        }
        if (p.id == IceGolem || p.id == Fisherman || p.id == Skeletons || p.id == IceSpirit)
            choices.add({8.5, std::min(y + 1.5, 13.5)}, Intent::defend, base, fit + 0.23);
    }
}

inline double front_bias(const Situation& s, int side) {
    return std::clamp(s.lanes[side].screen / 3600.0, 0.0, 1.4);
}

inline void attack_choices(const Situation& s, const Profile& p, Choices& choices) {
    for (int side = 0; side < 2; ++side) {
        const auto* tower = s.target_tower(side);
        if (!tower || tower->hp <= 0) continue;
        const auto& line = s.lanes[side];
        const double x = bridge(side);
        const double inside = side == 0 ? 1.0 : -1.0;
        const bool protected_push = line.screen > 1750;
        const double advantage = std::clamp((s.elixir - s.memory.foe_elixir) * 0.14, -0.45, 0.75);
        const double target = lane_value(s, side);
        const double budget = risk(s, p, side, false);
        const double remaining = s.obs.remaining_ms.value_or(180000);
        double endgame = s.crown_difference < 0 && remaining < 35000 ? 0.65 : 0;
        if (s.crown_difference > 0 && remaining < 30000) endgame -= 0.66;
        if (is_remote(p.id)) {
            const double clear = std::clamp(line.screen / 4800.0, 0.0, 1.1);
            double base = 0.95 + target + advantage + endgame - budget;
            if (p.id == Graveyard) {
                base += 1.95 * clear - 1.18;
                if (s.memory.can_cycle_to(Poison)) base -= 0.45;
                choices.add({tower->at.x - inside * 1.65, tower->at.y - 0.7}, Intent::attack, base, 0.65, 1);
                choices.add({tower->at.x - inside * 0.9, tower->at.y - 1.8}, Intent::attack, base - 0.12, 0.48, 1);
            } else if (p.id == Barrel) {
                base += 0.48 + 0.7 * clear + (p.form == 1 ? 0.52 : 0);
                const double shift = s.memory.can_cycle_to(Log) || s.memory.can_cycle_to(BarbBarrel) ? 0.6 : 0;
                choices.add({tower->at.x - shift * inside, tower->at.y + shift}, Intent::attack, base, 0.82, 1);
                if (shift > 0)
                    choices.add({tower->at.x - inside, tower->at.y + 1.4}, Intent::attack, base - 0.16, 0.72, 1);
            } else {
                base += (p.id == Drill ? 0.88 : 0.45) + clear * 0.85;
                choices.add({tower->at.x - inside * 1.55, tower->at.y - 0.7}, Intent::attack, base, 0.77, 1);
                choices.add({tower->at.x, tower->at.y - 1.78}, Intent::attack, base - 0.09, 0.55, 1);
                choices.add({tower->at.x - inside * 1.3, tower->at.y + 1.25}, Intent::attack, base - 0.15, 0.50, 1);
            }
            continue;
        }
        if (p.building && !is_siege(p.id)) continue;
        if (p.spell) continue;
        const double form = p.form == 1 ? 0.31 : 0;
        const double responsive = line.pressure * (protected_push ? 0.10 : 0.20);
        if (is_win_condition(p.id) && !is_tank(p.id)) {
            double base = 0.98 + target + advantage + endgame + form - budget - responsive;
            if (p.id == Hogs || p.id == Balloon) base += 0.20;
            if (p.id == RoyalGiant) base += 0.56;
            if (p.id == WallBreakers || p.id == SkeletonBarrel) base += 0.20;
            if (p.id == Balloon && line.screen > 2700) base += 0.91;
            if (is_siege(p.id)) {
                base += 0.32;
                if (line.pressure > 3.2 && !protected_push) base -= 0.75;
                choices.add({x, 14.5}, Intent::attack, base, 0.78);
                choices.add({x + inside, 14.5}, Intent::attack, base - 0.16, 0.61);
            } else {
                choices.add({x, 14.5}, Intent::attack, base, 0.62);
                choices.add({x - inside, 14.5}, Intent::attack, base - 0.05, 0.51);
                if (s.lanes[1 - side].theirs && s.lanes[1 - side].theirs->hp <= 0)
                    choices.add({x + inside * 3.2, 18.5}, Intent::attack, base + 0.34, 0.74, 1);
            }
        } else if (p.id == Princess || p.id == Bandit || p.id == Ghost || p.id == Lumberjack ||
                   p.id == EliteBarbs || p.id == Berserker || p.id == Prince) {
            double base = 0.48 + 0.72 * target + advantage + form - budget - responsive;
            if (p.id == Princess) base += 0.45;
            choices.add({x, 14.5}, Intent::attack, base, 0.28);
        }

        if (protected_push && p.id != Recruits && !is_tank(p.id) && !is_spirit(p.id)) {
            double base = 0.52 + 0.68 * target + form - budget;
            base += (p.hits_air || p.splash > 0) ? 0.59 : 0.1;
            double front = 11;
            for (const auto& b : s.board) {
                if (b.team == 0 && b.tower < 0 && lane(b.at) == side && b.hp > 1250 && !b.p.building)
                    front = std::max(front, b.at.y);
            }
            const double at_y = std::clamp(front - (p.range > 3 ? 3.1 : 1.8), 8.5, 14.5);
            choices.add({x + inside, at_y}, Intent::support, base, 0.70);
            choices.add({x - inside, at_y - 0.5}, Intent::support, base - 0.1, 0.51);
        }
        if (p.building || s.elixir < 7.7 || is_spirit(p.id) || p.id == Skeletons ||
            (is_win_condition(p.id) && !is_tank(p.id))) continue;
        double develop = 0.40 + (p.splash > 0 ? 0.12 : 0) + 0.48 * target;
        if (is_tank(p.id)) {
            develop += 1.02 + 0.29 * (s.rate - 1) + std::min(line.support * 0.08, 0.5);
            if (p.id == Lava && line.support < 3)
                develop += 0.26 + (s.obs.own_player().next_card == Balloon ? 0.38 : 0);
            if (s.obs.remaining_ms.value_or(180000) < 19500 && !s.overtime) develop -= 0.65;
            if (protected_push) {
                choices.add({x, 13.5}, Intent::support, 0.5 + target + 0.28 * front_bias(s, side) -
                            budget, 0.66);
            }
        }
        if (p.id == Recruits) develop += 0.74;
        if (p.id == Healer && line.support > 3.0) develop += 0.55;
        if (p.id == SkeletonArmy || p.id == Goblins || p.id == Bats || p.id == Minions) develop -= 0.40;
        develop -= risk(s, p, side, true);
        const Vec back{p.id == Recruits ? 8.5 : x + inside * 0.75, 3.5};
        choices.add(back, Intent::deploy, develop + form, 0.23);
        if (!is_tank(p.id) && p.cost <= 4)
            choices.add({x - inside, 6.5}, Intent::deploy, develop + form - 0.09, 0.13);
    }
}

inline void low_pressure_choices(const Situation& s, const Profile& p, Choices& choices) {
    if (p.id == Pump && s.elixir >= 7.5 && s.obs.tick < 4100) {
        const int side = lane_value(s, 1) > lane_value(s, 0) ? 1 : 0;
        for (int flank = 0; flank < 2; ++flank) {
            const double exposure = 0.5 * s.urgency(flank) + 0.3 * s.urgency(1 - flank);
            const double base = 1.45 + (flank == side ? 0.12 : 0) - exposure - risk(s, p, flank, true);
            choices.add({flank ? 15.5 : 2.5, 3.5}, Intent::deploy, base, 0.7);
        }
    }
    if ((p.id == Hut || p.id == Tombstone) && s.elixir >= 8.3) {
        const double base = 0.45 + (p.id == Hut ? 0.73 : 0.15);
        const int side = s.lanes[1].pressure > s.lanes[0].pressure;
        choices.add({side ? 10.5 : 7.5, 10.5}, Intent::deploy, base, 0.45);
    }
    const auto next = s.obs.own_player().next_card.value_or(0);
    const bool cycles_to_pressure = p.cost <= 2.0 &&
        (is_remote(next) || next == Hog || next == Hogs || next == RoyalGiant);
    if (s.elixir < (cycles_to_pressure ? 8.05 : 8.65) || !(is_spirit(p.id) || p.id == Skeletons || p.id == Bats ||
                              p.id == SpearGoblins || p.id == Goblins || p.id == IceGolem))
        return;
    for (int side = 0; side < 2; ++side) {
        const double base = 0.15 + (cycles_to_pressure ? 0.36 : 0) +
                            0.30 * lane_value(s, side) - 0.18 * s.urgency(1 - side);
        choices.add({bridge(side), 3.5}, Intent::cycle, base, 0.25);
        if (is_spirit(p.id)) choices.add({bridge(side), 14.5}, Intent::cycle, base + 0.10, 0.32);
    }
}

} // namespace arena
