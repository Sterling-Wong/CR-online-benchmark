#include "cards.hpp"
#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& obs) {
    // A single-lane opening and a modest reserve. Never inspects the enemy hand or army.
    if (obs.effective_elixir.value_or(0) < 5 || obs.tick % 25 != 0)
        return cr::wait();

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto& place = obs.placements[slot];
        if (!place || !obs.hand_slots[slot]) continue;
        const auto* card = cr::cards::find(place->effective_card_id.value_or(place->visible_card_id.value_or(0)));
        if (!card) continue;
        int row = card->kind == cr::cards::Kind::spell ? 26 : 7;
        const int col = obs.owner == 0 ? 3 : 14;
        if (obs.owner == 1) row = cr::rows - 1 - row;
        const auto cells = obs.legal_cells(slot);
        const auto closest = std::ranges::min_element(cells, {}, [&](cr::Cell p) {
            return std::abs(p[0] - col) + std::abs(p[1] - row);
        });
        if (closest != cells.end()) return cr::play(slot, (*closest)[0], (*closest)[1]);
    }
    return cr::wait();
}
