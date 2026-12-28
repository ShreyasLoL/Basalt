#include "basalt/platform/quote_history.hpp"

#include <algorithm>

namespace basalt::platform {

void QuoteHistory::Series::append(const std::int64_t start, const common::MicroUnits price) {
    if (bars.empty() || bars.back().open_time_ns != start) {
        if (!bars.empty()) bars.back().finalized = true;
        if (bars.size() == capacity) {
            bars.pop_front();
            evicted = true;
        }
        bars.push_back({start, price, price, price, price, 1, false});
        return;
    }
    auto& current = bars.back();
    current.high_micro = std::max(current.high_micro, price);
    current.low_micro = std::min(current.low_micro, price);
    current.close_micro = price;
    ++current.quote_count;
}

void QuoteHistory::observe(const market_data::CanonicalMarketEvent& event) {
    if (event.instrument_id != instrument_ || event.kind != market_data::MarketEventKind::Quote ||
        event.source != common::DataSourceType::Synthetic || event.provider != "SYNTHETIC" ||
        !event.price_micro || *event.price_micro <= 0 || event.event_time_ns <= 0 ||
        event.event_time_ns < last_time_ns_ || !event.provider_sequence ||
        *event.provider_sequence <= last_sequence_) return;

    constexpr std::int64_t second = 1'000'000'000;
    constexpr std::int64_t minute = 60 * second;
    const auto time = event.event_time_ns;
    seconds_.append(time - time % second, *event.price_micro);
    minutes_.append(time - time % minute, *event.price_micro);
    last_sequence_ = *event.provider_sequence;
    last_time_ns_ = time;
}

QuoteWindow QuoteHistory::snapshot(const QuoteInterval interval, const std::size_t limit) const {
    const auto& series = interval == QuoteInterval::Second ? seconds_ : minutes_;
    const auto count = std::min(limit, series.bars.size());
    const auto first = series.bars.end() - static_cast<std::ptrdiff_t>(count);
    return {{first, series.bars.end()}, series.evicted, count < series.bars.size(), last_time_ns_};
}

} // namespace basalt::platform
