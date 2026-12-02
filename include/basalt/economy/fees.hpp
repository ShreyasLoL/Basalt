#pragma once
#include "basalt/common/types.hpp"
#include <cstdint>

namespace basalt::economy {
// Fee rounds upward per execution. Split the multiplication to avoid overflow.
[[nodiscard]] inline common::Result<std::int64_t> buyer_fee(std::int64_t notional, std::uint32_t basis_points) {
    if (notional < 0 || basis_points > 1000)
        return common::Result<std::int64_t>::failure({"FEE_INVALID", "Invalid fee input"});
    const auto whole = (notional / 10000) * static_cast<std::int64_t>(basis_points);
    const auto remainder = (notional % 10000) * static_cast<std::int64_t>(basis_points);
    return common::Result<std::int64_t>::success(whole + (remainder + 9999) / 10000);
}
// Reserving the rounded fee per unit covers any partition into partial fills.
[[nodiscard]] inline common::Result<std::int64_t> buyer_reservation_per_unit(std::int64_t price, std::uint32_t basis_points) {
    const auto fee = buyer_fee(price, basis_points);
    if (!fee) return common::Result<std::int64_t>::failure(fee.error());
    return common::checked_add(price, fee.value());
}
}
