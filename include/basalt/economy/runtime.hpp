#pragma once

#include "basalt/economy/exchange_world.hpp"
#include <limits>
#include <mutex>

namespace basalt::economy {

struct RuntimeSnapshot {
    GenesisConfig genesis;
    std::uint64_t revision{};
    std::int64_t virtual_time_ns{};
    std::map<std::uint64_t, Account> accounts;
    BookSnapshot book;
    std::vector<InstrumentTrade> trades;
    std::vector<TradeBar> bars;
    bool bars_truncated{};
};

// Owns one world; commands and value snapshots share a single serialization boundary.
class WorldRuntime {
public:
    explicit WorldRuntime(World world) : exchange_(std::move(world)), virtual_time_ns_(exchange_.ownership().genesis().start_time_ns) {}
    WorldRuntime(const WorldRuntime&) = delete;
    WorldRuntime& operator=(const WorldRuntime&) = delete;

    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) {
        std::lock_guard lock(mutex_);
        if (revision_ == std::numeric_limits<std::uint64_t>::max())
            return common::Result<AdvancedOrderResult>::failure({"REVISION_EXHAUSTED", "World revision exhausted"});
        auto result = exchange_.submit(participant, id, side, limit, quantity, static_cast<TimestampNs>(virtual_time_ns_));
        if (result) ++revision_;
        return result;
    }
    // One manual step advances exactly one virtual second. No autonomous scheduler is active yet.
    [[nodiscard]] common::Result<void> step() {
        std::lock_guard lock(mutex_);
        if (revision_ == std::numeric_limits<std::uint64_t>::max())
            return common::Result<void>::failure({"REVISION_EXHAUSTED", "World revision exhausted"});
        const auto next = common::checked_add(virtual_time_ns_, 1'000'000'000LL);
        if (!next) return common::Result<void>::failure(next.error());
        virtual_time_ns_ = next.value();
        ++revision_;
        return common::Result<void>::success();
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
        return {exchange_.ownership().genesis(), revision_, virtual_time_ns_, exchange_.ownership().accounts(),
                exchange_.book(), exchange_.recent_trades(), exchange_.bars(), exchange_.bars_truncated()};
    }
private:
    mutable std::mutex mutex_;
    ExchangeWorld exchange_;
    std::uint64_t revision_{};
    std::int64_t virtual_time_ns_{};
};

} // namespace basalt::economy
