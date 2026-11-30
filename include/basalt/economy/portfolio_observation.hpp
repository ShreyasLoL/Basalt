#pragma once

#include "basalt/economy/runtime.hpp"
#include <limits>
#include <optional>

namespace basalt::economy {

struct PortfolioObservation {
    std::uint64_t participant_id{};
    std::int64_t available_cash{};
    std::optional<std::uint64_t> asset_value;
    std::optional<std::uint64_t> total_value;
    std::vector<std::uint64_t> unpriced_instruments;
    bool overflow{};
};

// Marks owned units at each instrument's latest committed execution. Reserved
// units and cash are already part of ownership and are counted exactly once.
[[nodiscard]] inline std::vector<PortfolioObservation> observe_portfolios(const RuntimeSnapshot& snapshot) {
    std::map<std::uint64_t, Price> prices;
    if (!snapshot.trades.empty()) prices.emplace(snapshot.genesis.instrument_id, snapshot.trades.back().trade.price);
    for (const auto& [id, market] : snapshot.additional_markets)
        if (!market.trades.empty()) prices.emplace(id, market.trades.back().trade.price);
    std::vector<PortfolioObservation> result;
    result.reserve(snapshot.accounts.size());
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    for (const auto& [id, account] : snapshot.accounts) {
        PortfolioObservation item{id, account.available_cash(), {}, {}, {}, false};
        std::uint64_t total = 0;
        auto mark = [&](std::uint64_t instrument, std::uint64_t quantity) {
            if (quantity == 0) return;
            const auto price = prices.find(instrument);
            if (price == prices.end()) { item.unpriced_instruments.push_back(instrument); return; }
            const auto unit = static_cast<std::uint64_t>(price->second);
            if (unit != 0 && quantity > max / unit) { item.overflow = true; return; }
            const auto value = unit * quantity;
            if (value > max - total) { item.overflow = true; return; }
            total += value;
        };
        mark(snapshot.genesis.instrument_id, account.asset_quantity);
        for (const auto& [instrument, position] : account.additional_assets) mark(instrument, position.quantity);
        if (!item.overflow && item.unpriced_instruments.empty()) {
            item.asset_value = total;
            const auto cash = static_cast<std::uint64_t>(account.cash);
            if (cash > max - total) item.overflow = true;
            else item.total_value = total + cash;
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace basalt::economy
