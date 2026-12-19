#include "basalt/chronos/time.hpp"
#include <gtest/gtest.h>
#include <type_traits>

namespace basalt::chronos {
static_assert(!std::is_convertible_v<Measurement, Delay>);
static_assert(!std::is_convertible_v<Instant, WallTime>);
static_assert(!std::is_convertible_v<EventId, FeedId>);
static_assert(!std::is_convertible_v<Revision, EventId>);

TEST(Chronos, ExactTimeDomainsAndBounds) {
    const auto end = parse_ns<VirtualClock>("9223372036854775807");
    EXPECT_EQ(display(end), "9223372036.854775807 s");
    EXPECT_EQ(advance(Instant(7), scale(legacy_step, 30)), Instant(30000000007LL));
    EXPECT_EQ(elapsed(Instant(8), Instant(9)), Delay(1));
    EXPECT_THROW((void)elapsed(end, Instant()), std::invalid_argument);
    EXPECT_THROW((void)advance(end, Delay(1)), std::overflow_error);
    EXPECT_THROW((void)scale(legacy_step, UINT64_MAX), std::overflow_error);
    EXPECT_THROW((void)Delay(-1), std::invalid_argument);
    for (auto bad : {"", "-0", "-1", "+2", "01", "1.5", "3us", "9223372036854775808"})
        EXPECT_THROW((void)parse_ns<VirtualInterval>(bad), std::invalid_argument);
}
} // namespace basalt::chronos
