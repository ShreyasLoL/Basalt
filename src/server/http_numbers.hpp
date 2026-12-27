#pragma once

#include <nlohmann/json.hpp>

#include <charconv>
#include <cstdint>
#include <string>
#include <system_error>

namespace basalt::server::detail {

inline bool json_unsigned_value(const nlohmann::json& value, std::uint64_t& output) {
    if (value.type() == nlohmann::json::value_t::number_unsigned) {
        output = value.get<std::uint64_t>();
        return true;
    }
    if (value.type() != nlohmann::json::value_t::number_integer) return false;
    const auto signed_value = value.get<std::int64_t>();
    if (signed_value < 0) return false;
    output = static_cast<std::uint64_t>(signed_value);
    return true;
}

inline bool json_unsigned_range(const nlohmann::json& value, const std::uint64_t minimum,
                                const std::uint64_t maximum, std::uint64_t& output) {
    return json_unsigned_value(value, output) && output >= minimum && output <= maximum;
}

inline bool sandbox_identifier_value(const nlohmann::json& value, std::uint64_t& output) {
    if (!value.is_string()) return json_unsigned_value(value, output);
    const auto& text = value.get_ref<const std::string&>();
    if (text.empty() || text.size() > 20 || (text.size() > 1 && text.front() == '0')) return false;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), output);
    return error == std::errc{} && end == text.data() + text.size();
}

inline bool json_signed_range(const nlohmann::json& value, const std::int64_t minimum,
                              const std::int64_t maximum, std::int64_t& output) {
    if (value.type() == nlohmann::json::value_t::number_integer) {
        output = value.get<std::int64_t>();
    } else if (value.type() == nlohmann::json::value_t::number_unsigned) {
        const auto unsigned_number = value.get<std::uint64_t>();
        if (maximum < 0 || unsigned_number > static_cast<std::uint64_t>(maximum)) return false;
        output = static_cast<std::int64_t>(unsigned_number);
    } else {
        return false;
    }
    return output >= minimum && output <= maximum;
}

// Preserve the numeric form when exact in JavaScript. Larger nonnegative
// Sandbox quantities use decimal strings to avoid rounding.
inline nlohmann::json sandbox_exact_integer(std::uint64_t value) {
    constexpr std::uint64_t max_exact = 9'007'199'254'740'991ULL;
    return value <= max_exact ? nlohmann::json(value) : nlohmann::json(std::to_string(value));
}

} // namespace basalt::server::detail
