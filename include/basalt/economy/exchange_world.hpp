#pragma once

#include "basalt/economy/world.hpp"
#include "basalt/core/multi_instrument_engine.hpp"
#include <memory>
#include <deque>
#include <set>

namespace basalt::economy {

// A single-threaded command boundary. Callers must serialize access.
class ExchangeWorld {
public:
    explicit ExchangeWorld(World world);
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns = 0);
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id);
    [[nodiscard]] const World& ownership() const noexcept;
    [[nodiscard]] BookSnapshot book() const;
    // Most recent committed executions, oldest first; capped at 1000.
    [[nodiscard]] std::vector<InstrumentTrade> recent_trades() const;
private:
    struct WorkingOrder { std::uint64_t participant; Side side; Price limit; Quantity remaining; };
    struct State {
        explicit State(World value) : world(std::move(value)) {}
        State(const State&) = default;
        World world;
        MultiInstrumentEngine engine;
        std::map<OrderId, WorkingOrder> working;
        std::set<OrderId> used_ids;
        std::deque<InstrumentTrade> trades;
    };
    [[nodiscard]] static bool consistent(const State& state);
    std::unique_ptr<State> state_;
};

} // namespace basalt::economy
