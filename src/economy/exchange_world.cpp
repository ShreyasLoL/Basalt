#include "basalt/economy/exchange_world.hpp"
#include <algorithm>
#include <limits>
#include <utility>

namespace basalt::economy {
namespace {
common::Error error(const char* message) { return {"ORDER_REJECTED", message}; }
}
ExchangeWorld::ExchangeWorld(World world) : state_(std::make_unique<State>(std::move(world))) {}
ExchangeWorld::ExchangeWorld(const ExchangeWorld& other) : state_(std::make_unique<State>(*other.state_)) {}
const World& ExchangeWorld::ownership() const noexcept { return state_->world; }
BookSnapshot ExchangeWorld::book() const { return state_->engine.get_snapshot(state_->world.genesis().instrument_id); }
std::vector<InstrumentTrade> ExchangeWorld::recent_trades() const {
    return {state_->trades.begin(), state_->trades.end()};
}
bool ExchangeWorld::trades_truncated() const noexcept { return state_->trades_truncated; }
std::vector<TradeBar> ExchangeWorld::bars() const { return {state_->bars.begin(), state_->bars.end()}; }
bool ExchangeWorld::bars_truncated() const noexcept { return state_->bars_truncated; }
const OrderReceipt* ExchangeWorld::receipt(OrderId id) const noexcept {
    const auto found = state_->receipts.find(id);
    return found == state_->receipts.end() ? nullptr : &found->second;
}
std::vector<WorkingOrderView> ExchangeWorld::working_orders() const {
    std::vector<WorkingOrderView> orders;
    orders.reserve(state_->working.size());
    for (const auto& [id, order] : state_->working) {
        const auto& reservation = state_->world.reservations().at(id);
        const auto& receipt = state_->receipts.at(id);
        orders.push_back({id, order.participant, order.side, order.limit, receipt.quantity,
                          order.remaining, reservation.cash, reservation.assets});
    }
    return orders;
}

bool ExchangeWorld::consistent(const State& state) {
    if (!state.world.verify_invariants() || !state.engine.verify_invariants() ||
        state.working.size() != state.world.reservations().size()) return false;
    const auto snapshot = state.engine.get_snapshot(state.world.genesis().instrument_id);
    if (snapshot.resting_orders.size() != state.working.size()) return false;
    for (const auto& order : snapshot.resting_orders) {
        const auto working = state.working.find(order.id);
        const auto reservation = state.world.reservations().find(order.id);
        if (working == state.working.end() || reservation == state.world.reservations().end() ||
            working->second.side != order.side || working->second.limit != order.price ||
            working->second.remaining != order.remaining_quantity ||
            reservation->second.participant_id != working->second.participant) return false;
        if (order.side == Side::Buy) {
            const auto expected = common::checked_multiply(order.price,
                static_cast<std::int64_t>(order.remaining_quantity));
            if (!expected || reservation->second.cash != expected.value() || reservation->second.assets != 0)
                return false;
        } else if (reservation->second.assets != order.remaining_quantity || reservation->second.cash != 0) {
            return false;
        }
    }
    return true;
}

common::Result<AdvancedOrderResult> ExchangeWorld::submit(std::uint64_t participant, OrderId id,
                                                          Side side, Price limit, Quantity quantity,
                                                          TimestampNs virtual_time_ns) {
    using Result = common::Result<AdvancedOrderResult>;
    const auto& genesis = state_->world.genesis();
    if (id == 0 || state_->used_ids.contains(id) || state_->used_ids.size() >= 10000 ||
        !state_->world.accounts().contains(participant) || (side != Side::Buy && side != Side::Sell) ||
        limit <= 0 || limit > MAX_ORDER_PRICE || limit % genesis.tick_size != 0 ||
        quantity == 0 || quantity > MAX_ORDER_QUANTITY)
        return Result::failure(error("Invalid, duplicate or unsupported limit order"));
    const auto notional = common::checked_multiply(limit, static_cast<std::int64_t>(quantity));
    if (!notional) return Result::failure(error("Order notional overflow"));
    auto staged = std::make_unique<State>(*state_);
    const Reservation reservation{participant, side == Side::Buy ? notional.value() : 0,
                                  side == Side::Sell ? quantity : 0};
    if (!staged->world.reserve(id, reservation)) return Result::failure(error("Insufficient available ownership"));
    staged->working.emplace(id, WorkingOrder{participant, side, limit, quantity});
    AdvancedOrderRequest request{};
    request.id = id;
    request.instrument_id = genesis.instrument_id;
    request.side = side;
    request.type = AdvancedOrderType::Limit;
    request.price = limit;
    request.quantity = quantity;
    request.account_id = std::to_string(participant);
    auto result = staged->engine.submit_order(request);
    if (result.status == OrderStatus::Rejected) return Result::failure(error("Matching engine rejected order"));
    for (auto& execution : result.trades) {
        execution.trade.timestamp_ns = virtual_time_ns;
        const auto& trade = execution.trade;
        auto buy = staged->working.find(trade.buy_order_id);
        auto sell = staged->working.find(trade.sell_order_id);
        if (buy == staged->working.end() || sell == staged->working.end() ||
            buy->second.side != Side::Buy || sell->second.side != Side::Sell ||
            trade.quantity > buy->second.remaining || trade.quantity > sell->second.remaining ||
            trade.price > buy->second.limit || !staged->world.settle(trade.buy_order_id, trade.sell_order_id,
                                                                      trade.price, trade.quantity))
            return Result::failure(error("Settlement failed; order was not committed"));
        const auto excess = common::checked_multiply(buy->second.limit - trade.price,
                                                      static_cast<std::int64_t>(trade.quantity));
        if (!excess || (excess.value() > 0 && !staged->world.release(trade.buy_order_id, excess.value(), 0)))
            return Result::failure(error("Reservation adjustment failed"));
        buy->second.remaining -= trade.quantity;
        sell->second.remaining -= trade.quantity;
        if (buy->second.remaining == 0) staged->working.erase(buy);
        if (sell->second.remaining == 0) staged->working.erase(sell);
        staged->trades.push_back(execution);
        if (staged->trades.size() > 1000) { staged->trades.pop_front(); staged->trades_truncated = true; }
        constexpr TimestampNs minute = 60'000'000'000ULL;
        const auto bucket = (trade.timestamp_ns / minute) * minute;
        if (staged->bars.empty() || staged->bars.back().start_ns != bucket) {
            if (!staged->bars.empty() && bucket < staged->bars.back().start_ns)
                return Result::failure(error("Virtual time cannot move backwards"));
            staged->bars.push_back({bucket, trade.price, trade.price, trade.price, trade.price, trade.quantity});
            if (staged->bars.size() > 1000) { staged->bars.pop_front(); staged->bars_truncated = true; }
        } else {
            auto& bar = staged->bars.back();
            if (trade.quantity > std::numeric_limits<Quantity>::max() - bar.volume)
                return Result::failure(error("Bar volume overflow"));
            bar.high = std::max(bar.high, trade.price);
            bar.low = std::min(bar.low, trade.price);
            bar.close = trade.price;
            bar.volume += trade.quantity;
        }
    }
    // Cancel-newest is the only permitted STP policy: release the incoming remainder.
    if (!result.stp_cancellations.empty()) {
        auto incoming = staged->working.find(id);
        if (incoming != staged->working.end()) {
            const auto reserved = staged->world.reservations().at(id);
            if (!staged->world.release(id, reserved.cash, reserved.assets))
                return Result::failure(error("Could not release cancelled order"));
            staged->working.erase(incoming);
        }
    }
    staged->used_ids.insert(id);
    staged->receipts.emplace(id, OrderReceipt{participant, side, limit, quantity, result});
    if (!consistent(*staged))
        return Result::failure(error("Post-trade invariant failed"));
    state_.swap(staged);
    return Result::success(std::move(result));
}

common::Result<void> ExchangeWorld::cancel(std::uint64_t participant, OrderId id) {
    auto found = state_->working.find(id);
    if (found == state_->working.end() || found->second.participant != participant)
        return common::Result<void>::failure(error("Order not owned or not working"));
    auto staged = std::make_unique<State>(*state_);
    const auto reservation = staged->world.reservations().at(id);
    if (!staged->engine.cancel_order(staged->world.genesis().instrument_id, id).success ||
        !staged->world.release(id, reservation.cash, reservation.assets))
        return common::Result<void>::failure(error("Cancellation failed"));
    staged->working.erase(id);
    if (!consistent(*staged))
        return common::Result<void>::failure(error("Cancellation invariant failed"));
    state_.swap(staged);
    return common::Result<void>::success();
}
} // namespace basalt::economy
