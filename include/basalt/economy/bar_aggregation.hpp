#pragma once

#include "basalt/economy/exchange_world.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

namespace basalt::economy {

struct ObservedBar {
    TradeBar bar;
    bool finalized{};
    // Earlier retained-out minutes may belong to this interval.
    bool partial_history{};
};

// Source bars are the exchange's chronological, distinct one-minute traded bars.
// Empty minutes are omitted. An overflow makes the requested aggregation unavailable.
inline std::optional<std::vector<ObservedBar>> aggregate_bars(
    const std::vector<TradeBar>& source, std::uint64_t interval_ns,
    std::uint64_t now_ns, bool history_truncated) {
    if (interval_ns == 0) return std::nullopt;
    std::vector<ObservedBar> result;
    result.reserve(source.size());
    for (const auto& bar : source) {
        const auto start = (bar.start_ns / interval_ns) * interval_ns;
        if (result.empty() || result.back().bar.start_ns != start) {
            auto aggregated = bar;
            aggregated.start_ns = start;
            result.push_back({aggregated, start / interval_ns < now_ns / interval_ns,
                              result.empty() && history_truncated && bar.start_ns != start});
            continue;
        }
        auto& aggregated = result.back().bar;
        if (bar.volume > std::numeric_limits<Quantity>::max() - aggregated.volume ||
            bar.trade_count > std::numeric_limits<std::uint64_t>::max() - aggregated.trade_count)
            return std::nullopt;
        aggregated.high = std::max(aggregated.high, bar.high);
        aggregated.low = std::min(aggregated.low, bar.low);
        aggregated.close = bar.close;
        aggregated.volume += bar.volume;
        aggregated.trade_count += bar.trade_count;
    }
    return result;
}

} // namespace basalt::economy
