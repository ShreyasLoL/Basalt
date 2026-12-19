#pragma once

#include "basalt/chronos/simulation.hpp"
#include <nlohmann/json.hpp>

namespace basalt::chronos::protocol {

using Json = nlohmann::json;
inline constexpr std::size_t input_limit = 2 * 1024 * 1024;
[[nodiscard]] Json decode(std::string_view bytes);
void fields(const Json& object, std::initializer_list<std::string_view> allowed);
[[nodiscard]] std::uint64_t number(const Json& value, std::uint64_t maximum = UINT64_MAX);
[[nodiscard]] Config configuration(const Json& object);
[[nodiscard]] Json event_record(const Agenda::Item&);
[[nodiscard]] Json view_record(const View&);
[[nodiscard]] Json run(const Json& request);

} // namespace basalt::chronos::protocol
