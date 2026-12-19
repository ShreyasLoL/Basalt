#pragma once

#include <charconv>
#include <chrono>
#include <compare>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace basalt::chronos {

// Legacy images store signed ns, so do not extend the range at the exchange boundary.
template<class Domain>
class Nanoseconds {
    std::int64_t ns_{};
public:
    constexpr Nanoseconds() = default;
    explicit constexpr Nanoseconds(std::int64_t ns) : ns_(ns) {
        if (ns < 0) throw std::invalid_argument("negative virtual time or delay");
    }
    [[nodiscard]] constexpr std::int64_t count() const noexcept { return ns_; }
    auto operator<=>(const Nanoseconds&) const = default;
};

using Instant = Nanoseconds<struct VirtualClock>;
using Delay = Nanoseconds<struct VirtualInterval>;
using WallTime = std::chrono::system_clock::time_point;
using Measurement = std::chrono::steady_clock::duration;

template<class Domain>
struct Counter {
    std::uint64_t value{};
    auto operator<=>(const Counter&) const = default;
};
using EventId = Counter<struct ScheduleSequence>;
using FeedId = Counter<struct PublicSequence>;
using Revision = Counter<struct CommitSequence>;

[[nodiscard]] constexpr Instant advance(Instant t, Delay d) {
    if (d.count() > std::numeric_limits<std::int64_t>::max() - t.count())
        throw std::overflow_error("virtual timestamp overflow");
    return Instant(t.count() + d.count());
}
[[nodiscard]] constexpr Delay elapsed(Instant from, Instant until) {
    if (until < from) throw std::invalid_argument("virtual time moved backwards");
    return Delay(until.count() - from.count());
}
[[nodiscard]] constexpr Delay scale(Delay unit, std::uint64_t count) {
    const auto n = static_cast<std::uint64_t>(unit.count());
    if (n && count > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) / n)
        throw std::overflow_error("virtual duration overflow");
    return Delay(static_cast<std::int64_t>(n * count));
}
inline constexpr Delay legacy_step{1'000'000'000};

template<class Domain>
[[nodiscard]] Nanoseconds<Domain> parse_ns(std::string_view text) {
    std::int64_t n{};
    const auto [end, ec] = std::from_chars(text.data(), text.data()+text.size(), n);
    if (ec != std::errc{} || end != text.data()+text.size() || text.front() == '-' ||
        (text.size() > 1 && text.front() == '0'))
        throw std::invalid_argument("expected canonical decimal nanoseconds");
    return Nanoseconds<Domain>(n);
}
[[nodiscard]] inline std::string display(Instant t) {
    const auto digits = std::to_string(legacy_step.count() + t.count() % legacy_step.count());
    return std::to_string(t.count() / legacy_step.count()) + "." + digits.substr(1) + " s";
}

} // namespace basalt::chronos
