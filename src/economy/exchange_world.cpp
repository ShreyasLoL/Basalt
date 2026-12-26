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
ExchangeWorld::State::ReceiptMap& ExchangeWorld::State::writable_receipts(OrderId id) {
    auto& shard = receipts[receipt_shard(id)];
    if (!shard) shard = std::make_shared<ReceiptMap>();
    else if (shard.use_count() != 1) shard = std::make_shared<ReceiptMap>(*shard);
    return *shard;
}
void ExchangeWorld::State::record_receipt(OrderId id, OrderReceipt value) {
    writable_receipts(id).emplace(id, std::move(value));
    ++receipt_count;
}
bool ExchangeWorld::State::update_receipt(OrderId id, Quantity fill, bool cancelled, std::uint64_t buyer_fee) {
    const auto* current = receipt(id);
    if (!current || (current->current_status != OrderStatus::New && current->current_status != OrderStatus::PartiallyFilled) ||
        current->cumulative_filled > current->quantity || fill > current->quantity - current->cumulative_filled ||
        buyer_fee > std::numeric_limits<std::uint64_t>::max() - current->cumulative_buyer_fee_minor) return false;
    auto& item = writable_receipts(id).at(id);
    item.cumulative_filled += fill;
    item.cumulative_buyer_fee_minor += buyer_fee;
    item.current_status = cancelled ? OrderStatus::Cancelled : item.cumulative_filled == item.quantity ? OrderStatus::Filled : item.cumulative_filled ? OrderStatus::PartiallyFilled : OrderStatus::New;
    return true;
}
void ExchangeWorld::State::append_execution(std::vector<std::shared_ptr<ExecutionChunk>>& chunks, ExecutionRef ref) {
    if (chunks.empty() || chunks.back()->size() == execution_chunk_size) {
        chunks.push_back(std::make_shared<ExecutionChunk>());
        chunks.back()->reserve(execution_chunk_size);
    } else if (chunks.back().use_count() != 1) {
        chunks.back() = std::make_shared<ExecutionChunk>(*chunks.back());
        chunks.back()->reserve(execution_chunk_size);
    }
    chunks.back()->push_back(ref);
}
std::size_t ExchangeWorld::State::participant_index_shard(std::uint64_t participant, std::uint64_t instrument) noexcept {
    return receipt_shard(participant ^ (instrument * 0x9e3779b97f4a7c15ULL));
}
ExchangeWorld::State::ParticipantExecutionMap& ExchangeWorld::State::writable_participant_index(std::uint64_t participant, std::uint64_t instrument) {
    auto& shard = participant_execution_index[participant_index_shard(participant, instrument)];
    if (!shard) shard = std::make_shared<ParticipantExecutionMap>();
    else if (shard.use_count() != 1) shard = std::make_shared<ParticipantExecutionMap>(*shard);
    return *shard;
}
void ExchangeWorld::State::index_execution(std::uint64_t instrument, TradeId trade, OrderId order, std::size_t offset,
                                           std::uint64_t buyer, std::uint64_t seller) {
    const ExecutionRef ref{trade, order, offset};
    append_execution(execution_index[instrument], ref);
    append_execution(writable_participant_index(buyer, instrument)[{buyer, instrument}], ref);
    append_execution(writable_participant_index(seller, instrument)[{seller, instrument}], ref);
}
ExchangeWorld::ExchangeWorld(World world) : state_(std::make_unique<State>(std::move(world))) {}
ExchangeWorld::ExchangeWorld(const ExchangeWorld& other) : state_(std::make_unique<State>(*other.state_)) {}
const World& ExchangeWorld::ownership() const noexcept { return state_->world; }
BookSnapshot ExchangeWorld::book() const { return book(state_->world.genesis().instrument_id); }
BestPrices ExchangeWorld::best_prices(std::uint64_t instrument) const { return state_->engine.best_prices(instrument); }
BookSnapshot ExchangeWorld::book(std::uint64_t instrument) const { return state_->engine.get_snapshot(instrument, book_depth_limit); }
std::vector<InstrumentTrade> ExchangeWorld::recent_trades() const { return recent_trades(state_->world.genesis().instrument_id); }
std::vector<InstrumentTrade> ExchangeWorld::recent_trades(std::uint64_t instrument) const {
    const auto found = state_->trades.find(instrument);
    return found == state_->trades.end() ? std::vector<InstrumentTrade>{} :
        std::vector<InstrumentTrade>{found->second.begin(), found->second.end()};
}
ExecutionPage ExchangeWorld::execution_history(std::uint64_t instrument, TradeId after, std::size_t limit) const {
    ExecutionPage page;
    const auto found = state_->execution_index.find(instrument);
    if (limit == 0 || found == state_->execution_index.end()) return page;
    const auto& chunks = found->second;
    auto chunk = std::upper_bound(chunks.begin(), chunks.end(), after,
        [](TradeId id, const auto& item) { return id < item->back().trade_id; });
    for (; chunk != chunks.end(); ++chunk) {
        auto ref = std::upper_bound((*chunk)->begin(), (*chunk)->end(), after,
            [](TradeId id, const State::ExecutionRef& item) { return id < item.trade_id; });
        for (; ref != (*chunk)->end(); ++ref) {
            if (page.executions.size() == limit) {
                page.next_after = page.executions.back().trade.trade_id;
                return page;
            }
            const auto* receipt = state_->receipt(ref->order_id);
            page.executions.push_back(receipt->result.trades[ref->offset]);
        }
    }
    return page;
}
ExecutionPage ExchangeWorld::execution_history_reverse(std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const {
    const auto found = state_->execution_index.find(instrument);
    return found == state_->execution_index.end() ? ExecutionPage{} : state_->reverse_executions(found->second, before, limit);
}
ExecutionPage ExchangeWorld::participant_execution_history_reverse(std::uint64_t participant, std::uint64_t instrument,
                                                                   std::optional<TradeId> before, std::size_t limit) const {
    const auto& shard = state_->participant_execution_index[State::participant_index_shard(participant, instrument)];
    if (!shard) return {};
    const auto found = shard->find({participant, instrument});
    return found == shard->end() ? ExecutionPage{} : state_->reverse_executions(found->second, before, limit);
}
ExecutionPage ExchangeWorld::State::reverse_executions(const std::vector<std::shared_ptr<ExecutionChunk>>& chunks,
                                                       std::optional<TradeId> before, std::size_t limit) const {
    ExecutionPage page;
    if (limit == 0 || chunks.empty()) return page;
    auto chunk = before ? std::lower_bound(chunks.begin(), chunks.end(), *before,
        [](const auto& item, TradeId id) { return item->back().trade_id < id; }) : chunks.end();
    if (chunk == chunks.end()) --chunk;
    auto ref = before ? std::lower_bound((*chunk)->begin(), (*chunk)->end(), *before,
        [](const State::ExecutionRef& item, TradeId id) { return item.trade_id < id; }) : (*chunk)->end();
    for (;;) {
        while (ref != (*chunk)->begin()) {
            --ref;
            if (page.executions.size() == limit) {
                page.next_after = page.executions.back().trade.trade_id;
                return page;
            }
            const auto* found_receipt = receipt(ref->order_id);
            page.executions.push_back(found_receipt->result.trades[ref->offset]);
        }
        if (chunk == chunks.begin()) break;
        --chunk;
        ref = (*chunk)->end();
    }
    return page;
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

std::map<std::uint64_t, std::vector<OrderId>> ExchangeWorld::working_order_ids_by_participant() const {
    std::map<std::uint64_t, std::vector<OrderId>> groups;
    for (const auto& [id, order] : state_->working)
        groups[order.participant].push_back(id);
    return groups;
}

bool ExchangeWorld::verify_invariants() const { return consistent(*state_); }

ExchangeState ExchangeWorld::capture_state() const {
    ExchangeState image{};
    image.ownership = state_->world.capture_state();
    if (image.ownership.genesis.version >= 7) {
        image.version = 2;
        image.completed_periods = state_->operations.periods;
    }
    image.opening_accounts = *state_->opening_accounts;
    image.engine = state_->engine.capture_state();
    for (const auto& shard : state_->receipts)
        if (shard) image.receipts.insert(shard->begin(), shard->end());
    image.trades = state_->trades;
    image.totals = state_->totals;
    image.trades_truncated = state_->trades_truncated;
    image.bars = state_->bars;
    image.bars_truncated = state_->bars_truncated;
    return image;
}

common::Result<void> ExchangeWorld::restore_state(const ExchangeState& image) {
    using Result = common::Result<void>;
    const auto invalid = [] { return Result::failure({"EXCHANGE_STATE_INVALID", "Exchange state is inconsistent"}); };
    const bool operating = image.ownership.genesis.version >= 7;
    if (image.version != (operating ? 2U : 1U) || (!operating && image.completed_periods) ||
        image.receipts.size() > accepted_order_capacity || !image.engine.stop_orders.empty()) return invalid();
    auto ownership = World::restore_state(image.ownership);
    WorldState opening{1, image.ownership.genesis, image.opening_accounts, {}};
    auto opening_world = World::restore_state(opening);
    auto ledger = World::restore_state(opening);
    if (!ownership || !opening_world || !ledger) return invalid();
    if (operating && image.completed_periods > operating_period_limit(ledger.value())) return invalid();
    ExchangeWorld candidate(std::move(opening_world.value()));
    auto& state = *candidate.state_;
    state.world = std::move(ownership.value());
    if (!state.engine.restore_state(image.engine)) return invalid();
    const auto& genesis = state.world.genesis();
    std::set<std::uint64_t> restricted;
    if (operating) {
        restricted.insert(genesis.economy.household);
        for (const auto& f : genesis.economy.firms) restricted.insert(f.treasury);
        // An arbitrary supply-conserving opening split could divert dividends.
        const auto initial = World::create(genesis);
        if (!initial) return invalid();
        for (const auto& [id, a] : initial.value().accounts()) {
            const auto& b = image.opening_accounts.at(id);
            if (a.cash != b.cash || a.asset_quantity != b.asset_quantity) return invalid();
            for (const auto& [instrument, h] : a.additional_assets)
                if (h.quantity != b.additional_assets.at(instrument).quantity) return invalid();
        }
    }
    std::map<std::uint64_t, Price> ticks{{genesis.instrument_id, genesis.tick_size}};
    for (const auto& item : genesis.additional_instruments) ticks.emplace(item.instrument_id, item.tick_size);
    for (const auto instrument : image.engine.instruments) if (!ticks.contains(instrument)) return invalid();
    std::array<std::shared_ptr<State::ReceiptMap>, State::receipt_shards> shards{};
    std::set<SequenceNumber> observed_sequences;
    for (const auto& [id, receipt] : image.receipts) {
        const auto tick = ticks.find(receipt.instrument_id);
        const auto& result = receipt.result;
        if (id == 0 || restricted.contains(receipt.participant) || !state.world.accounts().contains(receipt.participant) || tick == ticks.end() ||
            (receipt.side != Side::Buy && receipt.side != Side::Sell) || receipt.price <= 0 || receipt.price > MAX_ORDER_PRICE ||
            receipt.price % tick->second != 0 || receipt.quantity == 0 || receipt.quantity > MAX_ORDER_QUANTITY ||
            receipt.cumulative_filled > receipt.quantity || result.order_id != id || result.instrument_id != receipt.instrument_id ||
            result.initial_quantity != receipt.quantity || result.filled_quantity > receipt.cumulative_filled ||
            result.remaining_quantity > receipt.quantity || result.sequence == 0 || result.sequence > image.engine.next_sequence ||
            (receipt.immediate ? result.remaining_quantity != 0 : result.remaining_quantity != receipt.quantity - result.filled_quantity) ||
            (result.status != OrderStatus::New && result.status != OrderStatus::PartiallyFilled && result.status != OrderStatus::Filled && result.status != OrderStatus::Cancelled) ||
            (result.status == OrderStatus::New && result.filled_quantity != 0) ||
            (result.status == OrderStatus::PartiallyFilled && (result.filled_quantity == 0 || result.filled_quantity == receipt.quantity)) ||
            (result.status == OrderStatus::Filled && result.filled_quantity != receipt.quantity) ||
            (result.status == OrderStatus::Cancelled && result.filled_quantity == receipt.quantity) ||
            (receipt.immediate && result.status != OrderStatus::Filled && result.status != OrderStatus::Cancelled) ||
            (result.status == OrderStatus::Filled && receipt.current_status != OrderStatus::Filled) ||
            (result.status == OrderStatus::Cancelled && receipt.current_status != OrderStatus::Cancelled) ||
            (result.stp_cancellations.size() > 1) ||
            (!receipt.immediate && result.status == OrderStatus::Cancelled && result.stp_cancellations.empty()) ||
            (!result.stp_cancellations.empty() && result.status !=
                ((!receipt.immediate && result.filled_quantity != 0) ? OrderStatus::PartiallyFilled : OrderStatus::Cancelled)) ||
            (!result.stp_cancellations.empty() && receipt.current_status != OrderStatus::Cancelled) ||
            (receipt.current_status != OrderStatus::New && receipt.current_status != OrderStatus::PartiallyFilled && receipt.current_status != OrderStatus::Filled && receipt.current_status != OrderStatus::Cancelled) ||
            (receipt.current_status == OrderStatus::New && receipt.cumulative_filled != 0) ||
            (receipt.current_status == OrderStatus::PartiallyFilled && (receipt.cumulative_filled == 0 || receipt.cumulative_filled == receipt.quantity)) ||
            (receipt.current_status == OrderStatus::Filled && receipt.cumulative_filled != receipt.quantity) ||
            (receipt.current_status == OrderStatus::Cancelled && receipt.cumulative_filled == receipt.quantity) ||
            !observed_sequences.insert(result.sequence).second) return invalid();
        const auto index = State::receipt_shard(id);
        if (!shards[index]) shards[index] = std::make_shared<State::ReceiptMap>();
        shards[index]->emplace(id, receipt);
    }
    for (std::size_t i = 0; i < shards.size(); ++i) state.receipts[i] = std::move(shards[i]);
    state.receipt_count = image.receipts.size();
    for (const auto& item : image.engine.resting_orders) {
        const auto& request = item.request;
        const auto* receipt = state.receipt(request.id);
        if (!receipt || receipt->participant == 0 || request.account_id != std::to_string(receipt->participant) ||
            !request.participant_id.empty() || request.stp_policy != STPPolicy::CancelNewest ||
            receipt->instrument_id != request.instrument_id || receipt->side != request.side || receipt->price != request.price ||
            receipt->quantity != request.quantity || receipt->result.sequence != item.sequence || receipt->immediate ||
            !state.working.emplace(request.id, WorkingOrder{receipt->participant, receipt->side, receipt->price,
                item.remaining_quantity, receipt->instrument_id}).second) return invalid();
    }
    for (const auto& [id, receipt] : image.receipts) {
        const bool working = state.working.contains(id);
        if (working != (receipt.current_status == OrderStatus::New || receipt.current_status == OrderStatus::PartiallyFilled)) return invalid();
    }
    struct Accumulated { Quantity filled{}; std::uint64_t buyer_fees{}; };
    std::map<OrderId, Accumulated> fills;
    std::map<TradeId, InstrumentTrade> executions;
    for (const auto& [id, receipt] : image.receipts) {
        Quantity incoming_filled = 0;
        SequenceNumber last_trade_sequence = receipt.result.sequence;
        TradeId last_trade_id = 0;
        for (const auto& cancellation : receipt.result.stp_cancellations)
            if (!cancellation.incoming || cancellation.order_id != id || cancellation.event_sequence <= receipt.result.sequence ||
                cancellation.event_sequence > image.engine.next_sequence || !observed_sequences.insert(cancellation.event_sequence).second) return invalid();
        for (const auto& execution : receipt.result.trades) {
            const auto& trade = execution.trade;
            const auto buy = image.receipts.find(trade.buy_order_id), sell = image.receipts.find(trade.sell_order_id);
            if (execution.instrument_id != receipt.instrument_id || trade.trade_id == 0 || trade.trade_id > image.engine.next_trade_id ||
                trade.aggressor_order_id != id || trade.quantity == 0 || trade.price <= 0 || trade.sequence <= last_trade_sequence || trade.trade_id <= last_trade_id ||
                trade.sequence > image.engine.next_sequence || buy == image.receipts.end() || sell == image.receipts.end() ||
                buy->second.side != Side::Buy || sell->second.side != Side::Sell || buy->second.participant == sell->second.participant ||
                buy->second.instrument_id != receipt.instrument_id || sell->second.instrument_id != receipt.instrument_id ||
                trade.price > buy->second.price || trade.price < sell->second.price ||
                trade.price != (receipt.side == Side::Buy ? sell->second.price : buy->second.price) ||
                trade.aggressor_side != receipt.side || trade.resting_order_id != (receipt.side == Side::Buy ? trade.sell_order_id : trade.buy_order_id) ||
                (receipt.side == Side::Buy ? trade.buy_order_id : trade.sell_order_id) != id ||
                (receipt.side == Side::Buy ? sell->second.result.sequence : buy->second.result.sequence) >= receipt.result.sequence ||
                execution.buyer_account_id != std::to_string(buy->second.participant) || execution.seller_account_id != std::to_string(sell->second.participant) ||
                !execution.buyer_participant_id.empty() || !execution.seller_participant_id.empty() ||
                trade.quantity > receipt.quantity - incoming_filled || !executions.emplace(trade.trade_id, execution).second ||
                !observed_sequences.insert(trade.sequence).second) return invalid();
            last_trade_sequence = trade.sequence;
            last_trade_id = trade.trade_id;
            const auto notional = common::checked_multiply(trade.price, static_cast<std::int64_t>(trade.quantity));
            if (!notional) return invalid();
            const auto fee = buyer_fee(notional.value(), genesis.buyer_fee_bps);
            if (!fee || execution.buyer_fee_minor != fee.value() ||
                execution.fee_recipient_participant_id != (fee.value() ? genesis.fee_recipient_participant_id : 0)) return invalid();
            incoming_filled += trade.quantity;
            for (const auto order_id : {trade.buy_order_id, trade.sell_order_id}) {
                auto& total = fills[order_id];
                const auto& order = image.receipts.at(order_id);
                if (trade.quantity > order.quantity - total.filled) return invalid();
                total.filled += trade.quantity;
            }
            auto& buyer_total = fills[trade.buy_order_id];
            const auto unsigned_fee = static_cast<std::uint64_t>(fee.value());
            if (unsigned_fee > std::numeric_limits<std::uint64_t>::max() - buyer_total.buyer_fees) return invalid();
            buyer_total.buyer_fees += unsigned_fee;
        }
        for (const auto& cancellation : receipt.result.stp_cancellations) {
            if (cancellation.event_sequence <= last_trade_sequence) return invalid();
            last_trade_sequence = cancellation.event_sequence;
        }
        if (incoming_filled != receipt.result.filled_quantity) return invalid();
    }
    if (executions.size() != image.engine.next_trade_id) return invalid();
    for (const auto& [id, receipt] : image.receipts) {
        const auto total = fills[id];
        if (total.filled != receipt.cumulative_filled || total.buyer_fees != receipt.cumulative_buyer_fee_minor) return invalid();
    }
    std::map<std::uint64_t, std::deque<InstrumentTrade>> expected_trades;
    std::map<std::uint64_t, std::deque<TradeBar>> expected_bars;
    std::map<std::uint64_t, MarketTotals> expected_totals;
    std::set<std::uint64_t> expected_trade_truncation, expected_bar_truncation;
    const auto add_total = [](std::optional<std::uint64_t>& value, std::uint64_t amount) {
        if (value && amount > std::numeric_limits<std::uint64_t>::max() - *value) value.reset();
        else if (value) *value += amount;
    };
    TradeId expected_id = 0;
    const auto through = [&](std::uint64_t target) {
        if (target < state.operations.periods || target > image.completed_periods) return false;
        while (state.operations.periods < target)
            if (!close_period(ledger.value(), state.operations)) return false;
        return true;
    };
    SequenceNumber previous_trade_sequence = 0;
    for (const auto& [id, execution] : executions) {
        if (id != ++expected_id || execution.trade.sequence <= previous_trade_sequence) return invalid();
        previous_trade_sequence = execution.trade.sequence;
        const auto instrument = execution.instrument_id;
        const auto& trade = execution.trade;
        auto& totals = expected_totals[instrument];
        const auto notional = common::checked_multiply(trade.price, static_cast<std::int64_t>(trade.quantity));
        if (!notional) return invalid();
        const auto& buyer = image.receipts.at(trade.buy_order_id);
        const auto& seller = image.receipts.at(trade.sell_order_id);
        if (operating) {
            const auto start = static_cast<TimestampNs>(genesis.start_time_ns);
            if (trade.timestamp_ns < start ||
                !through((trade.timestamp_ns - start) / 1'000'000'000ULL / genesis.economy.period_steps))
                return invalid();
        }
        if (!ledger.value().transfer_cash(buyer.participant, seller.participant, notional.value()) ||
            !ledger.value().transfer_assets(instrument, seller.participant, buyer.participant, trade.quantity) ||
            (execution.buyer_fee_minor > 0 && buyer.participant != execution.fee_recipient_participant_id &&
             !ledger.value().transfer_cash(buyer.participant, execution.fee_recipient_participant_id, execution.buyer_fee_minor))) return invalid();
        add_total(totals.execution_count, 1); add_total(totals.volume, trade.quantity);
        add_total(totals.notional_minor, static_cast<std::uint64_t>(notional.value()));
        add_total(totals.buyer_fees_minor, static_cast<std::uint64_t>(execution.buyer_fee_minor));
        auto& trades = expected_trades[instrument];
        trades.push_back(execution);
        if (trades.size() > 1000) { trades.pop_front(); expected_trade_truncation.insert(instrument); }
        auto& bars = expected_bars[instrument];
        constexpr TimestampNs minute = 60'000'000'000ULL;
        const auto bucket = (trade.timestamp_ns / minute) * minute;
        if (bars.empty() || bars.back().start_ns != bucket) {
            if (!bars.empty() && bucket < bars.back().start_ns) return invalid();
            bars.push_back({bucket, trade.price, trade.price, trade.price, trade.price, trade.quantity, 1});
            if (bars.size() > 1000) { bars.pop_front(); expected_bar_truncation.insert(instrument); }
        } else {
            auto& bar = bars.back();
            if (bar.trade_count == std::numeric_limits<std::uint64_t>::max() || trade.quantity > std::numeric_limits<Quantity>::max() - bar.volume) return invalid();
            bar.high = std::max(bar.high, trade.price); bar.low = std::min(bar.low, trade.price); bar.close = trade.price;
            bar.volume += trade.quantity; ++bar.trade_count;
        }
    }
    const auto same_trade = [](const InstrumentTrade& a, const InstrumentTrade& b) {
        return a.instrument_id == b.instrument_id && a.trade == b.trade && a.buyer_account_id == b.buyer_account_id &&
            a.seller_account_id == b.seller_account_id && a.buyer_participant_id == b.buyer_participant_id &&
            a.seller_participant_id == b.seller_participant_id && a.buyer_fee_minor == b.buyer_fee_minor &&
            a.fee_recipient_participant_id == b.fee_recipient_participant_id;
    };
    if (image.trades.size() != expected_trades.size() || image.bars.size() != expected_bars.size() || image.totals.size() != expected_totals.size() ||
        image.trades_truncated != expected_trade_truncation || image.bars_truncated != expected_bar_truncation) return invalid();
    for (const auto& [instrument, expected] : expected_trades) {
        const auto found = image.trades.find(instrument);
        if (found == image.trades.end() || found->second.size() != expected.size() ||
            !std::equal(expected.begin(), expected.end(), found->second.begin(), same_trade)) return invalid();
    }
    for (const auto& [instrument, expected] : expected_bars) {
        const auto found = image.bars.find(instrument);
        if (found == image.bars.end() || found->second.size() != expected.size()) return invalid();
        const auto same_bar = [](const TradeBar& a, const TradeBar& b) {
            return a.start_ns == b.start_ns && a.open == b.open && a.high == b.high && a.low == b.low && a.close == b.close && a.volume == b.volume && a.trade_count == b.trade_count;
        };
        if (!std::equal(expected.begin(), expected.end(), found->second.begin(), same_bar)) return invalid();
    }
    for (const auto& [instrument, expected] : expected_totals) {
        const auto found = image.totals.find(instrument);
        if (found == image.totals.end() || found->second.execution_count != expected.execution_count || found->second.volume != expected.volume ||
            found->second.notional_minor != expected.notional_minor || found->second.buyer_fees_minor != expected.buyer_fees_minor) return invalid();
    }
    if (!through(image.completed_periods)) return invalid();
    for (const auto& [id, expected] : ledger.value().accounts()) {
        const auto found = state.world.accounts().find(id);
        if (found == state.world.accounts().end() || found->second.cash != expected.cash || found->second.asset_quantity != expected.asset_quantity ||
            found->second.additional_assets.size() != expected.additional_assets.size()) return invalid();
        for (const auto& [instrument, position] : expected.additional_assets) {
            const auto actual = found->second.additional_assets.find(instrument);
            if (actual == found->second.additional_assets.end() || actual->second.quantity != position.quantity) return invalid();
        }
    }
    for (const auto& [trade_id, execution] : executions) {
        const auto order_id = execution.trade.aggressor_order_id;
        const auto* receipt = state.receipt(order_id);
        const auto& trades = receipt->result.trades;
        const auto item = std::lower_bound(trades.begin(), trades.end(), trade_id,
            [](const auto& trade, TradeId id) { return trade.trade.trade_id < id; });
        if (item == trades.end() || item->trade.trade_id != trade_id) return invalid();
        state.index_execution(execution.instrument_id, trade_id, order_id, static_cast<std::size_t>(item - trades.begin()),
            state.receipt(execution.trade.buy_order_id)->participant, state.receipt(execution.trade.sell_order_id)->participant);
    }
    state.trades = image.trades; state.totals = image.totals; state.trades_truncated = image.trades_truncated;
    state.bars = image.bars; state.bars_truncated = image.bars_truncated;
    if (!consistent(state)) return invalid();
    state_.swap(candidate.state_);
    return Result::success();
}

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
                receipt->instrument_id != instrument || receipt->participant != working->second.participant ||
                receipt->side != working->second.side || receipt->price != working->second.limit ||
                receipt->quantity != order.initial_quantity || receipt->result.order_id != order.id ||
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
    return apply_order(Boundary::Single, instrument, participant, id, side, limit, quantity,
        virtual_time_ns, accepted_revision, autonomous, immediate);
}

common::Result<AdvancedOrderResult> ExchangeWorld::apply_order(Boundary boundary, std::uint64_t instrument,
    std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns,
    std::uint64_t accepted_revision, bool autonomous, bool immediate) {
    using Result = common::Result<AdvancedOrderResult>;
    const auto checked = reservation_for_submission(instrument, participant, id, side, limit, quantity);
    if (!checked) return Result::failure(checked.error());
    const auto& genesis = state_->world.genesis();
    auto copy = boundary == Boundary::Single ? std::make_unique<State>(*state_) : nullptr;
    auto* staged = copy ? copy.get() : state_.get();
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
    for (std::size_t i = 0; i < result.trades.size(); ++i) {
        const auto& trade = result.trades[i].trade;
        staged->index_execution(instrument, trade.trade_id, id, i,
            staged->receipt(trade.buy_order_id)->participant, staged->receipt(trade.sell_order_id)->participant);
    }
    if (!consistent(*staged))
        return Result::failure(error("Post-trade invariant failed"));
    if (copy) state_.swap(copy);
    return Result::success(std::move(result));
}

ExchangeWorld::Preview ExchangeWorld::preview_limit(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price limit, Quantity quantity, TimestampNs time,
    std::uint64_t revision, bool autonomous) const {
    // Reject stale or unaffordable instructions before cloning the exchange.
    // The unpublished transaction still validates its own reservation.
    const auto checked = validate_submission(instrument,participant,id,side,limit,quantity);
    if (!checked) return Preview::failure(checked.error());
    auto candidate = std::make_unique<ExchangeWorld>(*this);
    const auto result = candidate->apply_order(Boundary::Cycle, instrument, participant, id,
        side, limit, quantity, time, revision, autonomous, false);
    if (!result) return Preview::failure(result.error());
    return Preview::success(std::move(candidate));
}

ExchangeWorld::Preview ExchangeWorld::preview_cancel(std::uint64_t participant, OrderId id) const {
    if (!can_cancel(participant, id))
        return Preview::failure(error("Order not owned or not working"));
    auto candidate = std::make_unique<ExchangeWorld>(*this);
    const auto result = candidate->apply_cancel(Boundary::Cycle, participant, id);
    if (!result) return Preview::failure(result.error());
    return Preview::success(std::move(candidate));
}

common::Result<void> ExchangeWorld::cancel(std::uint64_t participant, OrderId id) {
    return apply_cancel(Boundary::Single, participant, id);
}

common::Result<void> ExchangeWorld::apply_cancel(Boundary boundary, std::uint64_t participant, OrderId id) {
    if (!can_cancel(participant, id))
        return common::Result<void>::failure(error("Order not owned or not working"));
    auto copy = boundary == Boundary::Single ? std::make_unique<State>(*state_) : nullptr;
    auto* staged = copy ? copy.get() : state_.get();
    const auto reservation = staged->world.reservations().at(id);
    if (!staged->engine.cancel_order(reservation.instrument_id, id).success ||
        !staged->world.release(id, reservation.cash, reservation.assets))
        return common::Result<void>::failure(error("Cancellation failed"));
    if (!staged->update_receipt(id, 0, true)) return common::Result<void>::failure(error("Order lifecycle update failed"));
    staged->working.erase(id);
    if (!consistent(*staged))
        return common::Result<void>::failure(error("Cancellation invariant failed"));
    if (copy) state_.swap(copy);
    return common::Result<void>::success();
}
} // namespace basalt::economy
