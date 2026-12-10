#include "cr_arena.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace cr {
namespace {

class Parser {
public:
    explicit Parser(std::string_view input) : input_(input) {}

    Json parse() {
        auto result = value(0);
        whitespace();
        if (!input_.empty()) {
            invalid();
        }
        return result;
    }

private:
    std::string_view input_;

    [[noreturn]] static void invalid() {
        throw std::invalid_argument("invalid JSON");
    }

    void whitespace() {
        while (!input_.empty() && std::string_view(" \t\r\n").find(input_.front()) != std::string_view::npos) {
            input_.remove_prefix(1);
        }
    }

    bool consume(char ch) {
        if (input_.empty() || input_.front() != ch) {
            return false;
        }
        input_.remove_prefix(1);
        return true;
    }

    char take() {
        if (input_.empty()) {
            invalid();
        }
        const char ch = input_.front();
        input_.remove_prefix(1);
        return ch;
    }

    void expect(char ch) {
        if (!consume(ch)) {
            invalid();
        }
    }

    void literal(std::string_view word) {
        if (!input_.starts_with(word)) {
            invalid();
        }
        input_.remove_prefix(word.size());
    }

    Json value(int depth) {
        whitespace();
        if (input_.empty() || depth > 64) {
            invalid();
        }
        switch (input_.front()) {
        case 'n': literal("null"); return Json{};
        case 't': literal("true"); return Json(true);
        case 'f': literal("false"); return Json(false);
        case '"': return Json(string());
        case '[': return Json(array(depth + 1));
        case '{': return Json(object(depth + 1));
        default: return number();
        }
    }

    Json::Array array(int depth) {
        expect('[');
        whitespace();
        Json::Array values;
        if (!consume(']')) {
            do {
                values.push_back(value(depth));
                whitespace();
            } while (consume(','));
            expect(']');
        }
        return values;
    }

    Json::Object object(int depth) {
        expect('{');
        whitespace();
        Json::Object values;
        if (!consume('}')) {
            do {
                whitespace();
                auto key = string();
                whitespace();
                expect(':');
                if (!values.emplace(std::move(key), value(depth)).second) {
                    invalid();
                }
                whitespace();
            } while (consume(','));
            expect('}');
        }
        return values;
    }

    static bool decimal(char ch) { return ch >= '0' && ch <= '9'; }

    void digits() {
        if (input_.empty() || !decimal(input_.front())) {
            invalid();
        }
        do {
            input_.remove_prefix(1);
        } while (!input_.empty() && decimal(input_.front()));
    }

    Json number() {
        const char* begin = input_.data();
        consume('-');
        if (!consume('0')) {
            digits();
        }
        bool floating = consume('.');
        if (floating) {
            digits();
        }
        if (consume('e') || consume('E')) {
            floating = true;
            if (!consume('+')) {
                consume('-');
            }
            digits();
        }

        const char* end = input_.data();
        if (floating) {
            double result;
            if (std::from_chars(begin, end, result).ec == std::errc{}) {
                return Json(result);
            }
        } else {
            Id result;
            if (std::from_chars(begin, end, result).ec == std::errc{}) {
                return Json(result);
            }
        }
        invalid();
    }

    unsigned hex4() {
        unsigned result = 0;
        constexpr std::string_view hex = "0123456789abcdefABCDEF";
        for (int index = 0; index < 4; ++index) {
            const auto digit = hex.find(take());
            if (digit == std::string_view::npos) {
                invalid();
            }
            result = (result << 4) | (digit < 16 ? digit : digit - 6);
        }
        return result;
    }

    void append_unicode(std::string& result) {
        unsigned code = hex4();
        if (code >= 0xd800 && code <= 0xdbff) {
            expect('\\');
            expect('u');
            const unsigned low = hex4();
            if (low < 0xdc00 || low > 0xdfff) {
                invalid();
            }
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        } else if (code >= 0xdc00 && code <= 0xdfff) {
            invalid();
        }

        if (code < 0x80) {
            result += static_cast<char>(code);
            return;
        }
        int shift = code < 0x800 ? 6 : code < 0x10000 ? 12 : 18;
        const unsigned prefix = shift == 6 ? 0xc0 : shift == 12 ? 0xe0 : 0xf0;
        result += static_cast<char>(prefix | (code >> shift));
        while (shift > 0) {
            shift -= 6;
            result += static_cast<char>(0x80 | ((code >> shift) & 0x3f));
        }
    }

    std::string string() {
        expect('"');
        std::string result;
        for (char ch = take(); ch != '"'; ch = take()) {
            if (static_cast<unsigned char>(ch) < 0x20) {
                invalid();
            }
            if (ch != '\\') {
                result += ch;
                continue;
            }
            switch (take()) {
            case '"': result += '"'; break;
            case '\\': result += '\\'; break;
            case '/': result += '/'; break;
            case 'b': result += '\b'; break;
            case 'f': result += '\f'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            case 'u': append_unicode(result); break;
            default: invalid();
            }
        }
        return result;
    }
};

template<class T>
T convert(const Json& json) {
    if constexpr (std::is_same_v<T, int>) {
        const auto value = json.as<Id>();
        if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
            throw std::invalid_argument("JSON integer out of range");
        }
        return static_cast<int>(value);
    } else if constexpr (std::is_same_v<T, double>) {
        return json.number();
    } else if constexpr (std::is_same_v<T, Point> || std::is_same_v<T, std::array<double, 2>>) {
        const auto& pair = json.as<Json::Array>();
        if (pair.size() != 2) {
            throw std::invalid_argument("invalid coordinate pair");
        }
        using Coordinate = typename T::value_type;
        return {convert<Coordinate>(pair[0]), convert<Coordinate>(pair[1])};
    } else {
        return json.as<T>();
    }
}

template<class T>
T field(const Json& object, std::string_view key) {
    return convert<T>(object.get(key));
}

template<class T>
std::optional<T> optional(const Json& object, std::string_view key) {
    const auto& value = object.get(key);
    if (value.is_null()) {
        return std::nullopt;
    }
    return convert<T>(value);
}

std::string description(const Json& object, std::string_view key) {
    return optional<std::string>(object, key).value_or("");
}

template<class Decode>
auto array(const Json& object, std::string_view key, Decode decode) {
    std::vector<decltype(decode(Json{}))> result;
    const auto& value = object.get(key);
    if (!value.is_null()) {
        const auto& entries = value.as<Json::Array>();
        result.reserve(entries.size());
        for (const auto& entry : entries) {
            result.push_back(decode(entry));
        }
    }
    return result;
}

Ability ability(const Json& value) {
    return {
        field<Id>(value, "source_entity"), field<std::string>(value, "ability_id"),
        optional<double>(value, "elixir_cost"), optional<bool>(value, "available"),
        optional<int>(value, "cooldown_ms"), optional<int>(value, "remaining_cooldown_ms"),
        optional<int>(value, "charges"), description(value, "phase"),
    };
}

Evolution evolution(const Json& value) {
    return {
        field<Id>(value, "card_id"), optional<int>(value, "deck_slot"), description(value, "phase"),
        optional<std::string>(value, "base_form_id"), optional<std::string>(value, "current_form_id"),
        optional<std::string>(value, "next_form_id"), optional<int>(value, "cycle_required"),
        optional<int>(value, "cycle_remaining"), optional<int>(value, "deployments_in_cycle"),
        optional<bool>(value, "ready"), optional<bool>(value, "active"),
    };
}

Player player(const Json& value) {
    return {
        field<int>(value, "owner"), field<int>(value, "crowns"), array(value, "tower_ids", convert<Id>),
        array(value, "hand", convert<Id>), array(value, "deck", convert<Id>), array(value, "cycle", convert<Id>),
        optional<Id>(value, "next_card"), optional<double>(value, "elixir_exact"),
        array(value, "ability_runtime_states", ability), array(value, "evolution_runtime_states", evolution),
    };
}

std::optional<Deployment> deployment(const Json& value) {
    if (value.is_null()) {
        return std::nullopt;
    }
    return Deployment{
        description(value, "phase"), optional<int>(value, "remaining_native_ms"),
        optional<int>(value, "remaining_wall_ms"), optional<int>(value, "observed_tick"),
        optional<bool>(value, "complete"),
    };
}

Entity entity(const Json& value) {
    return {
        field<Id>(value, "entity_id"), field<int>(value, "owner"), description(value, "name"),
        optional<Point>(value, "position"), optional<int>(value, "hitpoints"),
        optional<int>(value, "max_hitpoints"), optional<Id>(value, "native_data_global_id"),
        description(value, "entity_kind"), optional<int>(value, "shield"),
        deployment(value.get("deployment_runtime")), optional<Point>(value, "visible_aim"),
    };
}

Tower tower(const Json& value) {
    return {
        entity(value), optional<bool>(value, "active"), description(value, "tower_kind"),
        optional<Id>(value, "tower_troop_id"),
    };
}

Event event(const Json& value) {
    return {
        field<Id>(value, "seq"), field<int>(value, "tick"), optional<int>(value, "owner"),
        field<std::string>(value, "event_type"), optional<Id>(value, "card_id"),
        optional<Id>(value, "entity_id"), optional<Point>(value, "position"), value.get("data"),
    };
}

PendingAction pending_action(const Json& value) {
    const auto& action = value.get("action");
    return {
        field<int>(value, "requested_tick"), field<int>(value, "expected_execution_tick"),
        description(value, "status"), field<std::string>(action, "kind"), field<int>(action, "owner"),
        optional<int>(action, "hand_slot"), optional<Cell>(action, "target_grid"), optional<Id>(action, "card_id"),
        optional<Id>(action, "source_entity"), optional<std::string>(action, "ability_id"),
        optional<double>(action.get("metadata"), "effective_cost"), description(action, "target_kind"),
        optional<int>(action, "execute_offset_ticks"), optional<std::array<double, 2>>(action, "subcell_offset"),
    };
}

auto decode_bitmap(std::string_view encoded) {
    std::array<std::uint8_t, columns * rows / 8> bytes{};
    if (encoded.size() != bytes.size() / 3 * 4) {
        throw std::invalid_argument("invalid placement bitmap size");
    }
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned packed = 0;
    int bits = 0;
    std::size_t index = 0;
    for (char ch : encoded) {
        const auto digit = alphabet.find(ch);
        if (digit == std::string_view::npos) {
            throw std::invalid_argument("invalid placement bitmap");
        }
        packed = (packed << 6) | static_cast<unsigned>(digit);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes[index++] = static_cast<std::uint8_t>(packed >> bits);
        }
    }
    return bytes;
}

Placement placement(const Json& value) {
    return {
        optional<Id>(value, "visible_card_id"), optional<Id>(value, "effective_card_id"),
        optional<double>(value, "effective_cost"), optional<int>(value, "form_code"),
        decode_bitmap(value.get("bitmap").as<std::string>()),
    };
}

}  // namespace

Json Json::parse(std::string_view text) {
    return Parser(text).parse();
}

const Json& Json::get(std::string_view key) const {
    static const Json null;
    if (is_null()) {
        return null;
    }
    const auto& object = as<Object>();
    const auto item = object.find(key);
    return item == object.end() ? null : item->second;
}

double Json::number() const {
    if (const auto* integer = std::get_if<Id>(&value_)) {
        return static_cast<double>(*integer);
    }
    return as<double>();
}

Observation::Observation(const Json& json)
    : raw(json), owner(field<int>(json, "owner")), tick(field<int>(json, "tick")),
      phase(field<std::string>(json, "phase")), elapsed_ms(optional<int>(json.get("time"), "elapsed_ms")),
      remaining_ms(optional<int>(json.get("time"), "remaining_ms")),
      elixir_multiplier(optional<double>(json.get("time"), "elixir_multiplier")),
      players(array(json, "players", player)), towers(array(json, "towers", tower)),
      entities(array(json, "entities", entity)), events(array(json, "events", event)),
      pending_actions(array(json, "pending_actions", pending_action)) {
    const auto& mask = json.get("action_mask");
    const auto slots = array(mask, "hand_slots", convert<bool>);
    if (slots.size() != hand_size) {
        throw std::invalid_argument("invalid hand slot count");
    }
    std::copy(slots.begin(), slots.end(), hand_slots.begin());
    for (int slot = 0; slot < hand_size; ++slot) {
        const auto& entry = mask.get("placement_masks").get(std::to_string(slot));
        if (!entry.is_null()) {
            placements[slot] = placement(entry);
        }
    }
    ability_sources = array(mask, "ability_sources", convert<Id>);
    effective_elixir = optional<double>(mask.get("reasons"), "effective_elixir");
    reserved_elixir = optional<double>(mask.get("reasons"), "reserved_elixir");
}

const Player& Observation::own_player() const {
    const auto own = std::find_if(players.begin(), players.end(), [this](const Player& player) {
        return player.owner == owner;
    });
    if (own == players.end()) {
        throw std::invalid_argument("observation has no acting player");
    }
    return *own;
}

bool Observation::is_legal_cell(int slot, int column, int row) const {
    if (slot < 0 || slot >= hand_size || column < 0 || column >= columns || row < 0 || row >= rows
        || !hand_slots[slot] || !placements[slot]) {
        return false;
    }
    const int index = row * columns + column;
    return (placements[slot]->bitmap[index / 8] & (1u << (index % 8))) != 0;
}

std::vector<Cell> Observation::legal_cells(int slot) const {
    std::vector<Cell> cells;
    if (slot < 0 || slot >= hand_size || !hand_slots[slot] || !placements[slot]) {
        return cells;
    }
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            if (is_legal_cell(slot, column, row)) {
                cells.push_back({column, row});
            }
        }
    }
    return cells;
}

}  // namespace cr

namespace {

constexpr std::string_view protocol = "cr-benchmark.v1";

void write_string(std::ostream& out, std::string_view value) {
    constexpr std::string_view hex = "0123456789abcdef";
    out << '"';
    for (unsigned char ch : value) {
        if (ch < 0x20) {
            out << "\\u00" << hex[ch >> 4] << hex[ch & 15];
        } else {
            if (ch == '"' || ch == '\\') {
                out << '\\';
            }
            out << static_cast<char>(ch);
        }
    }
    out << '"';
}

void write_action(std::ostream& out, const cr::Action& action) {
    out << R"({"protocol":"cr-benchmark.v1","type":"action","action":)";
    if (const auto* card = std::get_if<cr::Play>(&action)) {
        out << R"({"kind":"play_card","hand_slot":)" << card->slot
            << R"(,"target_grid":[)" << card->cell[0] << ',' << card->cell[1] << "]}";
    } else if (const auto* ability = std::get_if<cr::ActivateAbility>(&action)) {
        out << R"({"kind":"activate_ability","source_entity":)" << ability->source_entity << R"(,"ability_id":)";
        write_string(out, ability->ability_id);
        out << '}';
    } else {
        out << R"({"kind":"wait"})";
    }
    out << '}' << std::endl;
}

void serve(std::istream& in, std::ostream& out) {
    std::string line;
    bool started = false;
    while (std::getline(in, line)) {
        const auto message = cr::Json::parse(line);
        if (message.get("protocol").as<std::string>() != protocol) {
            throw std::invalid_argument("unexpected protocol");
        }
        const auto& type = message.get("type").as<std::string>();
        if (!started) {
            const auto seat = message.get("seat").as<cr::Id>();
            if (type != "start" || (seat != 0 && seat != 1)) {
                throw std::invalid_argument("expected a start message with a valid seat");
            }
            init(static_cast<int>(seat));
            started = true;
            out << R"({"protocol":"cr-benchmark.v1","type":"ready"})" << std::endl;
        } else if (type == "end") {
            return;
        } else if (type == "observe") {
            const auto& observation = message.get("observation");
            if (observation.get("version").as<std::string>() != "observation.v1") {
                throw std::invalid_argument("unexpected observation version");
            }
            write_action(out, decide(cr::Observation(observation)));
        } else {
            throw std::invalid_argument("expected an observe or end message");
        }
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    try {
        serve(std::cin, std::cout);
    } catch (const std::exception& error) {
        std::cerr << "C++ BOT: " << error.what() << '\n';
        return 1;
    }
}
