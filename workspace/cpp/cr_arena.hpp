#ifndef CR_BENCHMARK_ARENA_HPP
#define CR_BENCHMARK_ARENA_HPP

#include <array>
#include <concepts>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cr {

inline constexpr int columns = 18;
inline constexpr int rows = 32;
inline constexpr int hand_size = 4;
inline constexpr int units_per_cell = 1000;

using Id = std::int64_t;
using Point = std::array<int, 2>;  // [x, y] in arena units
using Cell = std::array<int, 2>;   // [column, row]

class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;
    using Value = std::variant<std::monostate, bool, Id, double, std::string, Array, Object>;

    Json() = default;
    template<class T> requires std::convertible_to<T, Value>
    explicit Json(T&& value) : value_(std::forward<T>(value)) {}

    static Json parse(std::string_view text);
    const Json& get(std::string_view key) const;
    bool is_null() const { return std::holds_alternative<std::monostate>(value_); }
    template<class T> const T& as() const { return std::get<T>(value_); }
    double number() const;

private:
    Value value_;
};

struct Ability {
    Id source_entity;
    std::string ability_id;
    std::optional<double> elixir_cost;
    std::optional<bool> available;
};

struct Player {
    int owner;
    int crowns;
    std::vector<Id> tower_ids;
    std::vector<Id> hand;
    std::vector<Id> deck;
    std::vector<Id> cycle;
    std::optional<Id> next_card;
    std::optional<double> elixir_exact;
    std::vector<Ability> abilities;
};

struct Entity {
    Id entity_id;
    int owner;
    std::string name;
    std::optional<Point> position;
    std::optional<int> hitpoints;
    std::optional<int> max_hitpoints;
    std::optional<Id> native_data_global_id;
    std::string entity_kind;
    std::optional<int> shield;
};

struct Tower : Entity {
    std::optional<bool> active;
    std::string tower_kind;
    std::optional<Id> tower_troop_id;
};

struct Event {
    Id seq;
    int tick;
    std::optional<int> owner;
    std::string event_type;
    std::optional<Id> card_id;
    std::optional<Id> entity_id;
    std::optional<Point> position;
    Json data;
};

struct Placement {
    std::optional<Id> visible_card_id;
    std::optional<Id> effective_card_id;
    std::optional<double> effective_cost;
    std::optional<int> form_code;
    std::array<std::uint8_t, columns * rows / 8> bitmap;
};

struct Observation {
    explicit Observation(const Json& json);

    const Json& raw;  // Full PUBLIC observation, valid for the duration of decide().
    int owner;
    int tick;
    std::string phase;
    std::optional<int> elapsed_ms;
    std::optional<int> remaining_ms;
    std::optional<double> elixir_multiplier;
    std::vector<Player> players;
    std::vector<Tower> towers;
    std::vector<Entity> entities;
    std::vector<Event> events;  // This window's incremental events, in seq order.
    std::array<bool, hand_size> hand_slots{};
    std::array<std::optional<Placement>, hand_size> placements;
    std::vector<Id> ability_sources;
    std::optional<double> effective_elixir;
    std::optional<double> reserved_elixir;

    const Player& own_player() const;
    bool is_legal_cell(int slot, int column, int row) const;
    std::vector<Cell> legal_cells(int slot) const;
};

struct Wait {};
struct Play { int slot; Cell cell; };
struct ActivateAbility { Id source_entity; std::string ability_id; };
using Action = std::variant<Wait, Play, ActivateAbility>;

inline Action wait() { return Wait{}; }
inline Action play(int slot, int column, int row) { return Play{slot, {column, row}}; }
inline Action activate_ability(Id source_entity, std::string ability_id) {
    return ActivateAbility{source_entity, std::move(ability_id)};
}

}  // namespace cr

// The submitted source defines both callbacks.
void init(int seat);
cr::Action decide(const cr::Observation& observation);

#endif
