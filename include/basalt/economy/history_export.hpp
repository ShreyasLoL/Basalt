#pragma once

#include "basalt/economy/runtime.hpp"
#include <limits>

namespace basalt::economy {
struct HistoryExport {
    std::string csv;
    bool history_truncated{};
    std::size_t bar_count{};
};

// Prices in the shared research pipeline use PRICE_SCALE units per currency unit.
[[nodiscard]] inline common::Result<std::int64_t> research_price(Price price, std::uint32_t decimals) {
    static_assert(common::PRICE_SCALE == 10'000, "Update currency conversion if the research price scale changes");
    if (price <= 0 || decimals > 9) return common::Result<std::int64_t>::failure({"HISTORY_PRICE", "Invalid price or currency precision"});
    std::int64_t factor = 1;
    for (unsigned i = 0; i < (decimals < 4 ? 4 - decimals : decimals - 4); ++i) factor *= 10;
    if (decimals <= 4) return common::checked_multiply(price, factor);
    if (price % factor != 0) return common::Result<std::int64_t>::failure({"HISTORY_PRECISION", "Price cannot be represented exactly at the research price scale"});
    return common::Result<std::int64_t>::success(price / factor);
}

// Exports finalized execution bars in the HistoryStore integer OHLCV schema.
// Timestamps are virtual and must never be identified as external market time.
[[nodiscard]] inline common::Result<HistoryExport> export_history(const RuntimeSnapshot& snapshot, std::uint64_t instrument) {
    using Result = common::Result<HistoryExport>;
    const std::vector<TradeBar>* bars = nullptr;
    bool truncated = false;
    if (instrument == snapshot.genesis.instrument_id) { bars = &snapshot.bars; truncated = snapshot.bars_truncated; }
    else {
        const auto found = snapshot.additional_markets.find(instrument);
        if (found == snapshot.additional_markets.end()) return Result::failure({"INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"});
        bars = &found->second.bars; truncated = found->second.bars_truncated;
    }
    if (snapshot.virtual_time_ns < 0 || snapshot.genesis.currency_decimals > 9)
        return Result::failure({"HISTORY_INVALID", "Sandbox time or currency precision is invalid"});
    HistoryExport result{"open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n", truncated, 0};
    constexpr std::uint64_t interval = 60'000'000'000ULL;
    const auto current_bucket = static_cast<std::uint64_t>(snapshot.virtual_time_ns) / interval;
    for (const auto& bar : *bars) {
        if (bar.start_ns / interval >= current_bucket) continue;
        if (bar.start_ns > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() - 2))
            return Result::failure({"HISTORY_TIME", "Virtual timestamp exceeds the research range"});
        const auto open = research_price(bar.open, snapshot.genesis.currency_decimals), high = research_price(bar.high, snapshot.genesis.currency_decimals),
            low = research_price(bar.low, snapshot.genesis.currency_decimals), close = research_price(bar.close, snapshot.genesis.currency_decimals);
        if (!open || !high || !low || !close) return Result::failure({"HISTORY_PRECISION", "Execution price cannot be represented exactly at the research price scale"});
        result.csv += std::to_string(bar.start_ns + 2) + "," + std::to_string(open.value()) + "," + std::to_string(high.value()) + "," +
            std::to_string(low.value()) + "," + std::to_string(close.value()) + "," + std::to_string(bar.volume) + "\n";
        ++result.bar_count;
    }
    if (result.bar_count == 0) return Result::failure({"HISTORY_EMPTY", "No finalized Sandbox candles are available"});
    return Result::success(std::move(result));
}
}
