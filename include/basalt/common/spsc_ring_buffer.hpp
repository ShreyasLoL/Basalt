#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace basalt::common {

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
// MSVC reports the deliberate padding between the cache-aligned counters.
#pragma warning(disable : 4324)
#endif

// Bounded single-producer/single-consumer queue. Each endpoint must have exactly
// one owning thread; counters are separated to reduce producer/consumer cache traffic.
template <typename T>
class SpscRingBuffer {
public:
    explicit SpscRingBuffer(const std::size_t capacity) : slots_(capacity), capacity_(capacity) {
        if (capacity_ == 0) throw std::invalid_argument("SPSC ring capacity must be positive");
    }

    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;
    SpscRingBuffer(SpscRingBuffer&&) = delete;
    SpscRingBuffer& operator=(SpscRingBuffer&&) = delete;

    [[nodiscard]] bool try_push(T&& value) {
        const auto head = head_.value.load(std::memory_order_relaxed);
        if (!has_space(head)) return false;
        slots_[head % capacity_].emplace(std::move(value));
        head_.value.store(head + 1U, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool try_push(const T& value) {
        const auto head = head_.value.load(std::memory_order_relaxed);
        if (!has_space(head)) return false;
        slots_[head % capacity_].emplace(value);
        head_.value.store(head + 1U, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::optional<T> try_pop() {
        const auto tail = tail_.value.load(std::memory_order_relaxed);
        // Only the consumer reads or writes tail_.peer. An old head can
        // underestimate available items, never expose an unpublished slot.
        if (tail == tail_.peer) {
            tail_.peer = head_.value.load(std::memory_order_acquire);
            if (tail == tail_.peer) return std::nullopt;
        }
        auto& slot = slots_[tail % capacity_];
        std::optional<T> value(std::move(*slot));
        slot.reset();
        tail_.value.store(tail + 1U, std::memory_order_release);
        return value;
    }

    [[nodiscard]] bool empty() const noexcept {
        return head_.value.load(std::memory_order_acquire) == tail_.value.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool full() const noexcept {
        const auto head = head_.value.load(std::memory_order_acquire);
        const auto tail = tail_.value.load(std::memory_order_acquire);
        return head - tail >= capacity_;
    }

    // Concurrent observations are approximate; only the endpoints should use this
    // for diagnostics or waiting predicates, never as a substitute for try_push/pop.
    [[nodiscard]] std::size_t size() const noexcept {
        const auto head = head_.value.load(std::memory_order_acquire);
        const auto tail = tail_.value.load(std::memory_order_acquire);
        return (head - tail) > capacity_ ? capacity_ : head - tail;
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }

private:
    // Only the producer uses head_.peer. Refresh the lower bound on
    // released slots before declaring the queue full or reusing a slot.
    [[nodiscard]] bool has_space(const std::size_t head) noexcept {
        if (head - head_.peer < capacity_) return true;
        head_.peer = tail_.value.load(std::memory_order_acquire);
        return head - head_.peer < capacity_;
    }

    struct alignas(64) Counter {
        std::atomic<std::size_t> value{0};
        std::size_t peer{0}; // Endpoint-local copy of the opposite counter.
    };

    std::vector<std::optional<T>> slots_;
    const std::size_t capacity_;
    Counter head_{};
    Counter tail_{};
};

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

} // namespace basalt::common
