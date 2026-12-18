#include "actions.hpp"

namespace {

arena::Memory memory;

} // namespace

void init(int /*seat*/) {
    memory = {};
}

cr::Action decide(const cr::Observation& obs) {
    using namespace arena;
    memory.update(obs);
    if (std::any_of(obs.pending_actions.begin(), obs.pending_actions.end(), [&](const auto& action) {
            return action.owner == obs.owner;
        })) return cr::wait();

    const bool any_play = std::any_of(obs.hand_slots.begin(), obs.hand_slots.end(), [](bool b) { return b; });
    if (!any_play && obs.ability_sources.empty()) return cr::wait();

    const Situation s(obs, memory);
    const int steps = s.board.size() > 55 ? 15 : (s.weakest_ally < 1700 ? 23 : 19);
    const int options_per_card = s.board.size() > 55 ? 4 : 7;
    const double threshold = s.elixir < 6 ? 0.40 : (s.elixir < 9.55 ? 0.27 : 0.03);
    double best = threshold;
    cr::Action action = cr::wait();
    std::optional<Outcome> baseline;

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        if (!obs.hand_slots[slot] || !obs.placements[slot]) continue;
        const auto& placement = *obs.placements[slot];
        const auto id = placement.effective_card_id.value_or(placement.visible_card_id.value_or(0));
        if (!id) continue;
        Profile p = profile(id, placement.form_code.value_or(0));
        p.cost = placement.effective_cost.value_or(p.cost);
        if (p.cost > s.elixir + 1e-5) continue;
        Choices choices(s, slot);
        if (p.spell && !is_remote(p.id)) {
            spell_choices(s, p, slot, choices);
        } else {
            defense_choices(s, p, choices);
            attack_choices(s, p, choices);
            low_pressure_choices(s, p, choices);
        }
        for (const auto& option : choices.shortlist(options_per_card)) {
            if (!baseline) baseline = simulate(s.board, {}, s.overtime, steps);
            const double score = tactical_score(s, p, option, *baseline, steps);
            if (score > best) {
                best = score;
                action = cr::play(slot, option.cell[0], obs.own_row(option.cell[1]));
            }
        }
    }

    if (!obs.ability_sources.empty()) {
        for (const auto& ability : obs.own_player().abilities) {
            if (!ability.available.value_or(true) ||
                std::find(obs.ability_sources.begin(), obs.ability_sources.end(), ability.source_entity) ==
                    obs.ability_sources.end()) continue;
            const auto body = std::find_if(s.board.begin(), s.board.end(), [&](const auto& b) {
                return b.team == 0 && b.entity_id == ability.source_entity && b.hp > 0;
            });
            if (body == s.board.end()) continue;
            const double score = ability_value(s, ability, *body);
            if (score > best) {
                best = score;
                action = cr::activate_ability(ability.source_entity, ability.ability_id);
            }
        }
    }
    return action;
}
