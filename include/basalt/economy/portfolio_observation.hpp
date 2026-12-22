#pragma once

#include "basalt/economy/runtime.hpp"
#include "basalt/economy/price_freshness.hpp"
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
    std::vector<std::uint64_t> stale_instruments;
    std::vector<std::uint64_t> unknown_age_instruments;
    std::optional<std::uint64_t> largest_position_instrument_id;
    std::optional<std::uint64_t> largest_position_value;
    // Empty sector denotes a held instrument without a company registration.
    std::map<std::string, std::uint64_t> sector_values;
};

// Marks owned units at each instrument's latest committed execution. Reserved
// units and cash are already part of ownership and are counted exactly once.
[[nodiscard]] inline std::vector<PortfolioObservation> observe_portfolios(const RuntimeSnapshot& snapshot) {
    std::map<std::uint64_t, Price> prices;
    std::map<std::uint64_t, std::string> sectors;
    for (const auto& company : snapshot.genesis.companies)
        sectors.emplace(company.instrument_id, company.sector);
    std::map<std::uint64_t, std::optional<std::uint64_t>> ages;
    if (!snapshot.trades.empty()) {
        prices.emplace(snapshot.genesis.instrument_id, snapshot.trades.back().trade.price);
        ages.emplace(snapshot.genesis.instrument_id, price_age_ns(snapshot.virtual_time_ns, snapshot.trades.back().trade.timestamp_ns));
    }
    for (const auto& [id, market] : snapshot.additional_markets)
        if (!market.trades.empty()) {
            prices.emplace(id, market.trades.back().trade.price);
            ages.emplace(id, price_age_ns(snapshot.virtual_time_ns, market.trades.back().trade.timestamp_ns));
        }
    std::vector<PortfolioObservation> result;
    result.reserve(snapshot.accounts.size());
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    for (const auto& [id, account] : snapshot.accounts) {
        PortfolioObservation item{id, account.available_cash(), {}, {}, {}, false, {}, {}, {}, {}, {}};
        std::uint64_t total = 0;
        std::optional<std::uint64_t> largest_instrument, largest_value;
        auto mark = [&](std::uint64_t instrument, std::uint64_t quantity) {
            if (quantity == 0) return;
            const auto price = prices.find(instrument);
            if (price == prices.end()) { item.unpriced_instruments.push_back(instrument); return; }
            const auto age = ages.at(instrument);
            if (!age) item.unknown_age_instruments.push_back(instrument);
            else if (*age > price_stale_after_ns) item.stale_instruments.push_back(instrument);
            if (price->second <= 0) { item.overflow = true; return; }
            const auto unit = static_cast<std::uint64_t>(price->second);
            if (quantity > max / unit) { item.overflow = true; return; }
            const auto value = unit * quantity;
            if (value > max - total) { item.overflow = true; return; }
            total += value;
            const auto sector = sectors.find(instrument);
            item.sector_values[sector == sectors.end() ? "" : sector->second] += value;
            if (!largest_value || value > *largest_value || (value == *largest_value && instrument < *largest_instrument)) {
                largest_instrument = instrument;
                largest_value = value;
            }
        };
        mark(snapshot.genesis.instrument_id, account.asset_quantity);
        for (const auto& [instrument, position] : account.additional_assets) mark(instrument, position.quantity);
        if (!item.overflow && item.unpriced_instruments.empty()) {
            item.asset_value = total;
            const auto cash = static_cast<std::uint64_t>(account.cash);
            if (cash > max - total) item.overflow = true;
            else {
                item.total_value = total + cash;
                item.largest_position_instrument_id = largest_instrument;
                item.largest_position_value = largest_value;
            }
        }
        if (!item.total_value) item.sector_values.clear();
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace basalt::economy
