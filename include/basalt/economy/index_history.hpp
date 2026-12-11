#pragma once

#include "basalt/economy/company_observation.hpp"
#include <algorithm>

namespace basalt::economy {

struct IndexHistoryPoint {
    TimestampNs start_ns{};
    std::optional<std::uint64_t> value;
    std::string status;
    std::size_t priced_companies{};
};

struct IndexHistory {
    std::vector<IndexHistoryPoint> points;
    bool source_history_truncated{};
    bool earlier_points_omitted{};
};

// Reconstruct the index at each retained finalized minute containing a
// constituent execution. Carry forward only closes actually present in the
// retained history; a missing earlier close is never inferred from the future.
[[nodiscard]] inline IndexHistory observe_index_history(const RuntimeSnapshot& snapshot, const IndexGenesis& index) {
    constexpr TimestampNs minute = 60'000'000'000LL;
    constexpr std::size_t max_points = 100;
    struct Event { TimestampNs start; std::size_t company; Price close; };
    IndexHistory result;
    auto companies = observe_companies(snapshot);
    std::vector<Event> events;
    for (std::size_t i = 0; i < companies.size(); ++i) {
        auto& company = companies[i];
        company.last_trade_price.reset(); company.market_cap.reset(); company.market_cap_overflow = false; company.price_age.reset();
        if (std::find(index.company_ids.begin(), index.company_ids.end(), company.company.company_id) == index.company_ids.end()) continue;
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
            const auto price = static_cast<std::uint64_t>(events[end].close);
            company.last_trade_price = events[end].close;
            company.market_cap_overflow = price != 0 && company.outstanding_shares > std::numeric_limits<std::uint64_t>::max() / price;
            company.market_cap = company.market_cap_overflow ? std::nullopt : std::optional<std::uint64_t>{company.outstanding_shares * price};
            ++end;
        }
        if (++period > periods - std::min(periods, max_points)) {
            const auto observed = observe_indices({index}, companies).front();
            result.points.push_back({events[begin].start, observed.value, observed.status, observed.priced_companies});
        }
        begin = end;
    }
    return result;
}

} // namespace basalt::economy
