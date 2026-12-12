// Expert uses public spell contacts and unit profiles adapted from Strong at 7c3b6ca.
#include "push.hpp"
#include <set>

namespace {
struct Strategy {
    cr::Id sequence = 0;
    std::set<std::string> paid;
    double enemy_elixir = 6.;
    int tick = 0, enemy_plays = 0;
    std::map<cr::Id, int> last_seen;
    bool just_spent(cr::Id id) const {
        const auto it = last_seen.find(id);
        return it != last_seen.end() && enemy_plays - it->second < 4;
    }
    void update(const cr::Observation& obs) {
        const double rate = obs.elixir_multiplier.value_or(1.) / 56.;
        auto refill = [&](int next) {
            enemy_elixir = std::min(10., enemy_elixir + std::max(0, next - tick) * rate);
            tick = std::max(tick, next);
        };
        for (const auto& e : obs.events) {
            if (e.seq <= sequence)
                continue;
            sequence = e.seq;
            if (e.owner != 1 - obs.owner ||
                (e.event_type != "action_executed" && e.event_type != "card_revealed"))
                continue;
            const auto& native = e.data.get("native_event_id");
            if (!native.is_null() && !paid.insert(native.as<std::string>()).second)
                continue;
            refill(std::min(e.tick, obs.tick));
            const auto* card = cr::cards::find(e.card_id.value_or(0));
            if (card)
                last_seen[card->id] = ++enemy_plays;
            const auto& cost = e.data.get("effective_cost");
            const double spent = cost.is_null() ? (card ? std::max(1, card->base_cost) : 0.) : cost.number();
            enemy_elixir = std::max(0., enemy_elixir - spent);
        }
        refill(obs.tick);
    }
} memory;

std::optional<cr::Action> choose_ability(const cr::Observation &obs, const cr::Tower *target) {
    std::optional<cr::Action> ability;
    for (const auto &a : obs.own_player().abilities) {
        if (!a.available.value_or(true) || a.remaining_cooldown_ms.value_or(0) > 0 ||
            a.charges.value_or(1) < 1 || a.elixir_cost.value_or(0.) > obs.effective_elixir.value_or(0.) ||
            std::ranges::find(obs.ability_sources, a.source_entity) == obs.ability_sources.end())
            continue;
        for (const auto &u : obs.entities)
            if (u.owner == obs.owner && u.entity_id == a.source_entity && u.position) {
                const bool close = std::hypot((*target->position)[0] - (*u.position)[0],
                                              (*target->position)[1] - (*u.position)[1]) < 5500;
                int count = 0;
                for (const auto &e : obs.entities)
                    if (e.owner != obs.owner && e.position && e.entity_kind == "character" &&
                        std::hypot((*e.position)[0] - (*u.position)[0],
                                   (*e.position)[1] - (*u.position)[1]) <= 4200)
                        ++count;
                bool trigger = close || count >= 2;
                if (a.ability_id == "MightyMinerLaneSwitch")
                    trigger = !close && count >= 2;
                if (a.ability_id == "MiniPekkHeroAbility")
                    trigger = true;
                if (trigger) {
                    ability = cr::activate_ability(a.source_entity, a.ability_id);

                    break;
                }
            }
    }
    return ability;
}

} // namespace

void init(int) { memory = {}; }

cr::Action decide(const cr::Observation& obs) {
    using namespace cr::cards;
    memory.update(obs);
    const double elixir = obs.effective_elixir.value_or(0.);
    if (!obs.pending_actions.empty())
        return cr::wait();

    const auto lane = expert::focus(obs);
    if (!lane.target)
        return cr::wait();
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& p = obs.placements[slot];
        if (!p || !obs.hand_slots[slot])
            continue;
        const auto id = p->effective_card_id.value_or(p->visible_card_id.value_or(0));
        const auto* card = find(id);
        if (!card || card->ranked_crown_damage <= 0)
            continue;
        const double cost = p->effective_cost.value_or(card->base_cost);
        if (cost > elixir)
            continue;
        for (const auto& t : obs.towers) {
            if (t.owner == obs.owner || !t.active.value_or(false) ||
                t.hitpoints.value_or(8000) > card->ranked_crown_damage)
                continue;
            const auto* stats = find_stats(id, p->form_code.value_or(0));
            const auto cast = expert::spell_cast(obs, slot, *card, stats ? *stats : card->stats, cost);
            if (cast && cast->value >= 90.)
                return cr::play(slot, cast->cell[0], cast->cell[1]);
            break;
        }
    }
    if (auto skill = choose_ability(obs, lane.target))
        return *skill;
    const auto incoming = expert::approach(obs);
    if (incoming.lead && incoming.risk() > .58 &&
        (incoming.eta <= 3.6 || (incoming.direct && incoming.eta <= 4.8)))
        return expert::intercept(obs, incoming, elixir);
    if (obs.tick < 180 && obs.entities.empty() && memory.enemy_plays == 0 && elixir < 9.5 &&
        !std::ranges::any_of(obs.placements, [](const auto& p) {
            return p && p->effective_cost.value_or(10.) <= 1.;
        }))
        return cr::wait();
    return expert::advance(obs, lane, elixir, memory.enemy_elixir, memory.just_spent(Log.id));
}
