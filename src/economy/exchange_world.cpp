#include "basalt/economy/exchange_world.hpp"
#include "basalt/economy/fees.hpp"
#include <algorithm>
#include <limits>
#include <utility>

namespace basalt::economy {
namespace {
common::Error error(const char* message) { return {"ORDER_REJECTED", message}; }
}
std::size_t ExchangeWorld::State::receipt_shard(OrderId id) noexcept {
    // Mix IDs so normal sequential and scheduler-generated IDs spread across shards.
    id = (id ^ (id >> 30)) * 0xbf58476d1ce4e5b9ULL;
    id = (id ^ (id >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<std::size_t>((id ^ (id >> 31)) % receipt_shards);
}
const OrderReceipt* ExchangeWorld::State::receipt(OrderId id) const noexcept {
    const auto& shard = receipts[receipt_shard(id)];
    if (!shard) return nullptr;
    const auto found = shard->find(id);
    return found == shard->end() ? nullptr : &found->second;
}
void ExchangeWorld::State::record_receipt(OrderId id, OrderReceipt value) {
    auto& shard = receipts[receipt_shard(id)];
    auto updated = shard ? std::make_shared<ReceiptMap>(*shard) : std::make_shared<ReceiptMap>();
    updated->emplace(id, std::move(value));
    shard = std::move(updated);
    ++receipt_count;
}
bool ExchangeWorld::State::update_receipt(OrderId id, Quantity fill, bool cancelled, std::uint64_t buyer_fee) {
    const auto* current = receipt(id);
    if (!current || (current->current_status != OrderStatus::New && current->current_status != OrderStatus::PartiallyFilled) ||
        current->cumulative_filled > current->quantity || fill > current->quantity - current->cumulative_filled ||
        buyer_fee > std::numeric_limits<std::uint64_t>::max() - current->cumulative_buyer_fee_minor) return false;
    auto updated = std::make_shared<ReceiptMap>(*receipts[receipt_shard(id)]);
    auto& item = updated->at(id);
    item.cumulative_filled += fill;
    item.cumulative_buyer_fee_minor += buyer_fee;
    item.current_status = cancelled ? OrderStatus::Cancelled : item.cumulative_filled == item.quantity ? OrderStatus::Filled : item.cumulative_filled ? OrderStatus::PartiallyFilled : OrderStatus::New;
    receipts[receipt_shard(id)] = std::move(updated);
    return true;
}
ExchangeWorld::ExchangeWorld(World world) : state_(std::make_unique<State>(std::move(world))) {}
ExchangeWorld::ExchangeWorld(const ExchangeWorld& other) : state_(std::make_unique<State>(*other.state_)) {}
const World& ExchangeWorld::ownership() const noexcept { return state_->world; }
BookSnapshot ExchangeWorld::book() const { return book(state_->world.genesis().instrument_id); }
BookSnapshot ExchangeWorld::book(std::uint64_t instrument) const { return state_->engine.get_snapshot(instrument, book_depth_limit); }
std::vector<InstrumentTrade> ExchangeWorld::recent_trades() const { return recent_trades(state_->world.genesis().instrument_id); }
std::vector<InstrumentTrade> ExchangeWorld::recent_trades(std::uint64_t instrument) const {
    const auto found = state_->trades.find(instrument);
    return found == state_->trades.end() ? std::vector<InstrumentTrade>{} :
        std::vector<InstrumentTrade>{found->second.begin(), found->second.end()};
}
std::array<std::optional<Price>, 2> ExchangeWorld::recent_trade_prices(std::uint64_t instrument) const noexcept {
    std::array<std::optional<Price>, 2> prices{};
    const auto found = state_->trades.find(instrument);
    if (found == state_->trades.end() || found->second.empty()) return prices;
    prices[0] = found->second.back().trade.price;
    if (found->second.size() > 1) prices[1] = found->second[found->second.size() - 2].trade.price;
    return prices;
}
MarketTotals ExchangeWorld::market_totals(std::uint64_t instrument) const noexcept {
    const auto found = state_->totals.find(instrument);
    return found == state_->totals.end() ? MarketTotals{} : found->second;
}
bool ExchangeWorld::trades_truncated() const noexcept { return trades_truncated(state_->world.genesis().instrument_id); }
bool ExchangeWorld::trades_truncated(std::uint64_t instrument) const noexcept { return state_->trades_truncated.contains(instrument); }
std::vector<TradeBar> ExchangeWorld::bars() const { return bars(state_->world.genesis().instrument_id); }
std::vector<TradeBar> ExchangeWorld::bars(std::uint64_t instrument) const {
    const auto found = state_->bars.find(instrument);
    return found == state_->bars.end() ? std::vector<TradeBar>{} : std::vector<TradeBar>{found->second.begin(), found->second.end()};
}
bool ExchangeWorld::bars_truncated() const noexcept { return bars_truncated(state_->world.genesis().instrument_id); }
bool ExchangeWorld::bars_truncated(std::uint64_t instrument) const noexcept { return state_->bars_truncated.contains(instrument); }
const OrderReceipt* ExchangeWorld::receipt(OrderId id) const noexcept { return state_->receipt(id); }
bool ExchangeWorld::can_cancel(std::uint64_t participant, OrderId id) const noexcept {
    const auto found = state_->working.find(id);
    return found != state_->working.end() && found->second.participant == participant;
}
std::size_t ExchangeWorld::accepted_order_count() const noexcept { return state_->receipt_count; }
std::vector<WorkingOrderView> ExchangeWorld::working_orders() const {
    std::vector<WorkingOrderView> orders;
    orders.reserve(state_->working.size());
    for (const auto& [id, order] : state_->working) {
        const auto& reservation = state_->world.reservations().at(id);
        const auto* receipt = state_->receipt(id);
        orders.push_back({id, order.participant, order.side, order.limit, receipt->quantity,
                          order.remaining, reservation.cash, reservation.assets, order.instrument, receipt->autonomous});
    }
    return orders;
}

std::vector<OrderId> ExchangeWorld::working_order_ids(std::uint64_t participant) const {
    std::vector<OrderId> ids;
    for (const auto& [id, order] : state_->working)
        if (order.participant == participant) ids.push_back(id);
    return ids;
}

bool ExchangeWorld::verify_invariants() const { return consistent(*state_); }

bool ExchangeWorld::consistent(const State& state) {
    if (!state.world.verify_invariants() || !state.engine.verify_invariants() ||
        state.working.size() != state.world.reservations().size()) return false;
    std::size_t working_count = 0;
    for (const auto instrument : state.engine.instruments()) {
        const auto snapshot = state.engine.get_snapshot(instrument);
        working_count += snapshot.resting_orders.size();
        for (const auto& order : snapshot.resting_orders) {
            const auto working = state.working.find(order.id);
            const auto reservation = state.world.reservations().find(order.id);
            const auto* receipt = state.receipt(order.id);
            if (!receipt || receipt->cumulative_filled > receipt->quantity ||
                receipt->quantity - receipt->cumulative_filled != order.remaining_quantity ||
                receipt->current_status != (receipt->cumulative_filled == 0 ? OrderStatus::New : OrderStatus::PartiallyFilled) ||
                working == state.working.end() || reservation == state.world.reservations().end() ||
                working->second.instrument != instrument || reservation->second.instrument_id != instrument ||
                working->second.side != order.side || working->second.limit != order.price ||
                working->second.remaining != order.remaining_quantity ||
                reservation->second.participant_id != working->second.participant) return false;
            if (order.side == Side::Buy) {
                const auto unit = buyer_reservation_per_unit(order.price, state.world.genesis().buyer_fee_bps);
                if (!unit) return false;
                const auto expected = common::checked_multiply(unit.value(), static_cast<std::int64_t>(order.remaining_quantity));
                if (!expected || reservation->second.cash != expected.value() || reservation->second.assets != 0) return false;
            } else if (reservation->second.assets != order.remaining_quantity || reservation->second.cash != 0) return false;
        }
    }
    if (working_count != state.working.size()) return false;
    return true;
}

common::Result<AdvancedOrderResult> ExchangeWorld::submit(std::uint64_t participant, OrderId id,
                                                          Side side, Price limit, Quantity quantity,
                                                          TimestampNs virtual_time_ns, std::uint64_t accepted_revision, bool autonomous) {
    return submit_instrument(state_->world.genesis().instrument_id, participant, id, side, limit, quantity, virtual_time_ns, accepted_revision, autonomous);
}

common::Result<Reservation> ExchangeWorld::reservation_for_submission(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price limit, Quantity quantity) const {
    using Result = common::Result<Reservation>;
    const auto& genesis = state_->world.genesis();
    Price tick = 0;
    if (instrument == genesis.instrument_id) tick = genesis.tick_size;
    else for (const auto& item : genesis.additional_instruments) if (item.instrument_id == instrument) { tick = item.tick_size; break; }
    if (state_->receipt_count >= accepted_order_capacity)
        return Result::failure({"ORDER_CAPACITY", "World order history capacity is full"});
    if (id == 0 || state_->receipt(id) ||
        !state_->world.accounts().contains(participant) || (side != Side::Buy && side != Side::Sell) ||
        tick <= 0 || limit <= 0 || limit > MAX_ORDER_PRICE || limit % tick != 0 ||
        quantity == 0 || quantity > MAX_ORDER_QUANTITY)
        return Result::failure(error("Invalid, duplicate or unsupported limit order"));
    const auto unit = side == Side::Buy ? buyer_reservation_per_unit(limit, genesis.buyer_fee_bps) : common::Result<std::int64_t>::success(limit);
    if (!unit) return Result::failure(error("Order reservation overflow"));
    const auto notional = common::checked_multiply(unit.value(), static_cast<std::int64_t>(quantity));
    if (!notional) return Result::failure(error("Order notional overflow"));
    const Reservation reservation{participant, side == Side::Buy ? notional.value() : 0,
                                  side == Side::Sell ? quantity : 0, instrument};
    if (!state_->world.validate_reservation(id, reservation)) return Result::failure(error("Insufficient available ownership"));
    return Result::success(reservation);
}

common::Result<void> ExchangeWorld::validate_submission(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price limit, Quantity quantity) const {
    const auto reservation = reservation_for_submission(instrument, participant, id, side, limit, quantity);
    if (!reservation) return common::Result<void>::failure(reservation.error());
    return common::Result<void>::success();
}

common::Result<AdvancedOrderResult> ExchangeWorld::submit_instrument(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns, std::uint64_t accepted_revision, bool autonomous, bool immediate) {
    using Result = common::Result<AdvancedOrderResult>;
    const auto checked = reservation_for_submission(instrument, participant, id, side, limit, quantity);
    if (!checked) return Result::failure(checked.error());
    const auto& genesis = state_->world.genesis();
    auto staged = std::make_unique<State>(*state_);
    const auto reservation = checked.value();
    if (!staged->world.reserve(id, reservation)) return Result::failure(error("Insufficient available ownership"));
    staged->working.emplace(id, WorkingOrder{participant, side, limit, quantity, instrument});
    AdvancedOrderRequest request{};
    request.id = id;
    request.instrument_id = instrument;
    request.side = side;
    request.type = immediate ? AdvancedOrderType::Ioc : AdvancedOrderType::Limit;
    request.price = limit;
    request.quantity = quantity;
    request.account_id = std::to_string(participant);
    auto result = staged->engine.submit_order(request);
    if (result.status == OrderStatus::Rejected) return Result::failure(error("Matching engine rejected order"));
    std::uint64_t incoming_buyer_fees = 0;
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
        const auto reserved_unit = buyer_reservation_per_unit(buy->second.limit, genesis.buyer_fee_bps);
        const auto actual_notional = common::checked_multiply(trade.price, static_cast<std::int64_t>(trade.quantity));
        if (!reserved_unit || !actual_notional) return Result::failure(error("Fee computation failed"));
        const auto fee = buyer_fee(actual_notional.value(), genesis.buyer_fee_bps);
        const auto reserved_fill = common::checked_multiply(reserved_unit.value(), static_cast<std::int64_t>(trade.quantity));
        const auto total_cost = fee ? common::checked_add(actual_notional.value(), fee.value()) : common::Result<std::int64_t>::failure(error("Fee computation failed"));
        if (!fee || !reserved_fill || !total_cost || total_cost.value() > reserved_fill.value())
            return Result::failure(error("Fee reservation calculation failed"));
        if (fee.value() > 0) {
            if (!staged->world.release(trade.buy_order_id, fee.value(), 0) ||
                (buy->second.participant != genesis.fee_recipient_participant_id &&
                 !staged->world.transfer_cash(buy->second.participant, genesis.fee_recipient_participant_id, fee.value())))
                return Result::failure(error("Fee transfer failed; order was not committed"));
        }
        execution.buyer_fee_minor = fee.value();
        execution.fee_recipient_participant_id = fee.value() ? genesis.fee_recipient_participant_id : 0;
        const auto excess = reserved_fill.value() - total_cost.value();
        if (excess > 0 && !staged->world.release(trade.buy_order_id, excess, 0))
            return Result::failure(error("Reservation adjustment failed"));
        const auto assessed_fee = static_cast<std::uint64_t>(fee.value());
        if (trade.buy_order_id == id) {
            if (assessed_fee > std::numeric_limits<std::uint64_t>::max() - incoming_buyer_fees)
                return Result::failure(error("Order fee total overflow"));
            incoming_buyer_fees += assessed_fee;
        }
        if ((trade.buy_order_id != id && !staged->update_receipt(trade.buy_order_id, trade.quantity, false, assessed_fee)) ||
            (trade.sell_order_id != id && !staged->update_receipt(trade.sell_order_id, trade.quantity, false)))
            return Result::failure(error("Order lifecycle update failed"));
        buy->second.remaining -= trade.quantity;
        sell->second.remaining -= trade.quantity;
        if (buy->second.remaining == 0) staged->working.erase(buy);
        if (sell->second.remaining == 0) staged->working.erase(sell);
        auto& totals = staged->totals[instrument];
        const auto add = [](std::optional<std::uint64_t>& target, std::uint64_t amount) {
            if (target && amount > std::numeric_limits<std::uint64_t>::max() - *target) target.reset();
            else if (target) *target += amount;
        };
        add(totals.execution_count, 1);
        add(totals.volume, trade.quantity);
        add(totals.notional_minor, static_cast<std::uint64_t>(actual_notional.value()));
        add(totals.buyer_fees_minor, static_cast<std::uint64_t>(fee.value()));
        auto& trades = staged->trades[instrument];
        trades.push_back(execution);
        if (trades.size() > 1000) { trades.pop_front(); staged->trades_truncated.insert(instrument); }
        auto& bars = staged->bars[instrument];
        constexpr TimestampNs minute = 60'000'000'000ULL;
        const auto bucket = (trade.timestamp_ns / minute) * minute;
        if (bars.empty() || bars.back().start_ns != bucket) {
            if (!bars.empty() && bucket < bars.back().start_ns)
                return Result::failure(error("Virtual time cannot move backwards"));
            bars.push_back({bucket, trade.price, trade.price, trade.price, trade.price, trade.quantity, 1});
            if (bars.size() > 1000) { bars.pop_front(); staged->bars_truncated.insert(instrument); }
        } else {
            auto& bar = bars.back();
            if (bar.trade_count == std::numeric_limits<std::uint64_t>::max())
                return Result::failure(error("Bar trade count overflow"));
            if (trade.quantity > std::numeric_limits<Quantity>::max() - bar.volume)
                return Result::failure(error("Bar volume overflow"));
            bar.high = std::max(bar.high, trade.price);
            bar.low = std::min(bar.low, trade.price);
            bar.close = trade.price;
            bar.volume += trade.quantity;
            ++bar.trade_count;
        }
    }
    // IOC and cancel-newest STP both release any unmatched incoming reservation.
    if (immediate || !result.stp_cancellations.empty()) {
        auto incoming = staged->working.find(id);
        if (incoming != staged->working.end()) {
            const auto reserved = staged->world.reservations().at(id);
            if (!staged->world.release(id, reserved.cash, reserved.assets))
                return Result::failure(error("Could not release cancelled order"));
            staged->working.erase(incoming);
        }
    }
    if (immediate && result.remaining_quantity != 0) {
        result.status = OrderStatus::Cancelled;
        result.remaining_quantity = 0;
    }
    staged->record_receipt(id, OrderReceipt{participant, side, limit, quantity, result, instrument, result.filled_quantity, result.stp_cancellations.empty() ? result.status : OrderStatus::Cancelled, accepted_revision, autonomous, immediate, incoming_buyer_fees});
    if (!consistent(*staged))
        return Result::failure(error("Post-trade invariant failed"));
    state_.swap(staged);
    return Result::success(std::move(result));
}

common::Result<void> ExchangeWorld::cancel(std::uint64_t participant, OrderId id) {
    if (!can_cancel(participant, id))
        return common::Result<void>::failure(error("Order not owned or not working"));
    auto staged = std::make_unique<State>(*state_);
    const auto reservation = staged->world.reservations().at(id);
    if (!staged->engine.cancel_order(reservation.instrument_id, id).success ||
        !staged->world.release(id, reservation.cash, reservation.assets))
        return common::Result<void>::failure(error("Cancellation failed"));
    if (!staged->update_receipt(id, 0, true)) return common::Result<void>::failure(error("Order lifecycle update failed"));
    staged->working.erase(id);
    if (!consistent(*staged))
        return common::Result<void>::failure(error("Cancellation invariant failed"));
    state_.swap(staged);
    return common::Result<void>::success();
}
} // namespace basalt::economy
