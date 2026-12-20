#pragma once

#include "basalt/common/spsc_ring_buffer.hpp"
#include "basalt/market_data/types.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

namespace basalt::market_data {

struct EventBusStats {
    std::size_t durable_depth{};
    std::size_t durable_capacity{};
    std::size_t quote_depth{};
    std::size_t quote_capacity{};
    std::uint64_t quote_replacements{};
    std::uint64_t quote_overflows{};
    std::uint64_t durable_timeouts{};
};

class BoundedMarketEventBus {
public:
    // Durable publication is a single-producer/single-consumer lane. The quote lane
    // remains mutex protected and coalesces by instrument.
    BoundedMarketEventBus(std::size_t durable_capacity, std::size_t quote_capacity);
    BoundedMarketEventBus(const BoundedMarketEventBus&) = delete;
    BoundedMarketEventBus& operator=(const BoundedMarketEventBus&) = delete;

    [[nodiscard]] bool publish_durable(
        CanonicalMarketEvent event, std::chrono::milliseconds maximum_wait);
    [[nodiscard]] std::optional<CanonicalMarketEvent> pop_durable(
        std::chrono::milliseconds maximum_wait);
    // Wait only for the first event, then drain available events in FIFO order.
    // Returns the initialized prefix length. An empty span consumes nothing.
    [[nodiscard]] std::size_t pop_durable_batch(
        std::span<CanonicalMarketEvent> output, std::chrono::milliseconds maximum_wait);
    [[nodiscard]] bool publish_quote(CanonicalMarketEvent event);
    [[nodiscard]] std::vector<CanonicalMarketEvent> drain_quotes();
    void close() noexcept;
    [[nodiscard]] EventBusStats stats() const;

private:
    [[nodiscard]] std::optional<CanonicalMarketEvent> pop_first(
        std::chrono::milliseconds maximum_wait);
    void notify_space();
    const std::size_t durable_capacity_;
    const std::size_t quote_capacity_;
    mutable std::mutex mutex_{};
    std::condition_variable not_empty_{};
    std::condition_variable not_full_{};
    common::SpscRingBuffer<CanonicalMarketEvent> durable_;
    std::deque<common::InstrumentId> quote_order_{};
    std::unordered_map<common::InstrumentId, CanonicalMarketEvent> latest_quotes_{};
    bool closed_{};
    std::size_t publishers_in_flight_{};
    std::thread::id durable_producer_thread_{};
    std::thread::id durable_consumer_thread_{};
    std::uint64_t quote_replacements_{};
    std::uint64_t quote_overflows_{};
    std::uint64_t durable_timeouts_{};
};

} // namespace basalt::market_data
