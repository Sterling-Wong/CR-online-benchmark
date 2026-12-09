#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {
    // Reset match-specific state here.
}

cr::Action decide(const cr::Observation& obs) {
    const int front_row = obs.owner == 0 ? 12 : cr::rows - 1 - 12;
    const auto distance = [front_row](cr::Cell cell) {
        return std::abs(cell[0] - 4) + std::abs(cell[1] - front_row);
    };

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto cells = obs.legal_cells(slot);
        const auto target = std::min_element(cells.begin(), cells.end(), [&distance](cr::Cell a, cr::Cell b) {
            return distance(a) < distance(b);
        });
        if (target != cells.end()) {
            return cr::play(slot, (*target)[0], (*target)[1]);
        }
    }
    return cr::wait();
}
