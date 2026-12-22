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
    explicit SpscRingBuffer(const std::size_t capacity)
        : slots_(capacity),
          capacity_(capacity),
          is_power_of_two_(capacity != 0 && (capacity & (capacity - 1U)) == 0),
          mask_(capacity - 1U) {
        if (capacity_ == 0) throw std::invalid_argument("SPSC ring capacity must be positive");
    }

    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;
    SpscRingBuffer(SpscRingBuffer&&) = delete;
    SpscRingBuffer& operator=(SpscRingBuffer&&) = delete;

    // Moves from `value` only when returning true; leaves `value` intact when full.
    [[nodiscard]] bool try_push(T&& value) {
        const auto head = head_.value.load(std::memory_order_relaxed);
        auto tail = cached_tail_.value;
        if (head - tail >= capacity_) {
            tail = tail_.value.load(std::memory_order_acquire);
            cached_tail_.value = tail;
            if (head - tail >= capacity_) return false;
        }
        slots_[slot_index(head)].emplace(std::move(value));
        head_.value.store(head + 1U, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool try_push(const T& value) {
        const auto head = head_.value.load(std::memory_order_relaxed);
        auto tail = cached_tail_.value;
        if (head - tail >= capacity_) {
            tail = tail_.value.load(std::memory_order_acquire);
            cached_tail_.value = tail;
            if (head - tail >= capacity_) return false;
        }
        slots_[slot_index(head)].emplace(value);
        head_.value.store(head + 1U, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::optional<T> try_pop() {
        const auto tail = tail_.value.load(std::memory_order_relaxed);
        auto head = cached_head_.value;
        if (head == tail) {
            head = head_.value.load(std::memory_order_acquire);
            cached_head_.value = head;
            if (head == tail) return std::nullopt;
        }
        auto& slot = slots_[slot_index(tail)];
        std::optional<T> value(std::move(*slot));
        slot.reset();
        tail_.value.store(tail + 1U, std::memory_order_release);
        return value;
    }

    [[nodiscard]] bool empty() const noexcept {
        const auto tail = tail_.value.load(std::memory_order_acquire);
        const auto head = head_.value.load(std::memory_order_acquire);
        return head == tail;
    }

    [[nodiscard]] bool full() const noexcept {
        // Load tail before head so concurrent consumer progress cannot cause
        // unsigned underflow (tail > head) and falsely report full on empty.
        const auto tail = tail_.value.load(std::memory_order_acquire);
        const auto head = head_.value.load(std::memory_order_acquire);
        return head - tail >= capacity_;
    }

    // Concurrent observations are approximate; only the endpoints should use this
    // for diagnostics or waiting predicates, never as a substitute for try_push/pop.
    [[nodiscard]] std::size_t size() const noexcept {
        const auto tail = tail_.value.load(std::memory_order_acquire);
        const auto head = head_.value.load(std::memory_order_acquire);
        const auto diff = head - tail;
        return diff > capacity_ ? capacity_ : diff;
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }

private:
    [[nodiscard]] std::size_t slot_index(const std::size_t sequence) const noexcept {
        return is_power_of_two_ ? (sequence & mask_) : (sequence % capacity_);
    }

    struct alignas(64) Counter {
        std::atomic<std::size_t> value{0};
    };
    struct alignas(64) CachedIndex {
        std::size_t value{0};
    };

    std::vector<std::optional<T>> slots_;
    const std::size_t capacity_;
    const bool is_power_of_two_;
    const std::size_t mask_;
    Counter head_{};
    CachedIndex cached_tail_{};
    Counter tail_{};
    CachedIndex cached_head_{};
};

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

} // namespace basalt::common
