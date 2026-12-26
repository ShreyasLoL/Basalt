#pragma once

#include "basalt/chronos/time.hpp"
#include <algorithm>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

namespace basalt::chronos {

// Numeric order is part of temporal schema 1. Orders and cancels share Arrival.
enum class Phase : std::uint8_t {
    Close, Publish, Market, Statement, Report, Acknowledge, Wake, Observe, Decide,
    Send, Arrival, Service, Settle
};

struct Key {
    Instant time;
    std::uint32_t round;
    Phase phase;
    std::uint64_t rank;
    EventId id;
    auto operator<=>(const Key&) const = default;
};

template<class Payload>
struct Event {
    Key key;
    Instant created;
    EventId parent;
    std::uint64_t entity;
    Payload data;
};

// One calendar belongs to exactly one world. Publish successors only when the
// caller has prepared all state changes. Heap publication cannot allocate after reserve.
template<class Payload>
class Calendar {
public:
    using Item = Event<Payload>;
    static_assert(std::is_nothrow_move_constructible_v<Item> && std::is_nothrow_move_assignable_v<Item>);
    explicit Calendar(Instant origin, std::size_t capacity, std::size_t simultaneous_limit)
        : now_(origin), capacity_(capacity), simultaneous_limit_(simultaneous_limit) {
        if (!capacity || capacity > 1'000'000 || !simultaneous_limit || simultaneous_limit > 1'000'000)
            throw std::invalid_argument("invalid calendar or cascade limit");
    }

    [[nodiscard]] Instant now() const noexcept { return now_; }
    [[nodiscard]] std::size_t size() const noexcept { return heap_.size(); }
    [[nodiscard]] const Item* peek() const noexcept { return heap_.empty() ? nullptr : &heap_.front(); }
    [[nodiscard]] Revision revision() const noexcept { return revision_; }
    [[nodiscard]] std::vector<Item> pending() const {
        auto result = heap_;
        std::sort_heap(result.begin(), result.end(), Later{});
        std::reverse(result.begin(), result.end());
        return result;
    }

    EventId seed(Instant at, Phase phase, std::uint64_t entity, std::uint64_t rank, Payload value) {
        if (dispatching_ || revision_.value) throw std::logic_error("external schedule already sealed");
        if (at < now_) throw std::invalid_argument("root precedes origin");
        if (size() == capacity_) throw std::length_error("calendar full");
        const auto id = next_id(1);
        heap_.push_back({{at, 0, phase, rank, id}, now_, {}, entity, std::move(value)});
        std::push_heap(heap_.begin(), heap_.end(), Later{});
        last_ = id;
        return id;
    }

    class Successors {
        friend class Calendar;
        Calendar& calendar_;
        const Key parent_;
        std::vector<Item> staged_;
        explicit Successors(Calendar& calendar)
            : calendar_(calendar), parent_(calendar.peek()->key) {
            staged_.swap(calendar_.scratch_);
        }
    public:
        Successors(const Successors&) = delete;
        Successors& operator=(const Successors&) = delete;
        ~Successors() {
            // Never retain a message (including on rollback). Keep only the
            // allocation for typical bursts, not the largest possible fanout.
            staged_.clear();
            if (staged_.capacity() <= 1024) staged_.swap(calendar_.scratch_);
        }
        EventId add(Instant at, Phase phase, std::uint64_t entity, std::uint64_t rank, Payload value) {
            if (at < parent_.time) throw std::invalid_argument("child precedes causal parent");
            if (staged_.size() >= calendar_.capacity_ - calendar_.size() + 1)
                throw std::length_error("calendar full while scheduling descendants");
            const auto id = calendar_.next_id(staged_.size() + 1);
            // At an earlier or equal phase start a new micro-round. No child
            // can acquire priority over its own parent, even with rank zero.
            const std::uint32_t round = at == parent_.time ?
                parent_.round + static_cast<std::uint32_t>(phase <= parent_.phase) : 0;
            staged_.push_back({{at, round, phase, rank, id}, parent_.time, parent_.id, entity, std::move(value)});
            return id;
        }
    };

    // prepare must not mutate authoritative state. It returns a no-throw
    // publication action owning all prepared values, never references to heap entries.
    template<class Prepare>
    void step(Prepare&& prepare) {
        if (heap_.empty()) throw std::out_of_range("empty calendar");
        if (dispatching_) throw std::logic_error("recursive event dispatch");
        struct Guard {
            bool& busy;
            ~Guard() { busy = false; }
        } guard{dispatching_};
        dispatching_ = true;
        const auto key = heap_.front().key;
        const auto count = key.time == now_ ? simultaneous_ + 1 : 1;
        if (count > simultaneous_limit_)
            throw std::length_error("same-time event limit at " + display(key.time) +
                                    " event " + std::to_string(key.id.value));
        Successors next(*this);
        auto publish = prepare(std::as_const(heap_.front()), next);
        static_assert(std::is_nothrow_invocable_v<decltype(publish)&>);
        const auto need = size() - 1 + next.staged_.size();
        if (need > heap_.capacity()) heap_.reserve(std::min(capacity_, std::max(need, 2 * size())));
        std::pop_heap(heap_.begin(), heap_.end(), Later{});
        heap_.pop_back();
        for (auto& child : next.staged_) {
            last_ = child.key.id;
            heap_.push_back(std::move(child));
            std::push_heap(heap_.begin(), heap_.end(), Later{});
        }
        now_ = key.time;
        simultaneous_ = count;
        ++revision_.value;
        publish();
    }

private:
    struct Later {
        bool operator()(const Item& a, const Item& b) const noexcept { return a.key > b.key; }
    };
    [[nodiscard]] EventId next_id(std::size_t offset) const {
        if (offset > UINT64_MAX - last_.value) throw std::overflow_error("event sequence exhausted");
        return {last_.value + offset};
    }
    Instant now_;
    std::size_t capacity_, simultaneous_limit_, simultaneous_{};
    std::vector<Item> heap_;
    std::vector<Item> scratch_;
    EventId last_;
    Revision revision_;
    bool dispatching_{};
};

} // namespace basalt::chronos
