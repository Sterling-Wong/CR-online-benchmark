#pragma once

#include "strategy.hpp"

#include <string_view>

namespace arena {

inline double spell_material(const Spell& spell, const Body& body, Vec pos) {
    if (!spell_target(spell, body) || body.tower >= 0 ||
        !spell_covers(spell, pos, body.p.radius * 0.25)) return 0;
    double damage = spell_damage(spell, body);
    if (spell.id == Poison && body.p.speed > 0) damage *= 0.56;
    if (spell.id == Earthquake && body.p.speed > 0) damage *= 0.69;
    const double fraction = std::min(1.0, damage / std::max(30.0, body.hp));
    if (!body.arrived && body.ready > spell.delay + spell.duration + 0.35) return 0;
    const double impact = body.arrived ? body_value(body) : 0.72 * body.p.cost / body.p.count;
    const double close = std::clamp((19.0 - body.at.y) / 11.0, 0.0, 1.0);
    return impact * (fraction * (0.95 + close * 0.19) + (fraction >= 0.98 ? 0.16 : 0)) +
           close * impact * (spell.disable * 0.15 + spell.push * 0.09);
}

inline double chip_plan(const Situation& s, const Profile& p, const Spell& spell, const Body& tower) {
    if (spell.crown <= 0 || !spell_covers(spell, tower.at, tower.p.radius * 0.30)) return 0;
    if (s.damage_in_flight[tower.tower] > tower.hp + 10) return -3.4;
    const double hp = tower.hp - std::min(s.damage_in_flight[tower.tower] * 0.85, tower.hp - 1);
    if (hp <= spell.crown) return tower.tower == 2 || s.overtime ? 10 : 6.7;
    if (tower.tower == 2 && !tower.awake) return -1.45;
    if (tower.tower == 2) return 0;
    const double next = hp - spell.crown;
    const double seconds = 0.001 * s.obs.remaining_ms.value_or(180000);
    const bool tiebreak_close = s.crown_difference == 0 && s.overtime && seconds < 38;
    double bump = 0.0;
    if (tiebreak_close && next <= s.weakest_ally - 20 && s.weakest_enemy >= s.weakest_ally - 300)
        bump += 2.05 + 0.035 * std::max(0.0, 30.0 - seconds);
    if (next <= spell.crown * 0.95 && spell.crown >= 135) bump += 0.86;
    if (seconds < 21.0 && s.crown_difference < 0 && next < 850) bump += 0.6;
    if (spell.crown >= 175 && !s.overtime && s.obs.tick > 1330 && s.crown_difference > 0) return bump;
    if (spell.crown >= 168 && s.obs.tick >= 1300 && s.crown_difference <= 0) {
        const double rotations = std::ceil(hp / spell.crown);
        const double fuel = s.elixir + s.rate * std::min(seconds - 2.0, 43.0) / 2.8;
        const double pressure = s.urgency(0) + s.urgency(1);
        const double required = rotations * p.cost + (rotations - 1) * s.cycle_cost + 5.0 + 1.1 * pressure;
        if (rotations <= (p.id == Rocket ? 3 : 2) && required <= fuel && seconds > 5 &&
            (s.elixir >= p.cost + 1.4 || s.rate >= 2)) {
            const double window = std::clamp((fuel - required) * 0.145, 0.0, 1.1);
            bump += 1.30 + window - std::min(1.35, 0.34 * pressure);
            if (p.id == Rocket) bump += 0.61;
            if (s.crown_difference < 0 && seconds < 32) bump += 0.58;
        }
    }
    return bump;
}

inline void spell_choices(const Situation& s, const Profile& p, int slot, Choices& choices) {
    const Spell base = spell_for(p, {});
    const bool utility = p.id == Freeze || p.id == Rage || p.id == Tornado;
    if (s.enemies.empty() && !utility && base.crown <= 0) return;
    std::vector<std::pair<const Body*, Vec>> projected;
    for (const auto* enemy : s.enemies) {
        const double delay = base.delay + (p.id == Delivery ? 0 : 0.28) +
                             (p.id == Poison ? 0.50 : 0);
        projected.push_back({enemy, enemy_projection(s, *enemy, delay)});
    }
    std::vector<Choice> scored;
    scored.reserve(100);
    for (const auto& abs_cell : s.obs.legal_cells(slot)) {
        const cr::Cell cell{abs_cell[0], s.obs.own_row(abs_cell[1])};
        Spell spell = base;
        spell.at = cell_position(cell);
        const int side = lane(spell.at);
        double material = 0;
        double control = 0;
        double tower = 0;
        double extra = 0;
        std::array<double, 3> lightning{};
        for (const auto& [enemy, pos] : projected) {
            const double value = spell_material(spell, *enemy, pos);
            if (spell.limit) {
                double next = value;
                for (double& n : lightning) if (next > n) std::swap(n, next);
            } else {
                material += value;
            }
            if (!utility || !spell_covers(spell, pos)) continue;
            if (p.id == Freeze) control += 0.15 * body_value(*enemy);
            if (p.id == Tornado && pos.y <= 18.0 && !enemy->p.building) {
                control += body_value(*enemy) * 0.11;
                if (s.kings[0] && !s.kings[0]->awake && pos.y < 11 &&
                    (enemy->p.building_only || enemy->p.id == Miner) &&
                    dist2(spell.at, s.kings[0]->at) < 4.8 &&
                    dist2(pos, s.kings[0]->at) < 34.0)
                    extra += 2.05;
            }
        }
        if (spell.limit) material = lightning[0] + lightning[1] + lightning[2];
        for (const auto& body : s.board) {
            if (body.hp <= 0 || body.team != 1 || body.tower < 0) continue;
            if (spell_covers(spell, body.at, body.p.radius * 0.30)) {
                extra += chip_plan(s, p, spell, body);
                if (body.tower < 2) tower += std::min(spell.crown, body.hp) * 0.0026;
                if (p.id == Freeze && body.tower < 2)
                    control += std::clamp(s.lanes[body.tower].advance / 4, 0.0, 2.0);
            }
        }
        if (p.id == Rage && spell.at.y > 10.0) {
            for (const auto& ally : s.board) {
                if (ally.team == 0 && ally.tower < 0 && !ally.p.building && ally.hp > 0 &&
                    spell_covers(spell, ally.at + Vec{0, 0.85}))
                    control += 0.22 * body_value(ally);
            }
        }
        if (p.id == Tornado && s.elixir >= 4.0 && material >= 0.5) {
            for (const auto& ally : s.board) {
                if (ally.team == 0 && ally.tower < 0 && ally.hp > 0 && ally.p.splash > 1 &&
                    dist2(ally.at, spell.at) < 26) control += 0.36;
            }
        }
        const double merit = material + tower + 0.9 * control + extra;
        if (merit < 0.22) continue;
        const double defensive = spell.at.y < 16.3 ? std::min(0.52, s.urgency(side) * 0.12) : 0;
        const double reserve = spell.at.y > 17.5 ? risk(s, p, side, false) * 0.55 : 0;
        const double plan = material * 0.36 + control * 0.67 + extra * 0.82 + defensive - reserve;
        scored.push_back({cell, slot, Intent::spell, plan, plan + merit});
    }
    std::sort(scored.begin(), scored.end(), [](const Choice& a, const Choice& b) {
        return a.priority > b.priority;
    });
    std::vector<cr::Cell> selected;
    for (const auto& option : scored) {
        const bool similar = std::any_of(selected.begin(), selected.end(), [&](cr::Cell other) {
            return dist2(cell_position(other), cell_position(option.cell)) <= 1.1;
        });
        if (similar) continue;
        choices.exact(option.cell, option.intent, option.plan, option.priority - option.plan);
        selected.push_back(option.cell);
        if (selected.size() >= 8) break;
    }
}

struct Response {
    Profile card;
    Vec at;
    double strength = 0;
    double certainty = 0;
};

inline double response_fit(const Profile& attacker, const Profile& defender) {
    if (defender.building && defender.id != Pump && defender.id != Drill) {
        if (attacker.id == Hog || attacker.id == Hogs || attacker.id == BattleRam ||
            attacker.id == WallBreakers || attacker.id == Balloon || attacker.id == RamRider)
            return defender.hits_air || !attacker.air ? 1.23 : 0.82;
        if (is_siege(attacker.id)) return 0.67;
    }
    if (defender.spell) {
        if (attacker.id == Barrel && (defender.id == Log || defender.id == BarbBarrel ||
            defender.id == Arrows || defender.id == Snowball || defender.id == Delivery)) return 1.36;
        if (attacker.id == Graveyard && defender.id == Poison) return 1.42;
        return 0;
    }
    if (attacker.id == Graveyard || attacker.id == Barrel) {
        if (defender.splash > 0.8 && !defender.building_only) return 0.93;
        if (defender.id == MotherWitch) return 1.02;
        return 0;
    }
    if (attacker.air && !defender.hits_air) return 0;
    if (defender.building_only || defender.damage <= 0) return 0;
    if (attacker.id == Miner && defender.cost <= 4 && defender.hp > 800) return 0.73;
    if (attacker.id == Drill && defender.splash > 0.7) return 0.91;
    if (attacker.id == Balloon || attacker.id == Lava || attacker.id == SkeletonBarrel)
        return defender.damage * defender.count / defender.period > 260 ? 0.95 : 0.5;
    if (defender.count >= 3 && !attacker.air && attacker.splash == 0) return 0.89;
    if (defender.id == Pekka || defender.id == MiniPekka || defender.id == Hunter ||
        defender.id == InfernoDragon || defender.id == MightyMiner) return 0.92;
    if (is_siege(attacker.id) && defender.hp > 1700) return 0.94;
    return 0;
}

inline Response expected_response(const Situation& s, const Profile& attacker, Vec where) {
    Response best;
    double rank = 0;
    if (s.memory.foe_elixir < 1.95 || s.memory.foe_cards.size() < 3) return best;
    const int side = lane(where);
    const auto* target = s.target_tower(side);
    const double inside = side == 0 ? 1 : -1;
    for (const auto& [id, order] : s.memory.foe_cards) {
        const int cycles = s.memory.foe_plays - order;
        if (cycles < 4) continue;
        const Profile counter = profile(id);
        if (counter.cost > s.memory.foe_elixir + 0.55 || counter.cost < 1) continue;
        const double strength = response_fit(attacker, counter);
        const double priority = strength * std::max(0.5, 1.16 - 0.063 * counter.cost);
        if (priority <= rank) continue;
        rank = priority;
        best.card = counter;
        best.strength = strength;
        best.certainty = std::clamp((s.memory.foe_elixir - counter.cost + 1.0) / 3.0, 0.28, 1.0);
        if (is_remote(attacker.id) && target) {
            const double y = std::max(16.8, where.y + 1.2);
            best.at = {std::clamp(where.x + inside * 0.35, 0.5, 17.5), y};
        } else if (counter.building) {
            const double offset = attacker.id == RoyalGiant || is_siege(attacker.id) ? 2.5 : 3.7;
            best.at = {bridge(side) + inside * offset, 20.5};
        } else {
            best.at = {bridge(side) + inside * (counter.range >= 3 ? 1.65 : 0.7), 20.9};
        }
    }
    return best;
}

inline double attack_discount(const Situation& s, const Profile& p, const Choice& choice,
                              Vec where, double damage_value, const Outcome& baseline, int steps) {
    if (choice.intent != Intent::attack || !is_win_condition(p.id) || damage_value < 0.34)
        return 0;
    const Response response = expected_response(s, p, where);
    if (response.strength <= 0) return 0;
    const double weight = response.certainty * (0.30 + 0.13 * response.strength);
    if (response.card.spell)
        return std::min(3.25, damage_value) * weight;
    Board hypothetical = s.board;
    const auto own_spell = add_play(hypothetical, p, where);
    const auto start = hypothetical.size();
    spawn_group(hypothetical, response.card, response.at, response.card.deploy + 0.72);
    for (std::size_t i = start; i < hypothetical.size(); ++i) hypothetical[i].team = 1;
    const Outcome contested = simulate(std::move(hypothetical), own_spell, s.overtime, steps);
    const double denied = damage_value - std::max(0.0, baseline.towers[1] - contested.towers[1]);
    const double pressure_cost = std::max(0.0, response.card.cost - p.cost) * 0.14;
    return std::min(3.75, std::max(0.0, denied - pressure_cost)) * weight;
}

inline double tactical_score(const Situation& s, const Profile& p, const Choice& choice,
                             const Outcome& baseline, int steps) {
    Board board = s.board;
    const Vec where = placement_position(s.obs, choice.slot, choice.cell);
    const auto spell = add_play(board, p, where);
    const auto result = simulate(std::move(board), spell, s.overtime, steps);
    const double kept = result.material[0] - baseline.material[0];
    const double killed = baseline.material[1] - result.material[1];
    const double defended = result.towers[0] - baseline.towers[0];
    const double attacked = baseline.towers[1] - result.towers[1];
    const double tower_scale = s.crown_difference > 0 ? 1.21 : 1.07;
    double score = 0.61 * kept + 0.88 * killed + tower_scale * defended + 1.02 * attacked +
                   choice.plan + tempo(s, p) - expenditure(s, p);
    score -= attack_discount(s, p, choice, where, attacked, baseline, steps);
    if (choice.intent == Intent::attack && s.crown_difference <= 0 &&
        is_win_condition(p.id) && s.urgency(0) + s.urgency(1) < 2.7)
        score += std::clamp((4.6 - s.memory.foe_elixir) * 0.14, 0.0, 0.62);

    if (choice.intent == Intent::defend) {
        const double trade = killed + defended;
        if (trade < 0.28)
            score -= (p.building ? 0.78 : 0.39) * std::max(0.0, (0.28 - trade) / 0.28);
        if (where.y > 12.5 && p.range > 3.7 && !p.building) score -= 0.21;
    }
    if (p.id == Pump && choice.intent == Intent::deploy) score += 0.88;
    if (p.id == Graveyard && choice.intent == Intent::attack) score += 0.33;
    if (p.id == Drill && choice.intent == Intent::attack) score += 0.27;
    if (p.id == Mortar && choice.intent == Intent::attack) score += 0.18;
    if (p.id == Skeletons && p.form == 1 && choice.intent == Intent::cycle) score -= 0.28;
    if (p.spell && !is_remote(p.id) && attacked < 0.1 && kept + killed + defended < 0.25) score -= 0.35;
    if (choice.intent == Intent::support && result.material[0] < baseline.material[0] + 0.3) score -= 0.50;
    if (is_remote(p.id) && choice.intent == Intent::attack) {
        for (const auto& entity : s.obs.entities) {
            if (entity.owner != s.obs.owner && entity.entity_kind == "area" && entity.position &&
                entity.name.find("Poison") != std::string::npos &&
                dist2(position(s.obs, *entity.position), where) < 17)
                score -= p.id == Graveyard ? 1.15 : 0.62;
        }
    }
    return score;
}

inline double ability_value(const Situation& s, const cr::Ability& ability, const Body& b) {
    const double cost = ability.elixir_cost.value_or(1.0);
    if (cost > s.elixir + 1e-5 || b.ready > 0.15 || b.hp < 65) return -100;
    const int side = lane(b.at);
    const Body* tower = s.target_tower(side);
    const double to_tower = tower ? dist(tower->at, b.at) : 25;
    double close = 0;
    double melee = 0;
    double ranged = 0;
    double cluster = 0;
    double approaching = 0;
    double can_hit_soon = 0;
    for (const auto* enemy : s.enemies) {
        const Vec offset = enemy->at - b.at;
        const double d = std::sqrt(norm2(offset));
        if (d < 5.5) {
            const double value = body_value(*enemy);
            close += value * (1.0 - 0.08 * d);
            if (!enemy->p.air && offset.y > -1.5) approaching += value;
            if (d < 2.55) melee += value;
            if (d > 1.15 && enemy->p.range > 3.1) ranged += value;
            if (can_hit(b.p, *enemy) && d < b.p.range + 1.5) can_hit_soon += value;
        }
        if (d < 7.0 && !enemy->p.air) cluster += 0.38;
    }
    const std::string_view name = ability.ability_id;
    double value = 0;
    if (name == "ArcherQueenRapid") {
        value = 0.82 * can_hit_soon + 0.33 * melee + (to_tower <= 6.7 ? 2.3 : 0);
    } else if (name == "Knight_hero_Ability") {
        value = 0.46 * close + 0.25 * melee + (to_tower < 7.0 ? 0.75 : 0);
    } else if (name == "ChampGuardianAbility") {
        value = 0.56 * approaching + 0.14 * ranged + (to_tower < 8.5 ? 1.1 : 0);
    } else if (name == "GoldenKnightChain") {
        value = 0.56 * approaching + cluster + (to_tower < 7.25 && cluster > 0 ? 1.35 : 0);
    } else if (name == "MightyMinerLaneSwitch") {
        const auto* other = s.target_tower(1 - side);
        value = 0.53 * melee + (other && tower && b.at.y > 18.5 && other->hp + 1700 < tower->hp ? 1.5 : 0);
        if (to_tower < 3.0) value -= 1.4;
    } else if (name == "Deflect") {
        value = 0.58 * ranged + 0.25 * melee + (to_tower < 7.5 ? 1.15 : 0);
    } else if (name == "MiniPekkHeroAbility") {
        value = (b.hp > 650 ? 0.82 : 0) + 0.33 * close + (b.at.y > 11 ? 0.44 : 0);
    } else if (name == "ValkyrieHero_Ability") {
        value = 0.53 * close + 0.26 * melee + (to_tower < 5 ? 0.86 : 0);
    } else if (name == "Musketeer_hero_Ability") {
        value = 0.51 * can_hit_soon + (b.at.y < 17 ? 0.8 : 0.2) + (to_tower < 7 ? 0.9 : 0);
    } else if (name == "ElectroWizardHero_Ability" || name == "IceWizardHero_ability") {
        value = 0.52 * close + 0.31 * melee;
    } else if (name == "EliteArcherHero_Ability" || name == "BowlerHeroAbility") {
        value = 0.58 * approaching + (to_tower < 8 ? 0.86 : 0);
    } else if (name == "BalloonHero_Ability" || name == "MegaMinion_Teleport_Ability") {
        value = 0.50 * approaching + (to_tower < 7 ? 0.9 : 0);
    } else if (name == "DarkPrinceHero_Ability" || name == "BerserkerHeroAbility") {
        value = 0.45 * close + (b.hp > 400 ? 0.52 : 0) + (to_tower < 6 ? 0.83 : 0);
    } else if (name == "BarbLogHeroAbility") {
        value = 0.53 * approaching + (to_tower < 5.5 ? 0.42 : 0);
    } else {
        value = 0.42 * close;
    }
    if (b.hp < 280 && name != "Deflect" && name != "Knight_hero_Ability") value -= 0.50;
    const double reserve = std::max(0.0, s.urgency(1 - side) - 2.3) * 0.16;
    return value - 0.83 * cost - reserve + std::max(0.0, s.elixir - 8.4) * 0.16;
}

} // namespace arena
