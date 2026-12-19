#pragma once

#include "basalt/core/multi_instrument_engine.hpp"
#include <cmath>
#include <optional>

namespace basalt::economy {

// Diagnostics only. Never feed floating-point estimates into world transitions.
struct Quality {
    std::optional<Price> spread;
    std::uint64_t bid_depth{}, ask_depth{}, volume{};
    std::optional<double> volatility_bps, sweep_cost, signed_move;
};

[[nodiscard]] inline Quality market_quality(const BookSnapshot& book,
                                            const std::vector<InstrumentTrade>& executions) {
    Quality q;
    for (const auto& level : book.bids) q.bid_depth += level.total_volume;
    for (const auto& level : book.asks) q.ask_depth += level.total_volume;
    if (!book.asks.empty() && !book.bids.empty()) q.spread = book.asks.front().price - book.bids.front().price;
    Price last = 0, first = 0;
    OrderId aggressor = 0;
    double mean = 0, m2 = 0, cost = 0, moves = 0;
    std::size_t n = 0;
    for (const auto& x : executions) {
        const auto& t = x.trade;
        const auto sign = t.aggressor_side == Side::Buy ? 1.0 : -1.0;
        if (!first || aggressor != t.aggressor_order_id) {
            first = t.price;
            aggressor = t.aggressor_order_id;
        }
        q.volume += t.quantity;
        cost += sign * static_cast<double>(t.price - first) * static_cast<double>(t.quantity);
        if (last) {
            const double change = 10000.0 * static_cast<double>(t.price - last) / static_cast<double>(last);
            const double delta = change - mean;
            mean += delta / static_cast<double>(++n);
            m2 += delta * (change - mean);
            moves += sign * static_cast<double>(t.price - last);
        }
        last = t.price;
    }
    if (n > 1) q.volatility_bps = std::sqrt(m2 / static_cast<double>(n - 1));
    if (n) q.signed_move = moves / static_cast<double>(n);
    if (q.volume) q.sweep_cost = cost / static_cast<double>(q.volume);
    return q;
}

} // namespace basalt::economy
