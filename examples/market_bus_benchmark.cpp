#include "basalt/market_data/event_bus.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <latch>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Ns = std::int64_t;
using Sequence = std::uint64_t;
constexpr std::size_t count = 65536;

Ns now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now().time_since_epoch()).count();
}

struct Profile {
    const char* name;
    std::size_t burst;
    std::chrono::milliseconds budget;
    bool slow;
};

void run(const Profile& profile, std::size_t capacity) {
    using namespace basalt::market_data;
    BoundedMarketEventBus bus(capacity, 1);
    std::vector<Sequence> sent, received;
    std::vector<Ns> latency, publish;
    sent.reserve(count);
    received.reserve(count);
    latency.reserve(count);
    publish.reserve(count);
    struct Sample { Ns at; std::size_t depth; };
    std::vector<Sample> samples;
    samples.reserve(count / 32);
    std::latch ready(1);
    std::jthread consumer([&] {
        ready.count_down();
        while (auto event = bus.pop_durable(5s)) {
            latency.push_back(now() - event->receive_time_mono_ns);
            received.push_back(event->provider_sequence.value());
            if (profile.slow && received.size() % 128 == 0) {
                const auto resume = Clock::now() + 250us;
                while (Clock::now() < resume) std::this_thread::yield();
            }
        }
    });
    ready.wait();
    const auto start = now();
    for (std::size_t i = 0; i < count; ++i) {
        // Pace at 250k attempts/s. A zero burst means an unlimited producer.
        if (profile.burst && i % profile.burst == 0) {
            const auto target = start + static_cast<Ns>(i) * 4000;
            while (now() < target) std::this_thread::yield();
        }
        CanonicalMarketEvent event{};
        event.kind = MarketEventKind::Trade;
        event.provider = "BENCH";
        event.instrument_id = 1 + i % 50;
        event.event_id = "synthetic-trade-" + std::to_string(i);
        event.provider_sequence = i;
        event.price_micro = 1000000;
        event.quantity = 1;
        const auto before = now();
        event.receive_time_mono_ns = before;
        const bool ok = bus.publish_durable(std::move(event), profile.budget);
        publish.push_back(now() - before);
        if (ok) sent.push_back(i);
        if (i % 32 == 31) samples.push_back({now() - start, bus.stats().durable_depth});
    }
    const auto producer_ns = now() - start;
    bus.close();
    consumer.join();
    const auto elapsed = now() - start;
    const auto stats = bus.stats();
    if (sent != received || sent.empty() || stats.durable_depth ||
        stats.durable_timeouts != count - sent.size())
        throw std::runtime_error("Delivery, FIFO or timeout accounting mismatch");

    std::array<std::size_t, 10> depths{}, observations{};
    std::size_t full = 0;
    for (const auto& sample : samples) {
        const auto bin = std::min<std::size_t>(9, static_cast<std::size_t>(sample.at * 10 / producer_ns));
        depths[bin] += sample.depth;
        ++observations[bin];
        if (sample.depth == capacity) ++full;
    }
    std::sort(latency.begin(), latency.end());
    std::sort(publish.begin(), publish.end());
    const auto us = [](const auto& data, std::size_t per_mille) {
        return static_cast<double>(data[(data.size() * per_mille - 1) / 1000]) / 1000.0;
    };
    std::cout << profile.name << ',' << capacity << ',' << received.size() << ','
              << stats.durable_timeouts << ',' << 1e9 * static_cast<double>(received.size()) / static_cast<double>(elapsed)
              << ',' << us(latency, 500) << ',' << us(latency, 999) << ',' << us(publish, 990)
              << ',' << (publish.end() - std::lower_bound(publish.begin(), publish.end(), 10000))
              << ',' << 100.0 * static_cast<double>(full) / static_cast<double>(samples.size());
    for (std::size_t i = 0; i < depths.size(); ++i) {
        const double mean = observations[i] ? static_cast<double>(depths[i]) / static_cast<double>(observations[i]) : -1.0;
        std::cout << ',' << mean;
    }
    std::cout << '\n';
}
} // namespace

int main() {
    std::cout << "profile,capacity,delivered,timeouts,delivered_per_s,p50_us,p999_us,publish_p99_us,"
                 "publish_ge_10us,full_sample_pct,d0,d1,d2,d3,d4,d5,d6,d7,d8,d9\n";
    for (const auto capacity : {64U, 1024U}) {
        for (const Profile profile : {Profile{"steady", 1, 0ms, false}, {"burst", 512, 0ms, false},
                                      {"saturation", 0, 0ms, false}, {"slow", 0, 0ms, true},
                                      {"slow_wait", 0, 1ms, true}})
            run(profile, capacity);
    }
}
