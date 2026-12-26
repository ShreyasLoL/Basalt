#pragma once

#include "basalt/chronos/simulation.hpp"
#include <nlohmann/json.hpp>
#include <functional>

namespace basalt::chronos::protocol {

using Json = nlohmann::json;
inline constexpr std::size_t input_limit = 2 * 1024 * 1024;
[[nodiscard]] Json decode(std::string_view bytes);
void fields(const Json& object, std::initializer_list<std::string_view> allowed);
[[nodiscard]] std::uint64_t number(const Json& value, std::uint64_t maximum = UINT64_MAX);
[[nodiscard]] Config configuration(const Json& object);
[[nodiscard]] Json event_record(const Agenda::Item&);
[[nodiscard]] Json view_record(const View&);
// Host limits only bound execution. They never supply virtual time or change a decision.
struct RunLimits {
    std::uint64_t events{2000000};
    std::function<void()> check{};
    std::function<Json(const Simulation&)> inspect{};
    std::uint64_t trace_skip{};
    // Invoked only after a new committed event, never during prefix verification.
    std::function<bool(const Simulation&, const Json&)> pause{};
    // Read-only sampling includes the initial state and verified prefix.
    std::function<void(const Simulation&)> sample{};
};
[[nodiscard]] Json run(const Json& request, const RunLimits& limits = {});

} // namespace basalt::chronos::protocol
