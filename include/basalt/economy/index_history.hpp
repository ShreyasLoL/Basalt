#pragma once

#include "basalt/economy/company_observation.hpp"
#include <algorithm>

namespace basalt::economy {

struct AggregateHistoryPoint {
    TimestampNs start_ns{};
    std::optional<std::uint64_t> value;
    std::string status;
    std::size_t priced_companies{};
};

struct AggregateHistory {
    std::vector<AggregateHistoryPoint> points;
    bool source_history_truncated{};
    bool earlier_points_omitted{};
};

namespace detail {
// Reconstruct only from retained closes. A missing earlier close is never
// inferred from a later execution, including after source truncation.
template<class Select, class Observe>
[[nodiscard]] inline AggregateHistory observe_company_timeline(const RuntimeSnapshot& snapshot, Select select, Observe observe) {
    constexpr TimestampNs minute = 60'000'000'000LL;
    constexpr std::size_t max_points = 100;
    struct Event { TimestampNs start; std::size_t company; Price close; };
    AggregateHistory result;
    auto companies = observe_companies(snapshot);
    std::erase_if(companies, [&](const auto& company) { return !select(company.company); });
    std::vector<Event> events;
    for (std::size_t i = 0; i < companies.size(); ++i) {
        auto& company = companies[i];
        company.last_trade_price.reset(); company.market_cap.reset(); company.market_cap_overflow = false; company.price_age.reset();
        const std::vector<TradeBar>* bars = nullptr;
        if (company.company.instrument_id == snapshot.genesis.instrument_id) {
            bars = &snapshot.bars; result.source_history_truncated |= snapshot.bars_truncated;
        } else if (const auto market = snapshot.additional_markets.find(company.company.instrument_id); market != snapshot.additional_markets.end()) {
            bars = &market->second.bars; result.source_history_truncated |= market->second.bars_truncated;
        }
        if (bars) for (const auto& bar : *bars)
            if (bar.start_ns >= 0 && bar.start_ns / minute < snapshot.virtual_time_ns / minute)
                events.push_back({bar.start_ns, i, bar.close});
    }
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.start < b.start; });
    std::size_t periods = 0;
    for (std::size_t i = 0; i < events.size(); ++i) if (i == 0 || events[i].start != events[i-1].start) ++periods;
    result.earlier_points_omitted = periods > max_points;
    std::size_t period = 0;
    for (std::size_t begin = 0; begin < events.size();) {
        std::size_t end = begin;
        while (end < events.size() && events[end].start == events[begin].start) {
            auto& company = companies[events[end].company];
            company.last_trade_price = events[end].close;
            if (events[end].close <= 0) {
                company.market_cap_overflow = true;
                company.market_cap.reset();
            } else {
                const auto price = static_cast<std::uint64_t>(events[end].close);
                company.market_cap_overflow = company.outstanding_shares > std::numeric_limits<std::uint64_t>::max() / price;
                company.market_cap = company.market_cap_overflow ? std::nullopt : std::optional<std::uint64_t>{company.outstanding_shares * price};
            }
            ++end;
        }
        if (++period > periods - std::min(periods, max_points)) {
            auto observed = observe(companies);
            observed.start_ns = events[begin].start;
            result.points.push_back(std::move(observed));
        }
        begin = end;
    }
    return result;
}
} // namespace detail

[[nodiscard]] inline AggregateHistory observe_index_history(const RuntimeSnapshot& snapshot, const IndexGenesis& index) {
    return detail::observe_company_timeline(snapshot,
        [&](const auto& company) { return std::find(index.company_ids.begin(), index.company_ids.end(), company.company_id) != index.company_ids.end(); },
        [&](const auto& companies) {
            const auto item = observe_indices({index}, companies).front();
            return AggregateHistoryPoint{0, item.value, item.status, item.priced_companies};
        });
}

[[nodiscard]] inline AggregateHistory observe_sector_history(const RuntimeSnapshot& snapshot, const std::string& sector) {
    return detail::observe_company_timeline(snapshot,
        [&](const auto& company) { return company.sector == sector; },
        [](const auto& companies) {
            const auto item = observe_sectors(companies).front();
            return AggregateHistoryPoint{0, item.market_cap, item.market_cap ? "AVAILABLE" : (item.market_cap_overflow ? "OVERFLOW" : "MISSING_PRICES"), item.priced_companies};
        });
}

} // namespace basalt::economy
