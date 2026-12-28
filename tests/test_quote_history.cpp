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

TEST(QuoteHistory, DistinguishesEvictionFromALimitedReadAtTheRetentionBoundary) {
    QuoteHistory history(9001);
    for (std::uint64_t i = 1; i <= QuoteHistory::capacity; ++i)
        history.observe(quote(9001, i, static_cast<std::int64_t>(i) * 60, 100));
    const auto full = history.snapshot(QuoteInterval::Minute);
    ASSERT_EQ(full.bars.size(), QuoteHistory::capacity);
    EXPECT_EQ(full.bars.front().open_time_ns, 60 * second);
    EXPECT_FALSE(full.history_truncated);
    EXPECT_FALSE(full.limited);
    const auto tail = history.snapshot(QuoteInterval::Minute, 1);
    ASSERT_EQ(tail.bars.size(), 1U);
    EXPECT_EQ(tail.bars.front(), full.bars.back());
    EXPECT_TRUE(tail.limited);
    EXPECT_FALSE(tail.history_truncated);
    EXPECT_EQ(history.snapshot(QuoteInterval::Minute), full);

    history.observe(quote(9001, 301, 18'001, 110));
    EXPECT_TRUE(history.snapshot(QuoteInterval::Second).history_truncated);
    EXPECT_FALSE(history.snapshot(QuoteInterval::Minute).history_truncated);
    history.observe(quote(9001, 302, 18'060, 120));
    const auto rolled = history.snapshot(QuoteInterval::Minute);
    ASSERT_EQ(rolled.bars.size(), QuoteHistory::capacity);
    EXPECT_TRUE(rolled.history_truncated);
    EXPECT_FALSE(rolled.limited);
    EXPECT_EQ(rolled.bars.front().open_time_ns, 120 * second);
    EXPECT_EQ(rolled.bars.back().open_time_ns, 18'060 * second);
}

TEST(QuoteHistory, IgnoresForeignAndLateEventsWithoutPoisoningTheSequence) {
    QuoteHistory history(9001);
    history.observe(quote(9001, 1, 65, 110));
    const auto baseline = history.snapshot(QuoteInterval::Minute);
    auto invalid = quote(9001, 99, 180, 600);
    invalid.kind = market_data::MarketEventKind::Trade;
    history.observe(invalid);
    invalid.kind = market_data::MarketEventKind::Quote;
    invalid.provider = "OTHER";
    history.observe(invalid);
    invalid.provider = "SYNTHETIC";
    invalid.price_micro.reset();
    history.observe(invalid);
    history.observe(quote(9001, 2, 55, 80));
    history.observe(quote(9001, 1, 120, 90));
    EXPECT_EQ(history.snapshot(QuoteInterval::Minute), baseline);
    history.observe(quote(9001, 2, 65, 115));
    EXPECT_EQ(history.snapshot(QuoteInterval::Second).bars,
              (std::vector<QuoteBar>{{65 * second, 110, 115, 110, 115, 2, false}}));
}
} // namespace
