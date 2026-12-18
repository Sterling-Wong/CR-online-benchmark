#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

namespace {

using Id = cr::Id;

constexpr Id Knight = 26000000;
constexpr Id Giant = 26000003;
constexpr Id Pekka = 26000004;
constexpr Id Balloon = 26000006;
constexpr Id Golem = 26000009;
constexpr Id Musketeer = 26000014;
constexpr Id Prince = 26000016;
constexpr Id MiniPekka = 26000018;
constexpr Id GiantSkeleton = 26000020;
constexpr Id HogRider = 26000021;
constexpr Id RoyalGiant = 26000024;
constexpr Id LavaHound = 26000029;
constexpr Id Miner = 26000032;
constexpr Id InfernoDragon = 26000037;
constexpr Id BattleRam = 26000036;
constexpr Id MegaKnight = 26000055;
constexpr Id SkeletonBalloon = 26000056;
constexpr Id Wallbreakers = 26000058;
constexpr Id RoyalHogs = 26000059;
constexpr Id GoblinGiant = 26000060;
constexpr Id RamRider = 26000051;
constexpr Id ElectroGiant = 26000085;
constexpr Id ElixirGolem = 26000067;
constexpr Id MinionGiant = 26000107;
constexpr Id ElixirCollector = 27000007;
constexpr Id Xbow = 27000008;
constexpr Id Mortar = 27000002;
constexpr Id GoblinDrill = 27000013;
constexpr Id GoblinBarrel = 28000004;
constexpr Id Freeze = 28000005;
constexpr Id Graveyard = 28000010;
constexpr Id Rage = 28000002;
constexpr Id Tornado = 28000012;
constexpr Id Earthquake = 28000014;
constexpr Id Poison = 28000009;
constexpr Id Lightning = 28000007;
constexpr Id Rocket = 28000003;
constexpr Id Fireball = 28000000;
constexpr Id Arrows = 28000001;
constexpr Id Zap = 28000008;
constexpr Id Log = 28000011;
constexpr Id BarbLog = 28000015;
constexpr Id Snowball = 28000017;
constexpr Id RoyalDelivery = 28000018;

struct GameState {
    int actions = 0;
    int last_tick = -1;
    int last_graveyard = -10000;
};
GameState state;

struct HandCard {
    int slot = 0;
    Id id = 0;
    double cost = 0;
    int form = 0;
    const cr::cards::Card* card = nullptr;
    const cr::cards::Stats* stats = nullptr;
};

struct Unit {
    const cr::Entity* entity = nullptr;
    int x = 0;
    int y = 0;  // Distance from this bot's back edge.
    int hp = 0;
    bool air = false;
    bool building = false;
    const cr::cards::Stats* stats = nullptr;
};

int clampi(int value, int lo, int hi) {
    return std::max(lo, std::min(hi, value));
}

int value_or(const std::optional<int>& value, int fallback = 0) {
    return value.value_or(fallback);
}

bool contains(std::initializer_list<Id> ids, Id id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::optional<HandCard> hand_card(const cr::Observation& obs, int slot) {
    if (slot < 0 || slot >= cr::hand_size || !obs.hand_slots[slot] || !obs.placements[slot]) {
        return std::nullopt;
    }
    const auto& placement = *obs.placements[slot];
    if (!placement.visible_card_id || !placement.effective_cost) return std::nullopt;
    const Id id = placement.effective_card_id.value_or(*placement.visible_card_id);
    const auto* card = cr::cards::find(id);
    if (!card) return std::nullopt;
    const int form = placement.form_code.value_or(0);
    const auto* stats = cr::cards::find_stats(id, form);
    if (!stats) stats = &card->stats;
    return HandCard{slot, id, *placement.effective_cost, form, card, stats};
}

std::vector<HandCard> read_hand(const cr::Observation& obs) {
    std::vector<HandCard> hand;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (auto card = hand_card(obs, slot)) hand.push_back(*card);
    }
    return hand;
}

std::vector<Unit> read_units(const cr::Observation& obs, bool own) {
    std::vector<Unit> units;
    for (const auto& entity : obs.entities) {
        if ((entity.owner == obs.owner) != own || !entity.position || !entity.hitpoints) continue;
        if (entity.entity_kind != "character" && entity.entity_kind != "building") continue;
        Unit unit;
        unit.entity = &entity;
        unit.x = (*entity.position)[0];
        unit.y = obs.own_y((*entity.position)[1]);
        unit.hp = *entity.hitpoints + value_or(entity.shield);
        unit.air = cr::cards::airborne(entity.name);
        unit.building = entity.entity_kind == "building";
        unit.stats = cr::cards::find_by_unit(entity.name);
        units.push_back(unit);
    }
    return units;
}

bool targets_air(const HandCard& card) {
    return card.stats->targets_air.value_or(false);
}

bool targets_ground(const HandCard& card) {
    return card.stats->targets_ground.value_or(false);
}

bool buildings_only(const HandCard& card) {
    return card.stats->buildings_only.value_or(false);
}

bool splash(const HandCard& card) {
    return card.stats->splash.value_or(false);
}

bool flying(const HandCard& card) {
    return card.stats->flying.value_or(false);
}

int hitpoints(const HandCard& card) {
    return card.stats->ranked_hitpoints.value_or(0);
}

int damage(const HandCard& card) {
    return card.stats->ranked_damage.value_or(0);
}

int range(const HandCard& card) {
    return card.stats->range.value_or(1000);
}

double dps(const HandCard& card) {
    const int speed = card.stats->hit_speed_ms.value_or(1500);
    const int count = card.stats->count.value_or(1);
    return speed > 0 ? 1000.0 * damage(card) * std::max(1, count) / speed : 0.0;
}

bool is_spell(const HandCard& card) {
    return card.card->kind == cr::cards::Kind::spell;
}

bool is_building(const HandCard& card) {
    return card.card->kind == cr::cards::Kind::building;
}

bool is_direct_attacker(const HandCard& card) {
    return contains({Miner, GoblinBarrel, GoblinDrill}, card.id);
}

bool is_slow_tank(const HandCard& card) {
    return contains({Giant, Golem, LavaHound, GoblinGiant, ElectroGiant, ElixirGolem,
                     Pekka, MegaKnight, GiantSkeleton, Balloon}, card.id);
}

bool is_bridge_win_condition(const HandCard& card) {
    return contains({HogRider, BattleRam, RamRider, RoyalGiant, RoyalHogs, Wallbreakers,
                     SkeletonBalloon, MinionGiant, Prince}, card.id);
}

bool is_collector_or_spawner(const HandCard& card) {
    return contains({ElixirCollector, 27000001, 27000010}, card.id);
}

std::optional<cr::Action> play_at(const cr::Observation& obs, int slot, int x, int own_y,
                                  int search_radius = 5) {
    const int center_col = clampi(x / 1000, 0, 17);
    const int center_row = clampi(own_y / 1000, 0, 31);
    int best_col = -1;
    int best_own_row = -1;
    int best_distance = std::numeric_limits<int>::max();
    for (int row = std::max(0, center_row - search_radius);
         row <= std::min(31, center_row + search_radius); ++row) {
        for (int col = std::max(0, center_col - search_radius);
             col <= std::min(17, center_col + search_radius); ++col) {
            const int absolute_row = obs.own_row(row);
            if (!obs.is_legal_cell(slot, col, absolute_row)) continue;
            const int distance = (col - center_col) * (col - center_col) +
                                 (row - center_row) * (row - center_row);
            if (distance < best_distance) {
                best_distance = distance;
                best_col = col;
                best_own_row = row;
            }
        }
    }
    if (best_col < 0) return std::nullopt;
    if (auto played = hand_card(obs, slot); played && played->id == Graveyard) {
        state.last_graveyard = obs.tick;
    }
    ++state.actions;
    return cr::play(slot, best_col, obs.own_row(best_own_row));
}

const cr::Tower* weakest_princess(const cr::Observation& obs, bool own, int lane = -1) {
    const cr::Tower* result = nullptr;
    for (const auto& tower : obs.towers) {
        if ((tower.owner == obs.owner) != own || !tower.active.value_or(false)) continue;
        if (tower.tower_kind != "princess_left" && tower.tower_kind != "princess_right") continue;
        const int tower_lane = tower.tower_kind == "princess_left" ? 0 : 1;
        if (lane >= 0 && lane != tower_lane) continue;
        if (!result || tower.hitpoints.value_or(0) < result->hitpoints.value_or(0)) result = &tower;
    }
    return result;
}

const cr::Tower* weakest_tower(const cr::Observation& obs, bool own) {
    const cr::Tower* result = weakest_princess(obs, own);
    if (result) return result;
    for (const auto& tower : obs.towers) {
        if ((tower.owner == obs.owner) != own || !tower.active.value_or(false)) continue;
        if (!result || tower.hitpoints.value_or(0) < result->hitpoints.value_or(0)) result = &tower;
    }
    return result;
}

int tower_x(const cr::Tower* tower, int fallback_lane) {
    if (tower && tower->position) return (*tower->position)[0];
    return fallback_lane == 0 ? 3500 : 14500;
}

int tower_own_y(const cr::Observation& obs, const cr::Tower* tower, int fallback) {
    if (tower && tower->position) return obs.own_y((*tower->position)[1]);
    return fallback;
}

int choose_lane(const cr::Observation& obs) {
    const auto* left = weakest_princess(obs, false, 0);
    const auto* right = weakest_princess(obs, false, 1);
    if (left && !right) return 0;
    if (right && !left) return 1;
    if (left && right && left->hitpoints != right->hitpoints) {
        return left->hitpoints.value_or(0) < right->hitpoints.value_or(0) ? 0 : 1;
    }
    return (state.actions + obs.owner) & 1;
}

int spell_radius(const HandCard& card) {
    if (card.stats->spell_radius) return *card.stats->spell_radius;
    switch (card.id) {
        case Arrows: return 3500;
        case Poison: return 3500;
        case Lightning: return 3500;
        case Tornado: return 5500;
        case RoyalDelivery: return 3000;
        case Log: return 1950;
        case BarbLog: return 1300;
        default: return 2500;
    }
}

int spell_damage(const HandCard& card) {
    if (card.id == Poison) return 900;
    if (card.id == Earthquake) return 700;
    if (card.id == Lightning) return 1689;
    return damage(card);
}

bool spell_hits(const HandCard& card, const Unit& unit) {
    if (unit.air && !targets_air(card)) return false;
    if (!unit.air && !targets_ground(card)) return false;
    return true;
}

double unit_value(const Unit& unit) {
    double result = 0.55 + unit.hp / 1500.0;
    if (unit.stats) {
        const int speed = unit.stats->hit_speed_ms.value_or(1500);
        const int hit = unit.stats->ranked_damage.value_or(0);
        if (speed > 0) result += std::min(2.5, hit * 1000.0 / speed / 240.0);
        if (unit.stats->flying.value_or(unit.air)) result += 0.35;
        if (unit.stats->splash.value_or(false)) result += 0.35;
    }
    return std::clamp(result, 0.45, 6.5);
}

struct SpellChoice {
    double score = 0;
    int x = 0;
    int y = 0;
};

SpellChoice evaluate_damage_spell(const HandCard& card, const std::vector<Unit>& enemies,
                                  const cr::Observation& obs) {
    SpellChoice best;
    if (!is_spell(card) || contains({Freeze, Rage, Graveyard, GoblinBarrel, Tornado}, card.id)) return best;
    const int radius = spell_radius(card);
    const int hit_damage = std::max(1, spell_damage(card));
    for (const auto& center : enemies) {
        if (!spell_hits(card, center)) continue;
        double gross = 0;
        int targets = 0;
        double weighted_x = 0;
        double weighted_y = 0;
        double weight_total = 0;
        for (const auto& unit : enemies) {
            if (!spell_hits(card, unit)) continue;
            const int dx = unit.x - center.x;
            const int dy = unit.y - center.y;
            if (dx * dx + dy * dy > radius * radius) continue;
            ++targets;
            const double kill = unit.hp <= hit_damage ? 1.25 :
                                std::min(1.0, hit_damage / static_cast<double>(std::max(1, unit.hp)));
            const double proximity = unit.y < 15000 ? 1.15 : 0.8;
            const double value = unit_value(unit) * kill * proximity;
            gross += value;
            weighted_x += unit.x * value;
            weighted_y += unit.y * value;
            weight_total += value;
        }
        if (card.id == Earthquake) {
            for (const auto& unit : enemies) {
                if (unit.building && std::abs(unit.x - center.x) + std::abs(unit.y - center.y) < radius) {
                    gross += 2.0;
                }
            }
        }
        if (card.id == Poison && center.building) gross += 1.5;
        double score = gross - card.cost * 0.55;
        if (targets == 1 && unit_value(center) < card.cost * 0.85 && center.hp > hit_damage) score -= 2.0;
        if (score > best.score && score > 0) {
            best.score = score;
            best.x = weight_total > 0 ? static_cast<int>(weighted_x / weight_total) : center.x;
            best.y = weight_total > 0 ? static_cast<int>(weighted_y / weight_total) : center.y;
        }
    }
    return best;
}

std::optional<cr::Action> defensive_spell(const cr::Observation& obs,
                                          const std::vector<HandCard>& hand,
                                          const std::vector<Unit>& enemies,
                                          double elixir) {
    double best_score = 0;
    const HandCard* best_card = nullptr;
    SpellChoice best_choice;
    for (const auto& card : hand) {
        if (card.cost > elixir || !is_spell(card)) continue;
        auto choice = evaluate_damage_spell(card, enemies, obs);
        double threshold = 0.8 + card.cost * 0.25;
        if (card.id == Rocket || card.id == Lightning) threshold = 2.2;
        if (card.id == RoyalDelivery) threshold = 0.6;
        if (choice.score > threshold && choice.score > best_score) {
            best_score = choice.score;
            best_card = &card;
            best_choice = choice;
        }
    }
    if (!best_card) return std::nullopt;
    return play_at(obs, best_card->slot, best_choice.x, std::max(1000, best_choice.y - 500), 3);
}

std::optional<cr::Action> ability_action(const cr::Observation& obs,
                                         const std::vector<Unit>& enemies,
                                         double elixir) {
    for (const auto& ability : obs.own_player().abilities) {
        if (!ability.available.value_or(false) || ability.charges.value_or(1) == 0) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ability.source_entity) ==
            obs.ability_sources.end()) continue;
        const double cost = ability.elixir_cost.value_or(0.0);
        if (cost > elixir || elixir - cost < 0.5) continue;
        const cr::Entity* source = nullptr;
        for (const auto& entity : obs.entities) {
            if (entity.entity_id == ability.source_entity && entity.owner == obs.owner) {
                source = &entity;
                break;
            }
        }
        if (!source || !source->position) continue;
        const int x = (*source->position)[0];
        const int y = obs.own_y((*source->position)[1]);
        int nearest = std::numeric_limits<int>::max();
        for (const auto& enemy : enemies) {
            const int dx = enemy.x - x;
            const int dy = enemy.y - y;
            nearest = std::min(nearest, dx * dx + dy * dy);
        }
        const bool hurt = source->hitpoints && source->max_hitpoints &&
                          *source->hitpoints * 2 < *source->max_hitpoints;
        if (nearest < 7000 * 7000 || hurt || (elixir >= 9.5 && nearest < 11000 * 11000)) {
            ++state.actions;
            return cr::activate_ability(ability.source_entity, ability.ability_id);
        }
    }
    return std::nullopt;
}

bool unit_targets_air(const Unit& unit) {
    return unit.stats && unit.stats->targets_air.value_or(false);
}

bool unit_splash(const Unit& unit) {
    return unit.stats && unit.stats->splash.value_or(false);
}

std::optional<cr::Action> defend(const cr::Observation& obs, const std::vector<HandCard>& hand,
                                 const std::vector<Unit>& enemies, double elixir) {
    if (enemies.empty()) return std::nullopt;
    std::vector<const Unit*> threats;
    for (const auto& enemy : enemies) {
        if (enemy.y < 15800 && (!enemy.building || enemy.y < 14000)) threats.push_back(&enemy);
    }
    if (threats.empty()) return std::nullopt;
    const Unit* focus = threats.front();
    double highest_threat = -1;
    for (const auto* unit : threats) {
        const double urgency = std::max(0, 17500 - unit->y) / 1000.0;
        const double threat = urgency * 1.7 + unit_value(*unit) + (unit->y < 8000 ? 5 : 0);
        if (threat > highest_threat) {
            highest_threat = threat;
            focus = unit;
        }
    }
    int nearby = 0;
    bool air_threat = focus->air;
    bool enemy_splash = unit_splash(*focus);
    for (const auto* unit : threats) {
        const int dx = unit->x - focus->x;
        const int dy = unit->y - focus->y;
        if (dx * dx + dy * dy < 5000 * 5000) ++nearby;
        if (unit->air && std::abs(unit->y - focus->y) < 4500) air_threat = true;
    }

    double best_score = -1e9;
    const HandCard* best = nullptr;
    for (const auto& card : hand) {
        if (card.cost > elixir || is_spell(card) || is_direct_attacker(card) || card.id == Graveyard) continue;
        if (buildings_only(card) && !is_building(card) && card.id != 26000038) continue;
        const bool ground = targets_ground(card);
        const bool air = targets_air(card);
        if (air_threat && !air && !(is_building(card) && focus->stats &&
                                  focus->stats->buildings_only.value_or(false))) continue;
        if (!air_threat && !ground && !is_building(card)) continue;
        double score = 2.0 + dps(card) / 150.0 + hitpoints(card) / 1300.0;
        score /= std::max(1.0, card.cost * 0.7);
        if (splash(card) && nearby >= 2) score += 2.4 + nearby * 0.35;
        if (nearby >= 3 && card.stats->count.value_or(1) >= 3 && !enemy_splash) score += 1.8;
        if (enemy_splash && card.stats->count.value_or(1) >= 3) score -= 3.0;
        if (air_threat && air) score += 2.0;
        if (focus->hp > 3000 && contains({InfernoDragon, MiniPekka, Pekka, 26000039, 26000018}, card.id)) {
            score += 3.0;
        }
        if (card.id == 26000038 && focus->stats && focus->stats->buildings_only.value_or(false)) {
            score += 5.0;
        }
        if (is_building(card) && focus->stats && focus->stats->buildings_only.value_or(false)) {
            score += 5.0;
            if (card.id == 27000003) score += focus->hp > 2500 ? 5.0 : 0.0;
        }
        if (card.id == 27000003 && focus->hp > 2500) score += 3.0;
        if (is_slow_tank(card)) score -= 3.0;
        if (card.id == ElixirCollector) score -= 5.0;
        score -= card.cost * 0.15;
        if (score > best_score) {
            best_score = score;
            best = &card;
        }
    }
    if (!best) return std::nullopt;

    int x = focus->x;
    int y = focus->y - 1200;
    if (range(*best) >= 3500) y = focus->y - std::min(4200, range(*best) - 800);
    if (is_building(*best)) {
        y = focus->y - 2400;
        x = (focus->x + 9000) / 2;
        if (focus->stats && focus->stats->buildings_only.value_or(false)) {
            x = clampi(9000 + (focus->x < 9000 ? -1200 : 1200), 3000, 15000);
            y = std::min(y, 11200);
        }
    }
    if (best->stats->count.value_or(1) >= 3) {
        y = focus->y - 500;
        x += ((state.actions & 1) ? 400 : -400);
    }
    y = clampi(y, 4000, 14500);
    return play_at(obs, best->slot, x, y);
}

const Unit* find_push_tank(const std::vector<Unit>& own_units) {
    const Unit* best = nullptr;
    double best_score = -1;
    for (const auto& unit : own_units) {
        if (unit.building || unit.y < 6500 || unit.hp < 900) continue;
        const int max_hp = unit.entity->max_hitpoints.value_or(unit.hp);
        if (max_hp < 1400) continue;
        const double score = unit.y / 1000.0 + max_hp / 2000.0;
        if (score > best_score) {
            best_score = score;
            best = &unit;
        }
    }
    return best;
}

std::optional<cr::Action> support_push(const cr::Observation& obs,
                                       const std::vector<HandCard>& hand,
                                       const std::vector<Unit>& own_units,
                                       const std::vector<Unit>& enemies,
                                       double elixir) {
    const Unit* tank = find_push_tank(own_units);
    if (!tank) return std::nullopt;
    const Unit* hog = nullptr;
    for (const auto& unit : own_units) {
        if (unit.entity->name == "HogRider" && unit.y > 10500 && (!hog || unit.y > hog->y)) hog = &unit;
    }
    if (hog) {
        for (const auto& card : hand) {
            if (card.id == 26000038 && card.cost <= elixir && hog->y < 14500) {
                return play_at(obs, card.slot, hog->x, hog->y + 1200);
            }
        }
        for (const auto& card : hand) {
            if (card.id == 26000030 && card.cost <= elixir) {
                return play_at(obs, card.slot, hog->x, hog->y - 600);
            }
        }
    }
    double best_score = 0;
    const HandCard* best = nullptr;
    for (const auto& card : hand) {
        if (card.cost > elixir || is_spell(card) || is_building(card) || is_slow_tank(card) ||
            is_bridge_win_condition(card) || is_direct_attacker(card)) continue;
        if (buildings_only(card) || hitpoints(card) < 250) continue;
        if (tank->y < 14000 && range(card) < 3000 && card.cost > 1.5) continue;
        double score = dps(card) / 160.0 + (range(card) >= 3500 ? 2.0 : 0.0) +
                       (targets_air(card) ? 1.0 : 0.0) - card.cost * 0.18;
        bool air_nearby = false;
        for (const auto& enemy : enemies) {
            if (enemy.air && std::abs(enemy.x - tank->x) < 7000 && std::abs(enemy.y - tank->y) < 7000) {
                air_nearby = true;
            }
        }
        if (air_nearby && targets_air(card)) score += 3.0;
        if (score > best_score) {
            best_score = score;
            best = &card;
        }
    }
    if (!best || (tank->y < 9000 && elixir < 8.0)) return std::nullopt;
    const int y = clampi(tank->y - (range(*best) >= 3500 ? 3000 : 1500), 2500, 15500);
    return play_at(obs, best->slot, tank->x, y);
}

std::optional<cr::Action> offensive_spell(const cr::Observation& obs,
                                          const std::vector<HandCard>& hand,
                                          const std::vector<Unit>& own_units,
                                          const std::vector<Unit>& enemies,
                                          double elixir) {
    const int target_lane = choose_lane(obs);
    const cr::Tower* target = weakest_princess(obs, false, target_lane);
    if (!target) target = weakest_tower(obs, false);
    if (!target || !target->position) return std::nullopt;
    const int tx = (*target->position)[0];
    const int ty = obs.own_y((*target->position)[1]);
    int own_near_tower = 0;
    int enemies_near_tower = 0;
    int enemy_center_x = tx;
    int enemy_center_y = ty;
    for (const auto& unit : own_units) {
        const int dx = unit.x - tx;
        const int dy = unit.y - ty;
        if (dx * dx + dy * dy < 7000 * 7000) ++own_near_tower;
    }
    for (const auto& unit : enemies) {
        const int dx = unit.x - tx;
        const int dy = unit.y - ty;
        if (dx * dx + dy * dy < 5500 * 5500) {
            ++enemies_near_tower;
            enemy_center_x = unit.x;
            enemy_center_y = unit.y;
        }
    }
    for (const auto& card : hand) {
        if (card.cost > elixir) continue;
        if ((card.id == Graveyard || card.id == GoblinBarrel || card.id == GoblinDrill || card.id == Miner) &&
            (card.id != Graveyard || own_near_tower > 0)) {
            const int offset = card.id == Miner ? (state.actions & 1 ? 700 : -700) : 0;
            return play_at(obs, card.slot, tx + offset, ty + (card.id == Graveyard ? 0 : 500), 4);
        }
        if (card.id == Freeze && own_near_tower >= 1 && enemies_near_tower >= 1) {
            return play_at(obs, card.slot, enemy_center_x, enemy_center_y, 3);
        }
        if (card.id == Rage && own_near_tower >= 2) {
            return play_at(obs, card.slot, tx, ty - 1800, 3);
        }
        if (card.id == Tornado && enemies_near_tower >= 2 && own_near_tower >= 1) {
            return play_at(obs, card.slot, enemy_center_x, enemy_center_y, 3);
        }
    }
    return std::nullopt;
}

std::optional<cr::Action> pressure_spell(const cr::Observation& obs,
                                         const std::vector<HandCard>& hand,
                                         const std::vector<Unit>& own_units,
                                         const std::vector<Unit>& enemies,
                                         double elixir) {
    const cr::Tower* tower = weakest_tower(obs, false);
    if (!tower || !tower->position) return std::nullopt;
    const int tx = (*tower->position)[0];
    const int ty = obs.own_y((*tower->position)[1]);
    int own_near = 0;
    int enemy_near = 0;
    for (const auto& unit : own_units) {
        const int dx = unit.x - tx;
        const int dy = unit.y - ty;
        if (dx * dx + dy * dy < 7000 * 7000) ++own_near;
    }
    for (const auto& unit : enemies) {
        const int dx = unit.x - tx;
        const int dy = unit.y - ty;
        if (dx * dx + dy * dy < 4500 * 4500) ++enemy_near;
    }
    bool under_threat = false;
    for (const auto& unit : enemies) {
        if (unit.y < 14500) under_threat = true;
    }
    const bool late = obs.phase == "overtime" || obs.remaining_ms.value_or(180000) < 45000;
    const bool multiple = obs.elixir_multiplier.value_or(1.0) >= 1.5;
    int best_priority = 0;
    const HandCard* best = nullptr;
    for (const auto& card : hand) {
        if (card.cost > elixir || !is_spell(card)) continue;
        if (under_threat && own_near == 0) continue;
        if (!late && card.cost >= 4.0 && elixir - card.cost < 2.0) continue;
        int priority = 0;
        if (card.id == Poison && obs.tick - state.last_graveyard < 200) priority = 10;
        if (card.id == Earthquake && own_near > 0) priority = 8;
        if ((card.id == Fireball || card.id == Lightning) && own_near > 0 && enemy_near > 0) priority = 7;
        if (card.id == Poison && own_near > 0 && enemy_near > 0) priority = 6;
        if (card.id == Rocket && ((multiple && elixir >= 8.0) || (late && elixir >= 7.0))) priority = 5;
        if (late && tower->hitpoints.value_or(99999) < 2600 &&
            contains({Fireball, Poison, Lightning}, card.id)) priority = std::max(priority, 4);
        if (priority > best_priority) {
            best_priority = priority;
            best = &card;
        }
    }
    if (!best) return std::nullopt;
    return play_at(obs, best->slot, tx, ty, 3);
}

std::optional<cr::Action> attack(const cr::Observation& obs, const std::vector<HandCard>& hand,
                                 const std::vector<Unit>& own_units,
                                 const std::vector<Unit>& enemies,
                                 double elixir, double multiplier) {
    const int lane = choose_lane(obs);
    const int x = lane == 0 ? 3500 : 14500;
    const bool double_elixir = multiplier >= 1.5;
    const Unit* tank = find_push_tank(own_units);

    const auto& deck = obs.own_player().deck;
    if (!tank && elixir >= 7.5 && std::find(deck.begin(), deck.end(), Graveyard) != deck.end()) {
        const HandCard* frontline = nullptr;
        for (const auto& card : hand) {
            if (card.cost > elixir || is_spell(card) || is_building(card) || buildings_only(card) ||
                hitpoints(card) < 1200) continue;
            if (!frontline || hitpoints(card) > hitpoints(*frontline)) frontline = &card;
        }
        if (frontline) return play_at(obs, frontline->slot, x, 4000);
    }

    if (tank && tank->y > 11000) {
        for (const auto& card : hand) {
            if (card.cost > elixir || !is_bridge_win_condition(card)) continue;
            const int card_lane_x = tank->x < 9000 ? 3500 : 14500;
            return play_at(obs, card.slot, card_lane_x, 15000);
        }
    }

    if (elixir >= (double_elixir ? 6.0 : 7.0)) {
        for (const auto& card : hand) {
            if (card.cost > elixir || !is_direct_attacker(card)) continue;
            if (card.id == Miner && elixir < 7.5) continue;
            const auto* tower = weakest_princess(obs, false, lane);
            if (!tower) tower = weakest_tower(obs, false);
            if (!tower) continue;
            return play_at(obs, card.slot, tower_x(tower, lane), tower_own_y(obs, tower, 25500), 4);
        }
        for (const auto& card : hand) {
            if (card.cost > elixir || !is_bridge_win_condition(card)) continue;
            if (card.id == Prince && elixir < 8.5) continue;
            return play_at(obs, card.slot, x, card.id == RoyalGiant ? 14500 : 15200);
        }
    }

    if (elixir >= (double_elixir ? 6.5 : 8.0)) {
        const HandCard* best_tank = nullptr;
        for (const auto& card : hand) {
            if (card.cost > elixir || !is_slow_tank(card)) continue;
            if (contains({Pekka, MegaKnight, GiantSkeleton}, card.id) && elixir < 9.0) continue;
            if (!best_tank || card.cost < best_tank->cost) best_tank = &card;
        }
        if (best_tank) return play_at(obs, best_tank->slot, x, best_tank->id == Balloon ? 12500 : 3500);
    }

    if (elixir >= 7.0) {
        for (const auto& card : hand) {
            if (card.cost > elixir) continue;
            if (card.id == Xbow || card.id == Mortar) {
                const bool supported = tank && tank->y > 11000;
                if ((supported && double_elixir && elixir >= 9.0) ||
                    (obs.phase == "overtime" && elixir >= 8.5)) {
                    return play_at(obs, card.slot, x, 14000);
                }
            }
            if (is_collector_or_spawner(card) && (card.id != ElixirCollector || enemies.empty())) {
                return play_at(obs, card.slot, card.id == ElixirCollector ? 9000 : x,
                               card.id == ElixirCollector ? 3500 : 7000);
            }
        }
    }

    if (elixir >= 9.0) {
        const HandCard* best_support = nullptr;
        double best_score = -1e9;
        for (const auto& card : hand) {
            if (card.cost > elixir || is_spell(card) || is_building(card) || is_slow_tank(card) ||
                is_bridge_win_condition(card) || is_direct_attacker(card) || buildings_only(card)) continue;
            double score = dps(card) / 180.0 + (range(card) >= 3500 ? 2.0 : 0.0) - card.cost * 0.25;
            if (score > best_score) {
                best_score = score;
                best_support = &card;
            }
        }
        if (best_support) return play_at(obs, best_support->slot, x,
                                         range(*best_support) >= 3000 ? 4500 : 8500);
    }
    return std::nullopt;
}

std::optional<cr::Action> finishing_spell(const cr::Observation& obs,
                                          const std::vector<HandCard>& hand,
                                          double elixir) {
    const cr::Tower* tower = weakest_tower(obs, false);
    if (!tower || !tower->position) return std::nullopt;
    for (const auto& card : hand) {
        if (card.cost > elixir || !is_spell(card) || card.id == RoyalDelivery ||
            card.card->ranked_crown_damage <= 0) continue;
        if (tower->hitpoints.value_or(99999) > card.card->ranked_crown_damage) continue;
        if (auto action = play_at(obs, card.slot, (*tower->position)[0],
                                  obs.own_y((*tower->position)[1]), 3)) return action;
    }
    return std::nullopt;
}

std::optional<cr::Action> cycle_or_finish(const cr::Observation& obs,
                                          const std::vector<HandCard>& hand,
                                          const std::vector<Unit>& enemies,
                                          double elixir) {
    if (elixir < 9.4) return std::nullopt;
    const cr::Tower* tower = weakest_tower(obs, false);
    for (const auto& card : hand) {
        if (card.cost > elixir || !is_spell(card) || contains({Rage, Freeze, Tornado, Graveyard, GoblinBarrel}, card.id)) {
            continue;
        }
        if (tower && tower->position && card.card->ranked_crown_damage > 0 &&
            (tower->hitpoints.value_or(99999) <= card.card->ranked_crown_damage || enemies.empty())) {
            return play_at(obs, card.slot, (*tower->position)[0], obs.own_y((*tower->position)[1]), 3);
        }
    }
    for (const auto& card : hand) {
        if (card.cost > elixir || is_spell(card) || card.id == ElixirCollector) continue;
        const int lane = choose_lane(obs);
        const int x = lane == 0 ? 3500 : 14500;
        if (is_direct_attacker(card) && tower) {
            return play_at(obs, card.slot, tower_x(tower, lane), tower_own_y(obs, tower, 25500), 4);
        }
        if (is_building(card)) return play_at(obs, card.slot, 9000, 9000);
        return play_at(obs, card.slot, x, is_bridge_win_condition(card) ? 15000 : 4000);
    }
    return std::nullopt;
}

}  // namespace

void init(int /*seat*/) {
    state = GameState{};
}

cr::Action decide(const cr::Observation& obs) {
    state.last_tick = obs.tick;
    if (!obs.pending_actions.empty()) return cr::wait();
    const double elixir = obs.effective_elixir.value_or(0.0);
    const auto hand = read_hand(obs);
    if (hand.empty()) return cr::wait();
    const auto own_units = read_units(obs, true);
    const auto enemies = read_units(obs, false);

    if (auto action = ability_action(obs, enemies, elixir)) return *action;

    std::vector<Unit> defensive_enemies;
    for (const auto& enemy : enemies) {
        if (enemy.y < 17000) defensive_enemies.push_back(enemy);
    }
    if (!defensive_enemies.empty()) {
        if (auto action = defensive_spell(obs, hand, defensive_enemies, elixir)) return *action;
        if (auto action = defend(obs, hand, enemies, elixir)) return *action;
    }

    if (auto action = finishing_spell(obs, hand, elixir)) return *action;
    if (auto action = pressure_spell(obs, hand, own_units, enemies, elixir)) return *action;
    if (auto action = offensive_spell(obs, hand, own_units, enemies, elixir)) return *action;
    if (auto action = support_push(obs, hand, own_units, enemies, elixir)) return *action;

    bool urgent_threat = false;
    for (const auto& enemy : enemies) {
        if (enemy.y < 14500) urgent_threat = true;
    }
    if (!urgent_threat) {
        if (auto action = attack(obs, hand, own_units, enemies, elixir,
                                 obs.elixir_multiplier.value_or(1.0))) return *action;
    }
    if (auto action = cycle_or_finish(obs, hand, enemies, elixir)) return *action;
    return cr::wait();
}
