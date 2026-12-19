#pragma once

#include "basalt/chronos/latency.hpp"
#include <optional>

namespace basalt::chronos {

struct Slot {
    std::uint64_t ticket;
    Instant arrival, start, finish;
};

// One non-preemptive server for both orders and cancels. The simulation
// stages this small value alongside the corresponding calendar transitions.
class Service {
    std::uint64_t issued_{}, completed_{};
    Instant tail_{};
    std::size_t limit_;
public:
    explicit Service(std::size_t limit) : limit_(limit) {
        if (!limit || limit > 100'000) throw std::invalid_argument("invalid service capacity");
    }
    [[nodiscard]] std::uint64_t busy() const noexcept { return issued_ - completed_; }
    [[nodiscard]] Instant tail() const noexcept { return tail_; }
    [[nodiscard]] std::optional<Slot> admit(Instant arrival, Delay duration) {
        if (busy() == limit_) return {};
        if (issued_ == UINT64_MAX) throw std::overflow_error("service ticket exhausted");
        const auto start = tail_ > arrival ? tail_ : arrival;
        tail_ = advance(start, duration);
        return Slot{++issued_, arrival, start, tail_};
    }
    void complete(const Slot& slot, Instant now) {
        if (!busy() || completed_ + 1 != slot.ticket || slot.finish != now)
            throw std::logic_error("out of sequence service completion");
        ++completed_;
    }
};

// Neither client order IDs nor global insertion sequences select priority.
[[nodiscard]] constexpr std::uint64_t arrival_rank(std::uint64_t tie_seed, Instant time,
    std::uint64_t actor, std::uint64_t ordinal) noexcept {
    return stream(tie_seed ^ mix(static_cast<std::uint64_t>(time.count())), 20, actor, ordinal);
}

} // namespace basalt::chronos
