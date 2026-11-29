#pragma once

#include "basalt/economy/world.hpp"
#include "basalt/core/multi_instrument_engine.hpp"
#include <memory>
#include <deque>
#include <set>

namespace basalt::economy {

struct TradeBar {
    TimestampNs start_ns{};
    Price open{}, high{}, low{}, close{};
    Quantity volume{};
};
struct OrderReceipt {
    std::uint64_t participant{};
    Side side{Side::Buy};
    Price price{};
    Quantity quantity{};
    AdvancedOrderResult result;
};
struct WorkingOrderView {
    OrderId id{};
    std::uint64_t participant{};
    Side side{Side::Buy};
    Price price{};
    Quantity initial_quantity{};
    Quantity remaining_quantity{};
    std::int64_t reserved_cash{};
    std::uint64_t reserved_assets{};
};

// A single-threaded command boundary. Callers must serialize access.
class ExchangeWorld {
public:
    explicit ExchangeWorld(World world);
    ExchangeWorld(const ExchangeWorld& other);
    void swap(ExchangeWorld& other) noexcept { state_.swap(other.state_); }
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns = 0);
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id);
    [[nodiscard]] const World& ownership() const noexcept;
    [[nodiscard]] BookSnapshot book() const;
    // Most recent committed executions, oldest first; capped at 1000.
    [[nodiscard]] std::vector<InstrumentTrade> recent_trades() const;
    [[nodiscard]] bool trades_truncated() const noexcept;
    [[nodiscard]] std::vector<TradeBar> bars() const;
    [[nodiscard]] bool bars_truncated() const noexcept;
    [[nodiscard]] const OrderReceipt* receipt(OrderId id) const noexcept;
    [[nodiscard]] std::vector<WorkingOrderView> working_orders() const;
private:
    struct WorkingOrder { std::uint64_t participant; Side side; Price limit; Quantity remaining; };
    struct State {
        explicit State(World value) : world(std::move(value)) {}
        State(const State&) = default;
        World world;
        MultiInstrumentEngine engine;
        std::map<OrderId, WorkingOrder> working;
        std::set<OrderId> used_ids;
        std::map<OrderId, OrderReceipt> receipts;
        std::deque<InstrumentTrade> trades;
        bool trades_truncated{};
        std::deque<TradeBar> bars;
        bool bars_truncated{};
    };
    [[nodiscard]] static bool consistent(const State& state);
    std::unique_ptr<State> state_;
};

} // namespace basalt::economy
