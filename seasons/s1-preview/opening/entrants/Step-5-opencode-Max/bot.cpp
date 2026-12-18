#include "cr_arena.hpp"
#include "cards.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace {

struct HandCard {
    int slot = -1;
    cr::Id id = 0;
    double cost = 0.0;
    int form = 0;
    const cr::cards::Card* card = nullptr;
    const cr::cards::Stats* stats = nullptr;
};

struct Threat {
    const cr::Entity* entity = nullptr;
    double danger = 0.0;
    int lane = 0;
};

struct PlayChoice {
    double score = -1.0e9;
    int slot = -1;
    cr::Cell cell{0, 0};
    bool spell = false;
};

int lane_from_x(int x) {
    return x < 9000 ? 0 : 1;
}

double distance(int ax, int ay, int bx, int by) {
    const double dx = static_cast<double>(ax - bx);
    const double dy = static_cast<double>(ay - by);
    return std::sqrt(dx * dx + dy * dy);
}

bool alive(const cr::Tower& tower) {
    return tower.active.value_or(false) && tower.hitpoints.value_or(0) > 0;
}

bool alive(const cr::Entity& entity) {
    return entity.hitpoints.value_or(1) > 0 && entity.position.has_value();
}

const cr::Entity* find_entity(const cr::Observation& obs, cr::Id id) {
    for (const auto& entity : obs.entities) {
        if (entity.entity_id == id) return &entity;
    }
    return nullptr;
}

const cr::Tower* nearest_own_tower(const cr::Observation& obs, int x, int y, bool include_king = true) {
    const cr::Tower* best = nullptr;
    double best_distance = 1.0e30;
    for (const auto& tower : obs.towers) {
        if (tower.owner != obs.owner || !alive(tower) || !tower.position) continue;
        if (!include_king && tower.tower_kind == "king") continue;
        const double d = distance(x, y, (*tower.position)[0], (*tower.position)[1]);
        if (d < best_distance) {
            best_distance = d;
            best = &tower;
        }
    }
    return best;
}

const cr::Tower* weakest_enemy_princess(const cr::Observation& obs) {
    const cr::Tower* best = nullptr;
    int best_hp = std::numeric_limits<int>::max();
    for (const auto& tower : obs.towers) {
        if (tower.owner == obs.owner || !alive(tower) || tower.tower_kind == "king") continue;
        const int hp = tower.hitpoints.value_or(0);
        if (hp < best_hp) {
            best_hp = hp;
            best = &tower;
        }
    }
    return best;
}

const cr::Tower* enemy_king(const cr::Observation& obs) {
    for (const auto& tower : obs.towers) {
        if (tower.owner != obs.owner && tower.tower_kind == "king" && alive(tower)) return &tower;
    }
    return nullptr;
}

std::optional<HandCard> hand_card(const cr::Observation& obs, int slot) {
    if (slot < 0 || slot >= cr::hand_size || !obs.hand_slots[slot] || !obs.placements[slot]) {
        return std::nullopt;
    }
    const auto& placement = *obs.placements[slot];
    const auto card_id = placement.effective_card_id.value_or(placement.visible_card_id.value_or(0));
    if (card_id == 0 || !placement.effective_cost) return std::nullopt;
    HandCard result;
    result.slot = slot;
    result.id = card_id;
    result.cost = *placement.effective_cost;
    result.form = placement.form_code.value_or(0);
    result.card = cr::cards::find(result.id);
    result.stats = result.card ? cr::cards::find_stats(result.id, result.form) : nullptr;
    return result;
}

bool can_hit_air(const cr::cards::Stats* stats) {
    return stats && stats->targets_air.value_or(false);
}

bool is_flying(const cr::Entity& entity) {
    return cr::cards::airborne(entity.name);
}

bool is_flying(const HandCard& card) {
    return card.stats && card.stats->flying.value_or(false);
}

bool is_spell(const HandCard& card) {
    return card.card && card.card->kind == cr::cards::Kind::spell;
}

bool is_building(const HandCard& card) {
    return card.card && card.card->kind == cr::cards::Kind::building;
}

bool is_win_condition(const HandCard& card) {
    if (!card.card) return false;
    if (card.stats && card.stats->buildings_only.value_or(false)) return true;
    switch (card.id) {
        case 26000003:  // Giant
        case 26000006:  // Balloon
        case 26000009:  // Golem
        case 26000021:  // Hog Rider
        case 26000024:  // Royal Giant
        case 26000029:  // Lava Hound
        case 26000032:  // Miner
        case 26000036:  // Battle Ram
        case 26000051:  // Ram Rider
        case 26000056:  // Skeleton Balloon
        case 26000058:  // Wall Breakers
        case 26000059:  // Royal Hogs
        case 26000060:  // Goblin Giant
        case 26000067:  // Elixir Golem
        case 26000085:  // Electro Giant
        case 26000107:  // Minion Giant
            return true;
        default:
            return false;
    }
}

bool is_tank(const HandCard& card) {
    return card.stats && card.stats->ranked_hitpoints.value_or(0) >= 2600;
}

bool is_ranged(const HandCard& card) {
    return card.stats && card.stats->range.value_or(0) >= 3000;
}

bool is_swarm(const HandCard& card) {
    return card.stats && card.stats->count.value_or(1) >= 3;
}

bool is_elixir_collector(const HandCard& card) {
    return card.id == 27000007;
}

bool is_spawner(const HandCard& card) {
    switch (card.id) {
        case 27000001:  // Goblin Hut
        case 27000009:  // Tombstone
        case 27000010:  // Firespirit Hut
        case 27000012:  // Goblin Cage
            return true;
        default:
            return false;
    }
}

double unit_value(const cr::Entity& entity) {
    const auto* stats = cr::cards::find_by_unit(entity.name);
    double hp = entity.hitpoints.value_or(0) + entity.shield.value_or(0);
    double dps = 0.0;
    if (stats) {
        const double damage = stats->ranked_damage.value_or(0);
        const double speed = stats->hit_speed_ms.value_or(1000);
        const double count = stats->count.value_or(1);
        dps = damage * count * 1000.0 / std::max(1.0, speed);
    }
    return hp + dps * 2.5;
}

std::optional<Threat> find_threat(const cr::Observation& obs) {
    std::optional<Threat> best;
    for (const auto& entity : obs.entities) {
        if (entity.owner == obs.owner || !alive(entity)) continue;
        if (entity.entity_kind != "character" && entity.entity_kind != "building") continue;
        const int own_y = obs.own_y((*entity.position)[1]);
        const auto* stats = cr::cards::find_by_unit(entity.name);
        const bool building_only_attacker = stats && stats->buildings_only.value_or(false);
        const bool fast_damage_unit = stats && stats->move_speed.value_or(0) >= 80 &&
                                      stats->ranked_damage.value_or(0) >= 180;
        const auto* tower = nearest_own_tower(obs, (*entity.position)[0], (*entity.position)[1]);
        if (!tower || !tower->position) continue;
        const double tower_distance = distance((*entity.position)[0], (*entity.position)[1],
                                                (*tower->position)[0], (*tower->position)[1]);
        if (own_y >= 16000) {
            const bool early_push = (building_only_attacker || fast_damage_unit) &&
                                    own_y < 22000 && tower_distance < 15000.0;
            if (!early_push) continue;
        }
        const double progress = std::max(0.0, (16000.0 - own_y) / 16000.0);
        const double danger = 22000.0 / (tower_distance + 1200.0) + progress * 1.8
                            + unit_value(entity) / 1600.0;
        if (!best || danger > best->danger) {
            best = Threat{&entity, danger, lane_from_x((*entity.position)[0])};
        }
    }
    return best;
}

std::optional<cr::Cell> closest_legal(const cr::Observation& obs, int slot, int x, int y) {
    std::optional<cr::Cell> best;
    double best_distance = 1.0e30;
    for (const auto& cell : obs.legal_cells(slot)) {
        const double cx = cell[0] * 1000 + 500;
        const double cy = cell[1] * 1000 + 500;
        const double d = distance(cx, cy, x, y);
        if (d < best_distance) {
            best_distance = d;
            best = cell;
        }
    }
    return best;
}

int lane_column(int lane, bool ranged = false) {
    if (lane == 0) return ranged ? 4500 : 3500;
    return ranged ? 13500 : 14500;
}

std::optional<cr::Cell> offensive_cell(const cr::Observation& obs, const HandCard& card,
                                       const cr::Tower* target, int lane) {
    if (!target || !target->position) return std::nullopt;
    const int tx = (*target->position)[0];
    const int ty = (*target->position)[1];
    if (card.id == 26000032 || card.id == 28000004 || card.id == 28000010) {
        return closest_legal(obs, card.slot, tx, ty);
    }
    if (is_spell(card)) return closest_legal(obs, card.slot, tx, ty);
    if (is_elixir_collector(card)) {
        return closest_legal(obs, card.slot, lane == 0 ? 4500 : 13500, obs.own_y(2500));
    }
    if (is_building(card)) {
        if (card.id == 27000008 || card.id == 27000002) {  // X-Bow / Mortar
            return closest_legal(obs, card.slot, lane_column(lane), obs.own_y(card.id == 27000008 ? 14000 : 10500));
        }
        return closest_legal(obs, card.slot, lane_column(lane, true), obs.own_y(8500));
    }
    int depth = 13500;
    if (is_win_condition(card) || is_tank(card)) depth = 14500;
    else if (is_ranged(card) || is_flying(card)) depth = 11500;
    else if (is_swarm(card)) depth = 12000;
    return closest_legal(obs, card.slot, lane_column(lane, is_ranged(card)), obs.own_y(depth));
}

std::optional<cr::Cell> defensive_cell(const cr::Observation& obs, const HandCard& card,
                                       const Threat& threat) {
    if (!threat.entity || !threat.entity->position) return std::nullopt;
    const int ex = (*threat.entity->position)[0];
    const int ey = (*threat.entity->position)[1];
    if (is_spell(card)) return closest_legal(obs, card.slot, ex, ey);

    const bool flying_threat = is_flying(*threat.entity);
    int depth = 10500;
    if (is_building(card)) depth = 8500;
    else if (is_ranged(card) || is_flying(card)) depth = 10000;
    else if (is_swarm(card)) depth = 11500;
    else depth = 13000;

    int x = lane_column(threat.lane, is_ranged(card) || is_building(card));
    if (flying_threat && !is_building(card)) x = lane_column(threat.lane, true);
    return closest_legal(obs, card.slot, x, obs.own_y(depth));
}

double spell_value(const cr::Observation& obs, const HandCard& card, int x, int y) {
    if (!card.stats) return 0.0;
    const double damage = card.stats->ranked_damage.value_or(0);
    const double radius = card.stats->spell_radius.value_or(card.card->stats.spell_radius.value_or(0));
    if (damage <= 0.0) return 0.0;
    double dealt = 0.0;
    int hits = 0;
    for (const auto& entity : obs.entities) {
        if (entity.owner == obs.owner || !alive(entity)) continue;
        if (entity.entity_kind != "character" && entity.entity_kind != "building") continue;
        if (distance((*entity.position)[0], (*entity.position)[1], x, y) > radius + 350.0) continue;
        const double hp = entity.hitpoints.value_or(0) + entity.shield.value_or(0);
        if (hp <= 0.0) continue;
        dealt += std::min(hp, damage);
        ++hits;
    }
    return dealt / std::max(1.0, card.cost * 100.0) + hits * 0.08;
}

std::optional<PlayChoice> best_spell(const cr::Observation& obs, const HandCard& card,
                                     const std::optional<Threat>& threat) {
    std::optional<PlayChoice> best;
    auto consider = [&](int x, int y, double bonus) {
        const double value = spell_value(obs, card, x, y) + bonus;
        if (value <= 0.65) return;
        auto cell = closest_legal(obs, card.slot, x, y);
        if (!cell) return;
        if (!best || value > best->score) {
            best = PlayChoice{value, card.slot, *cell, true};
        }
    };

    if (threat && threat->entity && threat->entity->position) {
        consider((*threat->entity->position)[0], (*threat->entity->position)[1], 0.15);
    }
    for (const auto& entity : obs.entities) {
        if (entity.owner == obs.owner || !alive(entity)) continue;
        if (entity.entity_kind != "character" && entity.entity_kind != "building") continue;
        consider((*entity.position)[0], (*entity.position)[1], 0.0);
    }

    for (const auto& tower : obs.towers) {
        if (tower.owner == obs.owner || !alive(tower) || !tower.position) continue;
        const int damage = card.card ? card.card->ranked_crown_damage : 0;
        if (damage > 0 && tower.hitpoints.value_or(0) <= damage + 80) {
            consider((*tower.position)[0], (*tower.position)[1], 8.0);
        }
    }
    return best;
}

std::optional<PlayChoice> defensive_play(const cr::Observation& obs,
                                         const std::optional<Threat>& threat) {
    if (!threat || !threat->entity) return std::nullopt;
    const bool air_threat = is_flying(*threat->entity);
    std::optional<PlayChoice> best;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        auto optional_card = hand_card(obs, slot);
        if (!optional_card) continue;
        const auto& card = *optional_card;
        if (obs.effective_elixir && card.cost > *obs.effective_elixir + 1.0e-6) continue;
        if (is_spell(card)) {
            auto spell = best_spell(obs, card, threat);
            if (spell && (!best || spell->score > best->score)) best = spell;
            continue;
        }
        if (card.id == 28000016) continue;
        if (!card.stats || (card.stats->buildings_only.value_or(false))) continue;
        if (air_threat && !can_hit_air(card.stats)) continue;

        auto cell = defensive_cell(obs, card, *threat);
        if (!cell) continue;
        const double hp = card.stats->ranked_hitpoints.value_or(0);
        const double damage = card.stats->ranked_damage.value_or(0);
        const double speed = std::max(1.0, static_cast<double>(card.stats->hit_speed_ms.value_or(1000)));
        const double count = card.stats->count.value_or(1);
        const double power = hp + damage * count * 2500.0 / speed;
        double score = power / std::max(1.0, card.cost * 450.0);
        if (air_threat && can_hit_air(card.stats)) score += 1.2;
        if (card.stats->splash.value_or(false)) score += 0.45;
        if (is_swarm(card)) score += 0.25;
        if (is_building(card)) score += 0.2;
        score += std::min(2.0, threat->danger * 0.12);
        if (!best || score > best->score) best = PlayChoice{score, slot, *cell, false};
    }
    return best;
}

std::optional<PlayChoice> offensive_play(const cr::Observation& obs) {
    const auto& player = obs.own_player();
    const double elixir = obs.effective_elixir.value_or(player.elixir_exact.value_or(0.0));
    const bool overtime = obs.phase == "overtime" || obs.elixir_multiplier.value_or(1.0) >= 1.9;
    const cr::Tower* target = weakest_enemy_princess(obs);
    if (!target) target = enemy_king(obs);
    if (!target || !target->position) return std::nullopt;

    int push_lane = lane_from_x((*target->position)[0]);
    bool has_push = false;
    for (const auto& entity : obs.entities) {
        if (entity.owner != obs.owner || !alive(entity) || entity.entity_kind != "character") continue;
        if (obs.own_y((*entity.position)[1]) > 15500) {
            has_push = true;
            push_lane = lane_from_x((*entity.position)[0]);
            break;
        }
    }
    if (has_push) {
        for (const auto& tower : obs.towers) {
            if (tower.owner != obs.owner && tower.tower_kind != "king" && alive(tower) &&
                lane_from_x((*tower.position)[0]) == push_lane) {
                target = &tower;
                break;
            }
        }
    }

    bool has_primary_in_hand = false;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto card = hand_card(obs, slot);
        if (card && (is_win_condition(*card) || is_tank(*card) ||
                     card->id == 28000004 || card->id == 28000010)) {
            has_primary_in_hand = true;
        }
    }

    std::optional<PlayChoice> best;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        auto optional_card = hand_card(obs, slot);
        if (!optional_card) continue;
        const auto& card = *optional_card;
        if (card.id == 28000016) continue;
        if (obs.effective_elixir && card.cost > *obs.effective_elixir + 1.0e-6) continue;
        const bool primary_spell = card.id == 28000004 || card.id == 28000010;
        double reserve = overtime ? 0.35 : (is_win_condition(card) || primary_spell ? 1.4 : 2.2);
        if (!overtime && !has_primary_in_hand && card.cost <= 2.0) reserve = 0.6;
        if (elixir < card.cost + reserve) continue;

        double score = 0.0;
        if (is_spell(card)) {
            const int crown_damage = card.card ? card.card->ranked_crown_damage : 0;
            const bool can_finish = crown_damage > 0 && target->hitpoints.value_or(0) <= crown_damage + 80;
            if (can_finish) {
                score = 9.0;
            } else if (primary_spell) {
                const bool low_tower = target->hitpoints.value_or(0) <= 2600;
                if (!has_push && !overtime && !low_tower) continue;
                score = 3.2;
            } else {
                const bool control_spell = card.id == 28000002 || card.id == 28000005 ||
                                           card.id == 28000009 || card.id == 28000012 ||
                                           card.id == 28000014;
                const bool poison_finish = card.id == 28000009 &&
                                           target->hitpoints.value_or(0) <= 2200;
                if (control_spell && !has_push && !overtime && !poison_finish) continue;
                if (!overtime && !poison_finish && elixir < 8.0 &&
                    (has_primary_in_hand || card.cost > 2.0)) continue;
                score = poison_finish ? 4.0 : (has_primary_in_hand ? 0.35 : 0.8);
            }
        } else if (is_elixir_collector(card)) {
            if (has_push || (!overtime && elixir < 7.0)) continue;
            score = 2.4;
        } else if (is_building(card)) {
            if (card.id != 27000008 && card.id != 27000002 && !is_spawner(card)) continue;
            if (has_push && card.id != 27000008) continue;
            score = card.id == 27000008 ? 2.2 : 1.0;
        } else if (has_push) {
            if (is_win_condition(card) && !overtime) score = 0.7;
            else if (is_ranged(card) || is_flying(card) || card.stats->splash.value_or(false)) score = 3.0;
            else score = 1.0;
        } else {
            if (is_win_condition(card)) score = 3.4;
            else if (is_tank(card)) score = 2.1;
            else if (is_ranged(card) || is_flying(card)) score = 1.15;
            else score = 0.55;
        }
        if (!has_primary_in_hand && card.cost <= 2.0) score = std::max(score, 1.35);
        if (card.stats && can_hit_air(card.stats)) score += 0.2;
        if (card.stats && card.stats->splash.value_or(false)) score += 0.15;
        score -= card.cost * 0.035;

        auto cell = offensive_cell(obs, card, target, push_lane);
        if (!cell) continue;
        if (!best || score > best->score) best = PlayChoice{score, card.slot, *cell, is_spell(card)};
    }
    return best;
}

std::optional<cr::ActivateAbility> ability_play(const cr::Observation& obs) {
    const double elixir = obs.effective_elixir.value_or(0.0);
    for (const auto& ability : obs.own_player().abilities) {
        if (!ability.available.value_or(false)) continue;
        if (ability.remaining_cooldown_ms.value_or(0) > 0) continue;
        if (ability.elixir_cost && *ability.elixir_cost > elixir + 1.0e-6) continue;
        if (std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ability.source_entity)
            == obs.ability_sources.end()) {
            continue;
        }
        const auto* source = find_entity(obs, ability.source_entity);
        if (!source || !alive(*source) || !source->position) continue;
        bool should_use = false;
        for (const auto& enemy : obs.entities) {
            if (enemy.owner == obs.owner || !alive(enemy)) continue;
            if (enemy.entity_kind != "character" && enemy.entity_kind != "building") continue;
            if (distance((*source->position)[0], (*source->position)[1],
                         (*enemy.position)[0], (*enemy.position)[1]) < 4800.0) {
                should_use = true;
                break;
            }
        }
        if (!should_use && obs.own_y((*source->position)[1]) > 18500) {
            const auto* tower = weakest_enemy_princess(obs);
            if (tower && tower->position &&
                distance((*source->position)[0], (*source->position)[1],
                         (*tower->position)[0], (*tower->position)[1]) < 6500.0) {
                should_use = true;
            }
        }
        if (should_use) return cr::ActivateAbility{ability.source_entity, ability.ability_id};
    }
    return std::nullopt;
}

}  // namespace

void init(int /*seat*/) {
    // All decisions are derived from the current public observation.
}

cr::Action decide(const cr::Observation& obs) {
    if (!obs.pending_actions.empty()) return cr::wait();

    if (auto ability = ability_play(obs)) return *ability;

    const auto threat = find_threat(obs);
    if (threat) {
        if (auto defense = defensive_play(obs, threat)) return cr::play(defense->slot, defense->cell[0], defense->cell[1]);
    }
    if (auto offense = offensive_play(obs)) return cr::play(offense->slot, offense->cell[0], offense->cell[1]);
    return cr::wait();
}
