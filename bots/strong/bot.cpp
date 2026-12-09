#include "cr_arena.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace {

constexpr auto win_conditions = std::to_array<cr::Id>({
    26'000'003, 26'000'006, 26'000'009, 26'000'021, 26'000'024, 26'000'029,
    26'000'032, 26'000'036, 26'000'051, 26'000'056, 26'000'058, 26'000'059,
    26'000'060, 26'000'067, 26'000'085, 27'000'013, 28'000'004, 28'000'010,
});
constexpr auto tanks = std::to_array<cr::Id>({
    26'000'003, 26'000'004, 26'000'009, 26'000'020, 26'000'029, 26'000'055, 26'000'085,
});
constexpr auto pressure = std::to_array<cr::Id>({
    26'000'016, 26'000'018, 26'000'027, 26'000'035, 26'000'043, 26'000'055, 26'000'103,
});
constexpr auto ranged = std::to_array<cr::Id>({
    26'000'001, 26'000'007, 26'000'013, 26'000'014, 26'000'015, 26'000'017, 26'000'019,
    26'000'023, 26'000'026, 26'000'040, 26'000'042, 26'000'048, 26'000'064, 26'000'072,
    26'000'087, 26'000'093, 26'000'099,
});
constexpr auto cycle = std::to_array<cr::Id>({
    26'000'010, 26'000'030, 26'000'031, 26'000'084, 28'000'016,
});
constexpr auto support_spells = std::to_array<cr::Id>({28'000'002, 28'000'013, 28'000'019});
constexpr auto offensive_buildings = std::to_array<cr::Id>({
    27'000'001, 27'000'002, 27'000'007, 27'000'008, 27'000'010,
});
constexpr auto remote_plays = std::to_array<cr::Id>({26'000'032, 27'000'013, 28'000'004, 28'000'010});

// Approximate tile radii for evaluating splash opportunities.
const std::map<cr::Id, double> splash_radius{
    {28'000'000, 2.5}, {28'000'001, 4.0}, {28'000'003, 2.0}, {28'000'005, 3.0},
    {28'000'007, 3.5}, {28'000'008, 2.5}, {28'000'009, 3.5}, {28'000'011, 3.2},
    {28'000'012, 3.3}, {28'000'014, 3.5}, {28'000'015, 2.5}, {28'000'017, 2.5},
    {28'000'018, 3.0}, {28'000'024, 3.0}, {28'000'026, 2.5},
};

bool includes(const auto& values, cr::Id id) {
    return std::ranges::find(values, id) != values.end();
}

struct Point {
    double x;
    double y;
};

struct Unit {
    const cr::Entity& entity;
    Point position;
    double value;
};

struct Target {
    const cr::Tower& tower;
    Point position;
    std::pair<bool, double> priority;
};

Point seat_relative(const cr::Point& position, int owner) {
    const auto [x, y] = position;
    const int forward = owner == 0 ? y : cr::rows * cr::units_per_cell - y;
    return {static_cast<double>(x) / cr::units_per_cell,
            static_cast<double>(forward) / cr::units_per_cell};
}

double distance(Point left, Point right) {
    return std::abs(left.x - right.x) + std::abs(left.y - right.y);
}

bool right_lane(Point location) {
    return location.x >= 9;
}

double spell_value(const cr::Entity& entity, double cost) {
    if (!entity.hitpoints) {
        return 0;
    }
    const double damage = 140 * std::max(1.0, cost - 1);
    return 0.45 + std::min(1.0, damage / std::max(1, *entity.hitpoints)) * 1.55;
}

double army_value(const cr::Entity& entity) {
    return 0.8 + std::min(3.2, entity.hitpoints.value_or(500) / 530.0);
}

}  // namespace

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& observation) {
    std::vector<Unit> enemies, allies;
    for (const auto& entity : observation.entities) {
        if (!entity.position || (entity.entity_kind != "character" && entity.entity_kind != "building")) {
            continue;
        }
        auto& army = entity.owner == observation.owner ? allies : enemies;
        army.push_back({entity, seat_relative(*entity.position, observation.owner), army_value(entity)});
    }

    std::array<double, 2> lanes{};
    for (const auto& unit : enemies) {
        if (unit.position.y < 16 && unit.entity.entity_kind == "character") {
            lanes[right_lane(unit.position)] += unit.value * (1.7 - unit.position.y / 15);
        }
    }

    const double lane_pressure = std::max(lanes[0], lanes[1]);
    const bool defend = lane_pressure > 0.9;
    const Unit* threat = nullptr;
    if (defend) {
        const bool threatened_lane = lanes[1] > lanes[0];
        double best_threat = 0;
        for (const auto& unit : enemies) {
            if (unit.position.y >= 16 || unit.entity.entity_kind != "character"
                || right_lane(unit.position) != threatened_lane) {
                continue;
            }
            const double priority = unit.value * (1.8 - unit.position.y / 13);
            if (!threat || priority > best_threat) {
                threat = &unit;
                best_threat = priority;
            }
        }
    }

    std::array<double, 2> forward_allies{};
    for (const auto& unit : allies) {
        if (unit.position.y >= 11) {
            forward_allies[right_lane(unit.position)] += unit.value;
        }
    }
    std::optional<Target> target;
    for (const auto& tower : observation.towers) {
        if (tower.owner == observation.owner || !tower.active.value_or(false) || !tower.position) {
            continue;
        }
        const Point position = seat_relative(*tower.position, observation.owner);
        const auto priority = std::pair(tower.tower_kind == "king",
            tower.hitpoints.value_or(0) - 180 * forward_allies[right_lane(position)]);
        if (!target || priority < target->priority) {
            target.emplace(Target{tower, position, priority});
        }
    }
    if (!target) {
        return cr::wait();
    }
    const Point attack_target = target->position;
    bool push = false;
    double wave = 8;
    for (const auto& unit : allies) {
        if (right_lane(unit.position) == right_lane(attack_target) && unit.position.y >= 8) {
            push = true;
            wave = std::max(wave, unit.position.y);
        }
    }
    for (const auto& ability : observation.own_player().abilities) {
        if (!includes(observation.ability_sources, ability.source_entity)) {
            continue;
        }
        const auto source = std::ranges::find_if(allies, [&ability](const Unit& unit) {
            return unit.entity.entity_id == ability.source_entity;
        });
        if (source != allies.end() && (distance(source->position, attack_target) < 7
            || std::ranges::any_of(enemies, [&source](const Unit& unit) {
                return distance(source->position, unit.position) <= 5;
            }))) {
            return cr::activate_ability(ability.source_entity, ability.ability_id);
        }
    }

    double reinforcements = 0;
    if (threat) {
        for (const auto& unit : allies) {
            if (distance(unit.position, threat->position) <= 5) {
                reinforcements += unit.value;
            }
        }
    }
    const double elixir = observation.effective_elixir.value_or(0);
    double best_score = 0;
    cr::Action best_action = cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& card = observation.placements[slot];
        if (!observation.hand_slots[slot] || !card || !card->effective_cost) {
            continue;
        }
        const auto card_id = card->effective_card_id.value_or(card->visible_card_id.value_or(0));
        const double cost = *card->effective_cost;
        const auto evaluate = [&](const auto& score) {
            for (const auto& [col, row] : observation.legal_cells(slot)) {
                const Point location{col + 0.5, observation.owner == 0 ? row + 0.5 : cr::rows - 0.5 - row};
                const double candidate = score(location);
                if (candidate > best_score) {
                    best_score = candidate;
                    best_action = cr::play(slot, col, row);
                }
            }
        };
        if (const auto radius = splash_radius.find(card_id); radius != splash_radius.end()) {
            const double range = 1.2 * radius->second;
            evaluate([&](Point location) {
                double hit = 0;
                for (const auto& unit : enemies) {
                    if (distance(location, unit.position) <= range) {
                        hit += spell_value(unit.entity, cost);
                    }
                }
                double chip = distance(location, attack_target) <= range ? 0.9 : 0;
                if (chip && target->tower.hitpoints && *target->tower.hitpoints < 80) {
                    chip += 4;
                }
                return hit + chip - cost * (defend ? 0.92 : 1.15) - 1.2;
            });
            continue;
        }
        if (includes(support_spells, card_id)) {
            evaluate([&](Point location) {
                double buff = 0;
                for (const auto& unit : allies) {
                    if (unit.position.y > 11 && distance(location, unit.position) <= 4) {
                        buff += unit.value;
                    }
                }
                return buff - 2 - cost;
            });
            continue;
        }

        const bool building = card_id / 1'000'000 == 27 && card_id != 27'000'013;
        const bool tank = includes(tanks, card_id);
        const bool win_condition = includes(win_conditions, card_id);
        const bool applies_pressure = includes(pressure, card_id);
        const bool cycle_card = includes(cycle, card_id);
        Point center;
        double value;
        if (building) {
            if (!threat && !includes(offensive_buildings, card_id)) {
                continue;
            }
            const bool at_bridge = card_id == 27'000'002 || card_id == 27'000'008;
            center = threat ? Point{8.5, 10} : Point{attack_target.x, at_bridge ? 12.0 : 8.0};
            value = threat ? 4.1 : elixir - 8.0;
        } else if (includes(remote_plays, card_id)) {
            center = {attack_target.x, attack_target.y - 2};
            value = elixir - (push ? 5.2 : 6.4) - (threat ? 2 : 0);
        } else if (threat) {
            const Point front = threat->position;
            const double stand_off = includes(ranged, card_id) ? 4.0 : 1.5;
            center = {front.x, std::max(2.8, front.y - stand_off)};
            value = 2.3 + std::min(3.6, lane_pressure * 0.85) - 0.4 * reinforcements;
            if (applies_pressure || (tank && !win_condition)) {
                value += 2;
            }
            if (win_condition) {
                value -= 2.6;
            }
            if (cycle_card && reinforcements == 0) {
                value -= 1.9;
            }
        } else if (tank) {
            center = {attack_target.x, !push && cost >= 7 ? 5.0 : 14.0};
            value = elixir - 6.2 + std::min(cost * 0.35, 2.3);
        } else if (applies_pressure || win_condition) {
            center = {attack_target.x, 15};
            value = elixir - (push ? 4.8 : 6.0) + std::min(cost * 0.24, 1.7);
        } else {
            center = {attack_target.x, std::clamp(wave - 3, 6.0, 14.0)};
            value = elixir - (push ? 5.3 : 7.5);
            if (cycle_card) {
                value -= 1.2;
            }
        }
        evaluate([&](Point location) {
            return value - cost * 0.22 - 0.36 * distance(location, center);
        });
    }
    return best_action;
}
