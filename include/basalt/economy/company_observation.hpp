#pragma once

#include "basalt/economy/runtime.hpp"
#include "basalt/economy/price_freshness.hpp"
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
    std::optional<std::uint64_t> price_age;
    std::optional<Price> previous_trade_price;
    std::optional<Price> last_trade_change;
};

struct MarketBreadth {
    std::size_t rising{}, falling{}, unchanged{}, unavailable{}, stale{}, unknown_age{};
};

// Compare each company's last two committed executions, not quotes or session returns.
[[nodiscard]] inline MarketBreadth observe_market_breadth(const RuntimeSnapshot& snapshot) {
    MarketBreadth result;
    for (const auto& company : snapshot.genesis.companies) {
        const std::vector<InstrumentTrade>* trades = &snapshot.trades;
        if (company.instrument_id != snapshot.genesis.instrument_id) {
            const auto market = snapshot.additional_markets.find(company.instrument_id);
            trades = market == snapshot.additional_markets.end() ? nullptr : &market->second.trades;
        }
        if (!trades || trades->size() < 2) { ++result.unavailable; continue; }
        const auto& latest = trades->back().trade;
        const auto previous = (*trades)[trades->size() - 2].trade.price;
        if (latest.price > previous) ++result.rising;
        else if (latest.price < previous) ++result.falling;
        else ++result.unchanged;
        const auto age = price_age_ns(snapshot.virtual_time_ns, latest.timestamp_ns);
        if (!age) ++result.unknown_age;
        else if (*age > price_stale_after_ns) ++result.stale;
    }
    return result;
}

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
        CompanyObservation item{company, shares, tick * static_cast<Price>(company.fundamental_ticks), {}, {}, false, {}, {}, {}};
        if (trades && !trades->empty()) {
            item.last_trade_price = trades->back().trade.price;
            if (trades->size() >= 2) {
                item.previous_trade_price = (*trades)[trades->size() - 2].trade.price;
                item.last_trade_change = *item.last_trade_price - *item.previous_trade_price;
            }
            item.price_age = price_age_ns(snapshot.virtual_time_ns, trades->back().trade.timestamp_ns);
            if (*item.last_trade_price <= 0) item.market_cap_overflow = true;
            else {
                const auto price = static_cast<std::uint64_t>(*item.last_trade_price);
                if (shares > std::numeric_limits<std::uint64_t>::max() / price)
                    item.market_cap_overflow = true;
                else item.market_cap = shares * price;
            }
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

namespace detail {
// Exact floor(a*b/divisor), using a two-word product and long division. The
// intermediate product may exceed 64 bits even when the quotient does not.
[[nodiscard]] inline std::optional<std::uint64_t> multiply_divide_floor(
    const std::uint64_t a, const std::uint64_t b, const std::uint64_t divisor) noexcept {
    if (divisor == 0) return std::nullopt;
    if (a == 0 || b == 0) return std::uint64_t{0};
    if (a <= std::numeric_limits<std::uint64_t>::max() / b) return a * b / divisor;
    constexpr std::uint64_t mask = 0xffffffffULL;
    const auto a0 = a & mask, a1 = a >> 32, b0 = b & mask, b1 = b >> 32;
    const auto p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const auto middle = (p00 >> 32) + (p01 & mask) + (p10 & mask);
    const auto low = (middle << 32) | (p00 & mask);
    const auto high = p11 + (p01 >> 32) + (p10 >> 32) + (middle >> 32);
    if (high >= divisor) return std::nullopt;
    std::uint64_t remainder = high, quotient = 0;
    for (int bit = 63; bit >= 0; --bit) {
        const bool carry = (remainder >> 63) != 0;
        remainder = (remainder << 1) | ((low >> bit) & 1U);
        if (carry || remainder >= divisor) {
            remainder -= divisor;
            quotient |= std::uint64_t{1} << bit;
        }
    }
    return quotient;
}
} // namespace detail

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
            item.value = detail::multiply_divide_floor(current, definition.base_value, reference);
            item.status = item.value ? "AVAILABLE" : "OVERFLOW";
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace basalt::economy
