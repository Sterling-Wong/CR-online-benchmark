#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {}

cr::Action decide(const cr::Observation& obs) {
    if (obs.tick % 20 || obs.effective_elixir.value_or(0) < 4)
        return cr::wait();
    const int column = obs.tick / 200 % 2 == 0 ? 4 : 13;
    const int line = obs.owner == 0 ? 9 : cr::rows - 10;
    for (int offset = 0; offset < cr::hand_size; ++offset) {
        const int slot = (obs.tick / 20 + offset) % cr::hand_size;
        const auto cells = obs.legal_cells(slot);
        const auto choice = std::ranges::min_element(cells, {}, [column, line](cr::Cell p) {
            return std::abs(p[0] - column) + std::abs(p[1] - line);
        });
        if (choice != cells.end())
            return cr::play(slot, (*choice)[0], (*choice)[1]);
    }
    return cr::wait();
}
