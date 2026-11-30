#pragma once

#include "basalt/economy/runtime.hpp"
#include "basalt/economy/price_freshness.hpp"
#include <limits>
#include <optional>
#include <numeric>

namespace basalt::economy {

struct CompanyObservation {
    CompanyGenesis company;
    std::uint64_t outstanding_shares{};
    Price fundamental_reference{};
    std::optional<Price> last_trade_price;
    std::optional<std::uint64_t> market_cap;
    bool market_cap_overflow{};
    std::optional<std::uint64_t> price_age;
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
        CompanyObservation item{company, shares, tick * static_cast<Price>(company.fundamental_ticks), {}, {}, false, {}};
        if (trades && !trades->empty()) {
            item.last_trade_price = trades->back().trade.price;
            item.price_age = price_age_ns(snapshot.virtual_time_ns, trades->back().trade.timestamp_ns);
            const auto price = static_cast<std::uint64_t>(*item.last_trade_price);
            if (price != 0 && shares > std::numeric_limits<std::uint64_t>::max() / price)
                item.market_cap_overflow = true;
            else item.market_cap = shares * price;
        }
        result.push_back(std::move(item));
    }
    return result;
}

struct SectorObservation {
    std::string sector;
    std::size_t company_count{};
    std::size_t priced_companies{};
    std::optional<std::uint64_t> market_cap;
    bool market_cap_overflow{};
    std::size_t stale_companies{};
    std::size_t unknown_age_companies{};
};

// Market capitalization is the sum of all constituent capitalizations. A sector
// is unavailable until every constituent has traded; partial totals are not shown.
[[nodiscard]] inline std::vector<SectorObservation> observe_sectors(const std::vector<CompanyObservation>& companies) {
    std::map<std::string, SectorObservation> sectors;
    for (const auto& company : companies) {
        auto [it, inserted] = sectors.try_emplace(company.company.sector);
        auto& sector = it->second;
        if (inserted) { sector.sector = company.company.sector; sector.market_cap = 0; }
        ++sector.company_count;
        if (company.last_trade_price) {
            ++sector.priced_companies;
            if (!company.price_age) ++sector.unknown_age_companies;
            else if (*company.price_age > price_stale_after_ns) ++sector.stale_companies;
        }
        if (company.market_cap_overflow) sector.market_cap_overflow = true;
        if (!company.market_cap) sector.market_cap.reset();
        else if (sector.market_cap) {
            if (*company.market_cap > std::numeric_limits<std::uint64_t>::max() - *sector.market_cap) {
                sector.market_cap.reset(); sector.market_cap_overflow = true;
            } else *sector.market_cap += *company.market_cap;
        }
    }
    std::vector<SectorObservation> result;
    result.reserve(sectors.size());
    for (auto& [name, sector] : sectors) result.push_back(std::move(sector));
    return result;
}

struct IndexObservation {
    IndexGenesis index;
    std::size_t priced_companies{};
    std::optional<std::uint64_t> value;
    std::string status{"MISSING_PRICES"};
    std::size_t stale_companies{};
    std::size_t unknown_age_companies{};
};

// Fixed constituents and share counts: sum(last trade * issued shares), divided by
// sum(genesis fundamental reference * issued shares), times the configured base.
// All constituents must have traded. Integer division rounds down; no rebalancing.
[[nodiscard]] inline std::vector<IndexObservation> observe_indices(
    const std::vector<IndexGenesis>& definitions, const std::vector<CompanyObservation>& companies) {
    std::map<std::uint64_t, const CompanyObservation*> by_id;
    for (const auto& company : companies) by_id.emplace(company.company.company_id, &company);
    std::vector<IndexObservation> result;
    result.reserve(definitions.size());
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    for (const auto& definition : definitions) {
        IndexObservation item{definition, 0, {}, "MISSING_PRICES", 0, 0};
        std::uint64_t current = 0, reference = 0;
        bool overflow = false, missing = false, invalid = false;
        for (const auto id : definition.company_ids) {
            const auto found = by_id.find(id);
            if (found == by_id.end()) { invalid = true; continue; }
            const auto& company = *found->second;
            const auto price = static_cast<std::uint64_t>(company.fundamental_reference);
            if (price == 0 || company.outstanding_shares > max / price) { overflow = true; continue; }
            const auto base_cap = company.outstanding_shares * price;
            if (base_cap > max - reference) overflow = true; else reference += base_cap;
            if (company.last_trade_price) {
                ++item.priced_companies;
                if (!company.price_age) ++item.unknown_age_companies;
                else if (*company.price_age > price_stale_after_ns) ++item.stale_companies;
            }
            if (company.market_cap_overflow) overflow = true;
            if (!company.market_cap) missing = true;
            else if (*company.market_cap > max - current) overflow = true;
            else current += *company.market_cap;
        }
        if (invalid || reference == 0) item.status = overflow ? "OVERFLOW" : "INVALID_BASE";
        else if (overflow) item.status = "OVERFLOW";
        else if (missing) item.status = "MISSING_PRICES";
        else {
            auto numerator = current, denominator = reference, scale = definition.base_value;
            const auto first = std::gcd(numerator, denominator); numerator /= first; denominator /= first;
            const auto second = std::gcd(scale, denominator); scale /= second; denominator /= second;
            if (scale != 0 && numerator > max / scale) item.status = "OVERFLOW";
            else { item.value = numerator * scale / denominator; item.status = "AVAILABLE"; }
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace basalt::economy
