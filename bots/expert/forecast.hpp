// Unit catalogue reused from the official Strong package at 7c3b6ca.
#pragma once
#include "cards.hpp"
#include "cr_arena.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
namespace combat {
using cr::cards::Stats;
struct Profile {
    const Stats *stats;
    double cost;
};
inline Profile profile(std::string_view name) {
    static const auto catalogue = [] {
        std::map<std::string_view, Profile> data;
        for (const auto &card : cr::cards::s2_cards) {
            if (card.stats.unit.empty())
                continue;
            data.try_emplace(card.stats.unit,
                             Profile{&card.stats, double(card.base_cost) /
                                                      std::max(1, card.stats.count.value_or(1))});
        }
        for (const auto &form : cr::cards::variants)
            if (!form.stats.unit.empty())
                data.try_emplace(form.stats.unit,
                                 Profile{&form.stats, 3.0 / std::max(1, form.stats.count.value_or(1))});
        return data;
    }();
    auto it = catalogue.find(name);
    return it == catalogue.end() ? Profile{nullptr, 1.6} : it->second;
}
} // namespace combat
