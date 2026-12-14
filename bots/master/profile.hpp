// Public unit catalogue from the official Strong package at 7c3b6ca.
#pragma once
#include "cards.hpp"
#include "cr_arena.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
namespace combat {
// Stable insertion sort for the small action lists and projectile
// salvos. Keep ties in their original order without a merge buffer.
template<class Iterator, class Before>
inline void rank_small(Iterator begin, Iterator end, Before before) {
    if (begin == end) return;
    for (auto it = begin + 1; it != end; ++it) {
        if (!before(*it,*(it-1))) continue;
        auto value = std::move(*it);
        auto pos = it;
        do {
            *pos = std::move(*(pos-1));
            --pos;
        } while (pos != begin && before(value,*(pos-1)));
        *pos = std::move(value);
    }
}


using cr::cards::Stats;

// 16.635.8 character data. EntityDeaths.java @ 81c05ce30c02180c3a03234ce6f77a3ea40e15cd
// pays ManaOnDeathForOpponent to the side credited with the killing hit.
inline double death_elixir(std::string_view name) {
    if (name == "ElixirGolem1")
        return 1.;
    return name == "ElixirGolem2" || name == "ElixirGolem4" ? .5 : 0.;
}

inline const Stats* elixir_split_stats(std::string_view name) {
    static constexpr Stats golemite{.hit_speed_ms=1100, .move_speed=60, .range=800,
        .targets_ground=true, .targets_buildings=true, .buildings_only=true, .unit="ElixirGolem2",
        .ranked_hitpoints=1218, .ranked_damage=204};
    static constexpr Stats blob{.hit_speed_ms=1100, .move_speed=90, .range=800,
        .targets_ground=true, .targets_buildings=true, .buildings_only=true, .unit="ElixirGolem4",
        .ranked_hitpoints=576, .ranked_damage=102};
    if (name == golemite.unit)
        return &golemite;
    return name == blob.unit ? &blob : nullptr;
}
struct Profile {
    const Stats *stats;
    double cost;
};
inline Profile profile(std::string_view name) {
    if (const auto* stats = elixir_split_stats(name))
        return {stats, name == "ElixirGolem2" ? .8 : .4};
    // Search the existing immutable tables in order. Ordinary cards
    // take priority over a variant with the same unit name.
    if (!name.empty()) {
        for (const auto& c : cr::cards::s2_cards)
            if (c.stats.unit == name)
                return {&c.stats,double(c.base_cost) / std::max(1,c.stats.count.value_or(1))};
        for (const auto& form : cr::cards::variants)
            if (form.stats.unit == name)
                return {&form.stats,3. / std::max(1,form.stats.count.value_or(1))};
    }
    return {nullptr,1.6};
}
} // namespace combat
