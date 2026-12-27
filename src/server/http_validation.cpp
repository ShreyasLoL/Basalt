#include "http_validation.hpp"

#include "basalt/bench/workload_generator.hpp"
#include "basalt/core/types.hpp"
#include "basalt/server/request_guard.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <set>
#include <string>

namespace basalt::server::detail {
namespace {

using Json = nlohmann::json;
constexpr std::size_t maximum_json_depth = 16;

MutationBodyValidation invalid(const char* code, const char* message) {
    return {Json{}, code, message};
}

bool json_depth_within_limit(const std::string_view text) {
    std::size_t depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (const char ch : text) {
        if (in_string) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_string = false;
            continue;
        }
        if (ch == '"') in_string = true;
        else if (ch == '{' || ch == '[') {
            if (++depth > maximum_json_depth) return false;
        } else if ((ch == '}' || ch == ']') && depth > 0) {
            --depth;
        }
    }
    return true;
}

bool fields_valid(const Json& body, const std::span<const std::string_view> required,
                  const std::span<const std::string_view> allowed,
                  MutationBodyValidation& error) {
    for (const auto field : required) {
        if (!body.contains(field)) {
            error = invalid("INVALID_SCHEMA", "A required request field is missing");
            return false;
        }
    }
    for (auto field = body.begin(); field != body.end(); ++field) {
        if (std::find(allowed.begin(), allowed.end(), field.key()) == allowed.end()) {
            error = invalid("INVALID_SCHEMA", "Request contains an unexpected field");
            return false;
        }
    }
    return true;
}

bool unsigned_value(const Json& value, std::uint64_t& output) {
    if (value.type() == Json::value_t::number_unsigned) {
        output = value.get<std::uint64_t>();
        return true;
    }
    if (value.type() != Json::value_t::number_integer) return false;
    const auto signed_value = value.get<std::int64_t>();
    if (signed_value < 0) return false;
    output = static_cast<std::uint64_t>(signed_value);
    return true;
}

bool unsigned_range(const Json& value, const std::uint64_t minimum,
                    const std::uint64_t maximum, std::uint64_t& output) {
    return unsigned_value(value, output) && output >= minimum && output <= maximum;
}

bool sandbox_identifier(const Json& value, std::uint64_t& output) {
    if (!value.is_string()) return unsigned_value(value, output);
    const auto& text = value.get_ref<const std::string&>();
    if (text.empty() || text.size() > 20 || (text.size() > 1 && text.front() == '0')) return false;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), output);
    return error == std::errc{} && end == text.data() + text.size();
}

bool signed_range(const Json& value, const std::int64_t minimum,
                  const std::int64_t maximum, std::int64_t& output) {
    if (value.type() == Json::value_t::number_integer) {
        output = value.get<std::int64_t>();
    } else if (value.type() == Json::value_t::number_unsigned) {
        const auto unsigned_number = value.get<std::uint64_t>();
        if (unsigned_number > static_cast<std::uint64_t>(maximum)) return false;
        output = static_cast<std::int64_t>(unsigned_number);
    } else {
        return false;
    }
    return output >= minimum && output <= maximum;
}

bool equals_ascii_case_insensitive(const std::string_view value, const std::string_view expected) {
    if (value.size() != expected.size()) return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        const auto left = static_cast<unsigned char>(value[index]);
        const auto right = static_cast<unsigned char>(expected[index]);
        if (std::toupper(left) != right) return false;
    }
    return true;
}

std::string uppercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](const unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return value;
}

std::optional<MutationBodyValidation> validate_values(const Json& body,
                                                       const MutationBodySchema schema) {
    switch (schema) {
    case MutationBodySchema::Order:
    case MutationBodySchema::SandboxOrder: {
        if (schema == MutationBodySchema::SandboxOrder) {
            std::uint64_t participant = 0, id = 0;
            std::uint64_t instrument = 0;
            if (body.contains("instrument_id") && (!sandbox_identifier(body.at("instrument_id"), instrument) || instrument == 0))
                return invalid("INVALID_FIELD", "instrument_id must be positive");
            if (!sandbox_identifier(body.at("participant_id"), participant) || participant == 0 ||
                !sandbox_identifier(body.at("id"), id) || id == 0 || !body.contains("price") ||
                !body.at("type").is_string() || (body.at("type") != "LIMIT" && body.at("type") != "MARKET"))
                return invalid("INVALID_FIELD", "Sandbox requires participant_id, id and a LIMIT price or MARKET protection price");
        } else if (body.contains("id")) {
            std::uint64_t id = 0;
            if (!unsigned_value(body.at("id"), id))
                return invalid("INVALID_FIELD", "id must be an unsigned integer");
        }
        const auto& side = body.at("side");
        if (!side.is_string() || side.get_ref<const std::string&>().size() > 8 ||
            (!equals_ascii_case_insensitive(side.get_ref<const std::string&>(), "BUY") &&
             !equals_ascii_case_insensitive(side.get_ref<const std::string&>(), "SELL")))
            return invalid("INVALID_FIELD", "side must be BUY or SELL");
        const auto& type = body.at("type");
        if (!type.is_string() || type.get_ref<const std::string&>().size() > 8 ||
            (!equals_ascii_case_insensitive(type.get_ref<const std::string&>(), "LIMIT") &&
             !equals_ascii_case_insensitive(type.get_ref<const std::string&>(), "MARKET")))
            return invalid("INVALID_FIELD", "type must be LIMIT or MARKET");
        std::uint64_t quantity = 0;
        if (!unsigned_range(body.at("quantity"), 1, basalt::MAX_ORDER_QUANTITY, quantity))
            return invalid("INVALID_FIELD", "quantity must be an integer between 1 and 1000000000");
        if (equals_ascii_case_insensitive(type.get_ref<const std::string&>(), "LIMIT")) {
            if (!body.contains("price"))
                return invalid("INVALID_FIELD", "LIMIT orders require an integer price");
            std::int64_t price = 0;
            if (!signed_range(body.at("price"), 1, basalt::MAX_ORDER_PRICE, price))
                return invalid("INVALID_FIELD", "price must be an integer between 1 and 1000000000000");
        } else if (schema == MutationBodySchema::SandboxOrder) {
            std::int64_t price = 0;
            if (!signed_range(body.at("price"), 1, basalt::MAX_ORDER_PRICE, price))
                return invalid("INVALID_FIELD", "MARKET orders require a positive protection price");
        } else if (body.contains("price")) {
            std::int64_t price = 0;
            if (!signed_range(body.at("price"), 0, 0, price))
                return invalid("INVALID_FIELD", "MARKET order price, when present, must be zero");
        }
        break;
    }
    case MutationBodySchema::SandboxCancel: {
        std::uint64_t participant = 0;
        if (!sandbox_identifier(body.at("participant_id"), participant) || participant == 0)
            return invalid("INVALID_FIELD", "participant_id must be positive");
        break;
    }
    case MutationBodySchema::SandboxPlay: {
        std::uint64_t speed = 0;
        if (!unsigned_value(body.at("speed"), speed) || (speed != 1 && speed != 10 && speed != 100))
            return invalid("INVALID_FIELD", "speed must be 1, 10 or 100");
        break;
    }
    case MutationBodySchema::SandboxPause: break;
    case MutationBodySchema::SandboxImportCancel:
    case MutationBodySchema::SandboxHistoryChunk:
    case MutationBodySchema::SandboxImportChunk: {
        const auto& hash = body.at("sha256");
        if (!hash.is_string() || hash.get_ref<const std::string&>().size() != 64 ||
            !std::all_of(hash.get_ref<const std::string&>().begin(), hash.get_ref<const std::string&>().end(),
                [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return invalid("INVALID_FIELD", "sha256 must be a lowercase SHA-256 digest");
        if (schema == MutationBodySchema::SandboxImportChunk || schema == MutationBodySchema::SandboxHistoryChunk) {
            std::uint64_t total = 0, offset = 0;
            if (!unsigned_range(body.at("total"), 1, 4U * 1024U * 1024U, total) ||
                !unsigned_range(body.at("offset"), 0, total, offset))
                return invalid("INVALID_FIELD", "Invalid import size or offset");
            const auto& hex = body.at("hex");
            if (!hex.is_string()) return invalid("INVALID_FIELD", "Invalid import chunk");
            const auto& hex_text = hex.get_ref<const std::string&>();
            if (hex_text.empty() || hex_text.size() > 32768 || hex_text.size() % 2 != 0 ||
                !std::all_of(hex_text.begin(), hex_text.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                }))
                return invalid("INVALID_FIELD", "Invalid import chunk");
        }
        if (schema == MutationBodySchema::SandboxHistoryChunk) {
            if (const auto settings = validate_values(body, MutationBodySchema::SandboxResearch)) return settings;
        }
        break;
    }
    case MutationBodySchema::SandboxResearch: {
        if (body.contains("save") && !body.at("save").is_boolean())
            return invalid("INVALID_FIELD", "save must be a boolean");
        std::uint64_t fast = 1, slow = 2;
        if ((body.contains("fast_period") && !unsigned_range(body.at("fast_period"), 1, 999, fast)) ||
            (body.contains("slow_period") && !unsigned_range(body.at("slow_period"), 2, 1000, slow)) || fast >= slow)
            return invalid("INVALID_FIELD", "SMA periods must be integers with 1 <= fast < slow <= 1000");
        std::uint64_t quantity = 0;
        if (body.contains("order_quantity") && !unsigned_range(body.at("order_quantity"), 1, 100, quantity))
            return invalid("INVALID_FIELD", "order_quantity must be an integer between 1 and 100");
        std::uint64_t slippage = 0;
        if (body.contains("slippage_ticks") && !unsigned_range(body.at("slippage_ticks"), 0, 10, slippage))
            return invalid("INVALID_FIELD", "slippage_ticks must be an integer between 0 and 10");
        std::uint64_t fee = 0;
        if (body.contains("fee_basis_points") && !unsigned_range(body.at("fee_basis_points"), 0, 1000, fee))
            return invalid("INVALID_FIELD", "fee_basis_points must be an integer between 0 and 1000");
        std::uint64_t initial_cash = 0;
        if (body.contains("initial_cash_units") && !unsigned_range(body.at("initial_cash_units"), 1, 1'000'000, initial_cash))
            return invalid("INVALID_FIELD", "initial_cash_units must be an integer between 1 and 1000000");
        break;
    }
    case MutationBodySchema::SandboxStep:
        if (body.contains("expected_revision")) {
            std::uint64_t revision = 0;
            if (!unsigned_range(body.at("expected_revision"), 0, 899'000'000'000ULL, revision))
                return invalid("INVALID_FIELD", "expected_revision must be a supported nonnegative revision");
        }
        [[fallthrough]];
    case MutationBodySchema::Step:
        if (body.contains("count")) {
            std::uint64_t count = 0;
            if (!unsigned_range(body.at("count"), 1, 500, count))
                return invalid("INVALID_FIELD", "count must be an integer between 1 and 500");
        }
        break;
    case MutationBodySchema::Reset:
        if (body.contains("seed_demo") && !body.at("seed_demo").is_boolean())
            return invalid("INVALID_FIELD", "seed_demo must be a boolean");
        break;
    case MutationBodySchema::Benchmark:
        if (body.contains("profile")) {
            const auto& profile = body.at("profile");
            if (!profile.is_string() || profile.get_ref<const std::string&>().size() > 32)
                return invalid("INVALID_FIELD", "profile must name a supported workload");
            const auto normalized = uppercase(profile.get<std::string>());
            bench::WorkloadProfile parsed{};
            if (normalized != "ALL" && !bench::parse_profile(normalized, parsed))
                return invalid("INVALID_FIELD", "profile must be ALL or a supported workload");
        }
        if (body.contains("order_count")) {
            std::uint64_t count = 0;
            if (!unsigned_range(body.at("order_count"), 1,
                                MAX_HTTP_BENCHMARK_ORDER_COUNT, count))
                return invalid("INVALID_FIELD", "order_count must be an integer between 1 and 10000");
        }
        if (body.contains("compare_baseline") && !body.at("compare_baseline").is_boolean())
            return invalid("INVALID_FIELD", "compare_baseline must be a boolean");
        break;
    }
    return std::nullopt;
}

} // namespace

MutationBodyValidation parse_json_object(const std::string_view text) {
    // A raw NUL can terminate the JSON lexer before the end of the HTTP body.
    if (text.find('\0') != std::string_view::npos)
        return invalid("INVALID_JSON", "Request body must be valid JSON");
    Json body;
    {
        if (!json_depth_within_limit(text))
            return invalid("JSON_TOO_DEEP", "JSON request exceeds the maximum nesting depth");
        struct DuplicateKey {};
        std::array<std::set<std::string>, maximum_json_depth + 1> keys;
        try {
            const auto callback = [&](int depth, Json::parse_event_t event, Json& value) {
                if (depth < 0 || static_cast<std::size_t>(depth) > maximum_json_depth)
                    return false;
                if (event == Json::parse_event_t::object_start) {
                    keys[static_cast<std::size_t>(depth)].clear();
                } else if (event == Json::parse_event_t::key) {
                    if (depth < 1) return false;
                    if (!keys[static_cast<std::size_t>(depth - 1)].insert(value.get_ref<const std::string&>()).second)
                        throw DuplicateKey{};
                }
                return true;
            };
            body = Json::parse(text, callback);
        } catch (const DuplicateKey&) {
            return invalid("DUPLICATE_FIELD", "Request contains duplicate object fields");
        } catch (const Json::exception&) {
            return invalid("INVALID_JSON", "Request body must be valid JSON");
        }
        if (!body.is_object()) return invalid("INVALID_SCHEMA", "Request body must be a JSON object");
    }
    return {std::move(body), nullptr, nullptr};
}

MutationBodyValidation validate_mutation_object(const Json& body,
                                                const MutationBodySchema schema) {
    if (!body.is_object()) return invalid("INVALID_SCHEMA", "Request body must be a JSON object");

    static constexpr std::array<std::string_view, 0> no_fields{};
    static constexpr std::array<std::string_view, 3> order_required{"side", "type", "quantity"};
    static constexpr std::array<std::string_view, 5> order_allowed{"id", "side", "type", "price", "quantity"};
    static constexpr std::array<std::string_view, 6> sandbox_order{"participant_id", "id", "side", "type", "price", "quantity"};
    static constexpr std::array<std::string_view, 7> sandbox_order_allowed{"participant_id", "id", "side", "type", "price", "quantity", "instrument_id"};
    static constexpr std::array<std::string_view, 1> sandbox_cancel{"participant_id"};
    static constexpr std::array<std::string_view, 1> sandbox_play{"speed"};
    static constexpr std::array<std::string_view, 7> research_allowed{"fast_period", "slow_period", "order_quantity", "slippage_ticks", "fee_basis_points", "initial_cash_units", "save"};
    static constexpr std::array<std::string_view, 4> import_chunk{"sha256", "total", "offset", "hex"};
    static constexpr std::array<std::string_view, 10> history_chunk{"sha256", "total", "offset", "hex", "fast_period", "slow_period", "order_quantity", "slippage_ticks", "fee_basis_points", "initial_cash_units"};
    static constexpr std::array<std::string_view, 1> import_cancel{"sha256"};
    static constexpr std::array<std::string_view, 1> step_allowed{"count"};
    static constexpr std::array<std::string_view, 2> sandbox_step_allowed{"count", "expected_revision"};
    static constexpr std::array<std::string_view, 1> reset_allowed{"seed_demo"};
    static constexpr std::array<std::string_view, 3> benchmark_allowed{"profile", "order_count", "compare_baseline"};
    std::span<const std::string_view> required = no_fields;
    std::span<const std::string_view> allowed = no_fields;
    switch (schema) {
    case MutationBodySchema::Order:
        required = order_required;
        allowed = order_allowed;
        break;
    case MutationBodySchema::SandboxOrder:
        required = sandbox_order;
        allowed = sandbox_order_allowed;
        break;
    case MutationBodySchema::SandboxCancel:
        required = sandbox_cancel;
        allowed = sandbox_cancel;
        break;
    case MutationBodySchema::SandboxPlay:
        required = sandbox_play;
        allowed = sandbox_play;
        break;
    case MutationBodySchema::SandboxPause: break;
    case MutationBodySchema::SandboxResearch: allowed = research_allowed; break;
    case MutationBodySchema::SandboxImportChunk: required = import_chunk; allowed = import_chunk; break;
    case MutationBodySchema::SandboxHistoryChunk: required = import_chunk; allowed = history_chunk; break;
    case MutationBodySchema::SandboxImportCancel: required = import_cancel; allowed = import_cancel; break;
    case MutationBodySchema::SandboxStep: allowed = sandbox_step_allowed; break;
    case MutationBodySchema::Step:
        allowed = step_allowed;
        break;
    case MutationBodySchema::Reset:
        allowed = reset_allowed;
        break;
    case MutationBodySchema::Benchmark:
        allowed = benchmark_allowed;
        break;
    }

    MutationBodyValidation field_error{};
    if (!fields_valid(body, required, allowed, field_error)) return field_error;
    if (const auto value_error = validate_values(body, schema)) return *value_error;
    return {Json{}, nullptr, nullptr};
}

MutationBodyValidation validate_mutation_body(const std::string_view text,
                                               const MutationBodySchema schema) {
    const bool allow_empty = schema != MutationBodySchema::Order && schema != MutationBodySchema::SandboxOrder && schema != MutationBodySchema::SandboxCancel && schema != MutationBodySchema::SandboxPlay;
    Json body;
    if (text.empty() && allow_empty) body = Json::object();
    else {
        auto parsed = parse_json_object(text);
        if (!parsed) return parsed;
        body = std::move(parsed.body);
    }
    auto validated = validate_mutation_object(body, schema);
    if (!validated) return validated;
    return {std::move(body), nullptr, nullptr};
}

} // namespace basalt::server::detail
