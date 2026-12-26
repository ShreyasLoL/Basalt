#pragma once
#include "basalt/chronos/time.hpp"
#include <vector>

namespace basalt::chronos {

enum class Effect { Halt, Withdraw, Service, Quotes, Reports, Liquidate, BuyFreeze };
struct Window {
    Effect effect{};
    std::uint64_t after{}, length{}, actor{};
    Delay extra{};
    // The calendar revision counts events already committed. A window starting
    // after N can first change event N+1, including events at the same time.
    bool applies(Effect kind, Revision revision, std::uint64_t id) const noexcept {
        return effect == kind && (!actor || actor == id) &&
               revision.value >= after && revision.value-after < length;
    }
};

inline Delay extend_delay(Delay base, Delay extra) {
    return Delay(advance(Instant(base.count()), extra).count());
}

} // namespace basalt::chronos
