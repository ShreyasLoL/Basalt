#include "basalt/common/spsc_ring_buffer.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <latch>
#include <string_view>
#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
struct Message { std::uint64_t sequence{}; std::int64_t enqueued_ns{}; };
constexpr std::uint64_t message_count = 250'000;
// Negative CPU numbers leave placement to the scheduler.
void place_thread(int cpu) {
    if (cpu < 0) return;
#ifdef __linux__
    cpu_set_t set;
    CPU_ZERO(&set);
    if (cpu >= CPU_SETSIZE) std::abort();
    CPU_SET(cpu, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0) return;
#endif
    std::cerr << "Cannot set requested Linux CPU affinity\n";
    std::exit(EXIT_FAILURE);
}

void check_sequence(std::uint64_t actual, std::uint64_t expected) {
    if (actual != expected) {
        std::cerr << "FIFO mismatch at " << expected << '\n';
        std::abort();
    }
}

std::int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

void report(const char* name, const double seconds, std::vector<std::int64_t>& latency_ns) {
    if (latency_ns.size() != message_count) std::abort();
    std::sort(latency_ns.begin(), latency_ns.end());
    const auto percentile_us = [&](const double percentile) {
        const auto index = static_cast<std::size_t>(percentile * static_cast<double>(latency_ns.size() - 1U));
        return static_cast<double>(latency_ns[index]) / 1'000.0;
    };
    std::cout << name << ": " << std::fixed << std::setprecision(0)
              << static_cast<double>(message_count) / seconds << " msg/s; "
              << std::setprecision(2) << "latency us p50=" << percentile_us(0.50)
              << " p95=" << percentile_us(0.95) << " p99=" << percentile_us(0.99)
              << " p99.9=" << percentile_us(0.999) << '\n';
}

void benchmark_spsc(std::size_t queue_capacity, int consumer_cpu) {
    basalt::common::SpscRingBuffer<Message> queue(queue_capacity);
    std::vector<std::int64_t> latency;
    latency.reserve(message_count);
    std::latch ready(1);
    std::thread consumer([&] {
        place_thread(consumer_cpu);
        ready.count_down();
        for (std::uint64_t received = 0; received < message_count;) {
            auto message = queue.try_pop();
            if (!message) { std::this_thread::yield(); continue; }
            latency.push_back(now_ns() - message->enqueued_ns);
            check_sequence(message->sequence, received);
            ++received;
        }
    });
    ready.wait();
    const auto started = Clock::now();
    for (std::uint64_t sequence = 0; sequence < message_count; ++sequence) {
        Message message{sequence, now_ns()};
        while (!queue.try_push(std::move(message))) std::this_thread::yield();
    }
    consumer.join();
    const auto seconds = std::chrono::duration<double>(Clock::now() - started).count();
    report("SPSC ring", seconds, latency);
}

void benchmark_mutex_queue(std::size_t queue_capacity, int consumer_cpu) {
    std::mutex mutex;
    std::condition_variable not_empty;
    std::condition_variable not_full;
    std::deque<Message> queue;
    bool producer_done = false;
    std::vector<std::int64_t> latency;
    latency.reserve(message_count);
    std::latch ready(1);
    std::thread consumer([&] {
        place_thread(consumer_cpu);
        ready.count_down();
        while (true) {
            Message message{};
            {
                std::unique_lock lock(mutex);
                not_empty.wait(lock, [&] { return producer_done || !queue.empty(); });
                if (queue.empty()) return;
                message = queue.front();
                queue.pop_front();
            }
            not_full.notify_one();
            latency.push_back(now_ns() - message.enqueued_ns);
            check_sequence(message.sequence, latency.size() - 1U);
        }
    });
    ready.wait();
    const auto started = Clock::now();
    for (std::uint64_t sequence = 0; sequence < message_count; ++sequence) {
        Message message{sequence, now_ns()};
        {
            std::unique_lock lock(mutex);
            not_full.wait(lock, [&] { return queue.size() < queue_capacity; });
            queue.push_back(message);
        }
        not_empty.notify_one();
    }
    {
        std::lock_guard lock(mutex);
        producer_done = true;
    }
    not_empty.notify_all();
    consumer.join();
    const auto seconds = std::chrono::duration<double>(Clock::now() - started).count();
    report("Mutex deque", seconds, latency);
}

} // namespace

int main(int argc, char** argv) {
    const auto parse = [](std::string_view text) {
        int value{};
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        if (result.ec != std::errc{} || result.ptr != end || value < 0) return -1;
        return value;
    };
    const int capacity = argc > 1 ? parse(argv[1]) : 1024;
    const int producer = argc == 4 ? parse(argv[2]) : -1;
    const int consumer = argc == 4 ? parse(argv[3]) : -1;
    if ((argc != 1 && argc != 2 && argc != 4) || capacity <= 0 ||
        (argc == 4 && (producer < 0 || consumer < 0 || producer == consumer))) {
        std::cerr << "Usage: benchmark [capacity [producer_cpu consumer_cpu]]\n";
        return EXIT_FAILURE;
    }
    place_thread(producer);
    std::cout << "bounded single producer / single consumer; messages=" << message_count
              << ", capacity=" << capacity << '\n';
    benchmark_spsc(static_cast<std::size_t>(capacity), consumer);
    benchmark_mutex_queue(static_cast<std::size_t>(capacity), consumer);
}
