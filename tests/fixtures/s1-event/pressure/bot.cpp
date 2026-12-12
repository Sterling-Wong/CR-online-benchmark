#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& obs) {
    const int column = 12;
    const int line = obs.owner == 0 ? 13 : cr::rows - 14;
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto cells = obs.legal_cells(slot);
        const auto choice = std::ranges::min_element(cells, {}, [column, line](cr::Cell p) {
            return std::abs(p[0] - column) + std::abs(p[1] - line);
        });
        if (choice != cells.end())
            return cr::play(slot, (*choice)[0], (*choice)[1]);
    }
    return cr::wait();
}
