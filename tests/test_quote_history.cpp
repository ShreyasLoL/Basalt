#include "basalt/platform/quote_history.hpp"

#include <gtest/gtest.h>

namespace {
using namespace basalt;
using platform::QuoteBar;
using platform::QuoteHistory;
using platform::QuoteInterval;

constexpr std::int64_t second = 1'000'000'000;

market_data::CanonicalMarketEvent quote(common::InstrumentId instrument, std::uint64_t sequence,
                                       std::int64_t seconds, common::MicroUnits price) {
    market_data::CanonicalMarketEvent event{};
    event.provider = "SYNTHETIC";
    event.source = common::DataSourceType::Synthetic;
    event.instrument_id = instrument;
    event.kind = market_data::MarketEventKind::Quote;
    event.provider_sequence = sequence;
    event.event_time_ns = seconds * second;
    event.price_micro = price;
    return event;
}

TEST(QuoteHistory, SeparatesInstrumentsClosesOnEventTimeAndOmitsEmptyMinutes) {
    QuoteHistory first(9001), other(9002);
    for (const auto& event : {
             quote(9001, 1, 1, 100), quote(9001, 2, 3, 110), quote(9002, 1, 4, 800),
             quote(9001, 3, 4, 80), quote(9001, 4, 59, 95), quote(9001, 4, 59, 95),
             quote(9001, 5, 60, 105), quote(9001, 6, 180, 120)}) {
        first.observe(event);
        other.observe(event);
    }
    const auto window = first.snapshot(QuoteInterval::Minute);
    EXPECT_EQ(window.bars, (std::vector<QuoteBar>{
        {0, 100, 110, 80, 95, 4, true},
        {60 * second, 105, 105, 105, 105, 1, true},
        {180 * second, 120, 120, 120, 120, 1, false}}));
    EXPECT_EQ(window.as_of_ns, 180 * second);
    EXPECT_EQ(first.snapshot(QuoteInterval::Second).bars.size(), 6U);
    EXPECT_EQ(other.snapshot(QuoteInterval::Minute).bars,
              (std::vector<QuoteBar>{{0, 800, 800, 800, 800, 1, false}}));
}
} // namespace
