#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& obs) {
    if (obs.effective_elixir.value_or(0) < 8)
        return cr::wait();
    const int column = 4;
    const int line = obs.owner == 0 ? 4 : cr::rows - 5;
    for (int slot = cr::hand_size - 1; slot >= 0; --slot) {
        const auto cells = obs.legal_cells(slot);
        const auto choice = std::ranges::min_element(cells, {}, [column, line](cr::Cell p) {
            return std::abs(p[0] - column) + std::abs(p[1] - line);
        });
        if (choice != cells.end())
            return cr::play(slot, (*choice)[0], (*choice)[1]);
    }
    return cr::wait();
}
