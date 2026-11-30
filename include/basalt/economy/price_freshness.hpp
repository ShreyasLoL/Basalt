#pragma once
#include <cstdint>
#include <optional>

namespace basalt::economy {
// Latest execution marks remain usable, but are labelled stale after five virtual minutes.
inline constexpr std::uint64_t price_stale_after_ns = 300'000'000'000ULL;
[[nodiscard]] inline std::optional<std::uint64_t> price_age_ns(std::int64_t now, std::uint64_t execution_time) noexcept {
    if (now < 0 || execution_time > static_cast<std::uint64_t>(now)) return std::nullopt;
    return static_cast<std::uint64_t>(now) - execution_time;
}
}
