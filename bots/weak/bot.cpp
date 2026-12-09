#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& observation) {
    if (observation.tick % 40 >= 5) {
        return cr::wait();
    }

    const int target_row = observation.owner == 0 ? 10 : cr::rows - 1 - 10;
    const auto distance = [target_row](cr::Cell cell) {
        return std::abs(cell[0] - 3) + std::abs(cell[1] - target_row);
    };
    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto cells = observation.legal_cells(slot);
        const auto target = std::ranges::min_element(cells, {}, distance);
        if (target != cells.end()) {
            return cr::play(slot, (*target)[0], (*target)[1]);
        }
    }
    return cr::wait();
}
