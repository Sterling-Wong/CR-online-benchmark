#pragma once
#include "defense.hpp"

namespace expert {
struct Push {
    const cr::Tower* target = nullptr;
    double support = 0., resistance = 0.;
    bool screen = false, backline = false, open = false;
};

inline Push focus(const cr::Observation& obs) {
    Push lanes[2];
    const cr::Tower* king = nullptr;
    for (const auto& t : obs.towers) {
        if (t.owner == obs.owner || !t.position || !t.active.value_or(false))
            continue;
        if (t.tower_kind == "king")
            king = &t;
        else
            lanes[(*t.position)[0] > 9000].target = &t;
    }
    for (const auto& e : obs.entities) {
        if (!e.position || (e.entity_kind != "character" && e.entity_kind != "building"))
            continue;
        auto& side = lanes[(*e.position)[0] > 9000];
        const double y = obs.own_y((*e.position)[1]) / 1000.;
        const double hp = e.hitpoints.value_or(e.max_hitpoints.value_or(400)) + e.shield.value_or(0);
        if (hp <= 0)
            continue;
        const auto* stats = combat::profile(e.name).stats;
        const double power = std::min(3., hp / 1100. + (stats ? dps(*stats) : 140.) / 320.);
        if (e.owner == obs.owner && y >= 9. && e.entity_kind == "character") {
            side.support += power * (y < 12. ? .55 : 1.);
            side.screen |= hp > 1250 && y > 11.;
            side.backline |= stats && stats->range.value_or(0) > 3200;
        } else if (e.owner != obs.owner && y > 11. && y < 24.) {
            side.resistance += power;
        }
    }
    const auto score = [&](Push& lane) {
        lane.open = !lane.target;
        if (lane.open)
            lane.target = king;
        if (!lane.target)
            return -100.;
        const double hp = lane.target->hitpoints.value_or(4858);
        return -hp / 1000. + 1.6 * std::min(lane.support, 6.) - .65 * lane.resistance;
    };
    const double left = score(lanes[0]), right = score(lanes[1]);
    return lanes[right == left ? obs.owner : int(right > left)];
}

inline cr::Action advance(const cr::Observation& obs, const Push& lane, double elixir, double opponent,
                          bool log_spent) {
    const auto& target = *lane.target;
    const double tx = (*target.position)[0] / 1000., ty = obs.own_y((*target.position)[1]) / 1000.;
    const double sign = tx < 9. ? 1. : -1.;
    const bool attack = lane.support >= 1.4 || opponent < 3.5;
    const bool fast = obs.elixir_multiplier.value_or(1.) > 1.;
    double best = 0.;
    cr::Action answer = cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (elixir < cost)
            continue;
        const auto* variant = find_stats(id, p->form_code.value_or(0));
        const Stats& s = variant ? *variant : card->stats;
        const bool remote = id == GoblinBarrel.id || id == Graveyard.id || id == GoblinDrill.id || id == Miner.id;
        const bool siege = id == Xbow.id || id == Mortar.id;
        const bool win = remote || siege || s.buildings_only.value_or(false);
        const bool ranged = s.range.value_or(0) >= 3300;
        const double hp = s.ranked_hitpoints.value_or(500);
        const bool tank = hp >= 2100 && !ranged;
        double x = tx, y = 14.5, value = 0.;
        if (card->kind == Kind::spell && !remote) {
            const auto cast = spell_cast(obs, slot, *card, s, cost);
            if (cast && 5. + cast->value > best) {
                best = 5. + cast->value;
                answer = cr::play(slot, cast->cell[0], cast->cell[1]);
            }
            if (id == BarbLog.id || id == Log.id) {
                value = (attack ? 4. : 1.);
            } else if (id == Rage.id || id == Freeze.id) {
                if (lane.support < 4.)
                    continue;
                y = ty - 2.;
                value = 7.;
            } else if (card->ranked_crown_damage > 0 && id != RoyalDelivery.id &&
                       (elixir > 9.5 || (attack && elixir >= cost + 2. && cost <= 3.))) {
                y = ty - 1.;
                value = 1.5;
            } else
                continue;
        } else if (remote) {
            x += id == Miner.id ? -sign : 0.;
            y = ty + (id == Miner.id ? 2. : id == GoblinDrill.id ? -2. : 0.);
            value = 5. + (lane.screen ? 3. : 0.) + (id == GoblinBarrel.id && log_spent ? 2. : 0.);
            if (id == Graveyard.id && !lane.screen)
                value -= 3.;
        } else if (card->kind == Kind::building) {
            if (siege) {
                x -= sign;
                y = 12.5;
                value = 5.;
            } else if (elixir >= 9.5) {
                x = 9. - sign * .5;
                y = id == ElixirCollector.id ? 5.5 : 10.5;
                value = 1.;
            } else
                continue;
        } else {
            value = 3. + (win ? 2.5 : 0.) + (p->form_code.value_or(0) > 0 ? .75 : 0.);
            if (lane.screen && (ranged || s.flying.value_or(false) || cost <= 2.))
                value += 3.;
            if (tank && !lane.screen)
                value += lane.backline ? 4. : 1.7;
            if (lane.screen && tank && !win)
                value -= 1.5;
            if (id == HogRider.id || id == SkeletonBalloon.id)
                x -= 2. * sign;
            if (id == Golem.id || id == LavaHound.id || id == ElectroGiant.id) {
                if (!attack) {
                    x = 9. - sign * .5;
                    y = 6.5;
                }
            }
            if (!attack && cost <= 1. && obs.entities.empty())
                y = 8.5;
            if (obs.own_player().crowns && !remote) {
                x = lane.open ? tx : 9. + sign * .5;
                y = 20.5;
            }
        }
        const bool cycle = cost <= 1.;
        const double required = attack ? (fast ? 0. : .5) : win ? 2.5 : fast ? 2. : 3.5;
        if (elixir < 9.4 && (elixir - cost < required ||
            (!attack && !cycle && !win && elixir < (fast ? 6. : 8.))))
            continue;
        auto cells = obs.legal_cells(slot);
        if (cells.empty())
            continue;
        auto distance = [&](cr::Cell c) {
            return std::hypot(c[0] + .5 - x, obs.own_row(c[1]) + .5 - y);
        };
        const auto cell = std::ranges::min_element(cells, {}, distance);
        value -= .09 * distance(*cell);
        if (value > best) {
            best = value;
            answer = cr::play(slot, (*cell)[0], (*cell)[1]);
        }
    }
    return answer;
}
} // namespace expert
