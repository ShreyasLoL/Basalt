#pragma once

#include "basalt/economy/exchange_world.hpp"
#include <limits>
#include <mutex>

namespace basalt::economy {

struct RuntimeSnapshot {
    GenesisConfig genesis;
    std::uint64_t revision{};
    std::map<std::uint64_t, Account> accounts;
    BookSnapshot book;
    std::vector<InstrumentTrade> trades;
};

// Owns one world; commands and value snapshots share a single serialization boundary.
class WorldRuntime {
public:
    explicit WorldRuntime(World world) : exchange_(std::move(world)) {}
    WorldRuntime(const WorldRuntime&) = delete;
    WorldRuntime& operator=(const WorldRuntime&) = delete;

    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) {
        std::lock_guard lock(mutex_);
        if (revision_ == std::numeric_limits<std::uint64_t>::max())
            return common::Result<AdvancedOrderResult>::failure({"REVISION_EXHAUSTED", "World revision exhausted"});
        auto result = exchange_.submit(participant, id, side, limit, quantity);
        if (result) ++revision_;
        return result;
    }
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id) {
        std::lock_guard lock(mutex_);
        if (revision_ == std::numeric_limits<std::uint64_t>::max())
            return common::Result<void>::failure({"REVISION_EXHAUSTED", "World revision exhausted"});
        auto result = exchange_.cancel(participant, id);
        if (result) ++revision_;
        return result;
    }
    [[nodiscard]] RuntimeSnapshot snapshot() const {
        std::lock_guard lock(mutex_);
        return {exchange_.ownership().genesis(), revision_, exchange_.ownership().accounts(),
                exchange_.book(), exchange_.recent_trades()};
    }
private:
    mutable std::mutex mutex_;
    ExchangeWorld exchange_;
    std::uint64_t revision_{};
};

} // namespace basalt::economy
