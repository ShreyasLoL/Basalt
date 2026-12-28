#pragma once

#include "basalt/market_data/types.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace basalt::platform {

enum class QuoteInterval { Second, Minute };

struct QuoteBar {
    std::int64_t open_time_ns{};
    common::MicroUnits open_micro{};
    common::MicroUnits high_micro{};
    common::MicroUnits low_micro{};
    common::MicroUnits close_micro{};
    std::uint64_t quote_count{};
    bool finalized{};

    bool operator==(const QuoteBar&) const = default;
};

struct QuoteWindow {
    std::vector<QuoteBar> bars;
    bool history_truncated{}; // At least one prior bucket was evicted.
    bool limited{};           // More buckets are still available in memory.
    std::int64_t as_of_ns{};

    bool operator==(const QuoteWindow&) const = default;
};

// One per subscribed instrument. PlatformRunner serializes reads and writes.
// Only a later event-time bucket closes a bar, never elapsed wall time.
class QuoteHistory {
public:
    static constexpr std::size_t capacity = 300;

    explicit QuoteHistory(common::InstrumentId instrument) : instrument_(instrument) {}
    void observe(const market_data::CanonicalMarketEvent& event);
    [[nodiscard]] QuoteWindow snapshot(QuoteInterval interval, std::size_t limit = capacity) const;

private:
    struct Series {
        std::deque<QuoteBar> bars;
        bool evicted{};
        void append(std::int64_t start, common::MicroUnits price);
    };
    common::InstrumentId instrument_;
    std::uint64_t last_sequence_{};
    std::int64_t last_time_ns_{};
    Series seconds_;
    Series minutes_;
};

} // namespace basalt::platform
