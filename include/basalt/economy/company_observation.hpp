#pragma once

#include "basalt/economy/runtime.hpp"
#include <limits>
#include <optional>

namespace basalt::economy {

struct CompanyObservation {
    CompanyGenesis company;
    std::uint64_t outstanding_shares{};
    Price fundamental_reference{};
    std::optional<Price> last_trade_price;
    std::optional<std::uint64_t> market_cap;
    bool market_cap_overflow{};
};

// Prices are sourced only from actual committed executions. No quote or
// fundamental reference substitutes for an unavailable trade price.
[[nodiscard]] inline std::vector<CompanyObservation> observe_companies(const RuntimeSnapshot& snapshot) {
    std::vector<CompanyObservation> result;
    result.reserve(snapshot.genesis.companies.size());
    for (const auto& company : snapshot.genesis.companies) {
        Price tick = snapshot.genesis.tick_size;
        std::uint64_t shares = snapshot.genesis.issued_assets;
        const std::vector<InstrumentTrade>* trades = &snapshot.trades;
        if (company.instrument_id != snapshot.genesis.instrument_id) {
            for (const auto& instrument : snapshot.genesis.additional_instruments) {
                if (instrument.instrument_id == company.instrument_id) {
                    tick = instrument.tick_size;
                    shares = instrument.issued_assets;
                    break;
                }
            }
            const auto market = snapshot.additional_markets.find(company.instrument_id);
            trades = market == snapshot.additional_markets.end() ? nullptr : &market->second.trades;
        }
        CompanyObservation item{company, shares, tick * static_cast<Price>(company.fundamental_ticks), {}, {}, false};
        if (trades && !trades->empty()) {
            item.last_trade_price = trades->back().trade.price;
            const auto price = static_cast<std::uint64_t>(*item.last_trade_price);
            if (price != 0 && shares > std::numeric_limits<std::uint64_t>::max() / price)
                item.market_cap_overflow = true;
            else item.market_cap = shares * price;
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace basalt::economy
