#pragma once

#include "basalt/economy/world.hpp"
#include "basalt/economy/operations.hpp"
#include "basalt/core/multi_instrument_engine.hpp"
#include <memory>
#include <optional>
#include <array>
#include <deque>
#include <set>

namespace basalt::economy {

struct TradeBar {
    TimestampNs start_ns{};
    Price open{}, high{}, low{}, close{};
    Quantity volume{};
    std::uint64_t trade_count{};
};
struct MarketTotals {
    std::optional<std::uint64_t> execution_count{0};
    std::optional<std::uint64_t> volume{0};
    std::optional<std::uint64_t> notional_minor{0};
    std::optional<std::uint64_t> buyer_fees_minor{0};
};
struct OrderReceipt {
    std::uint64_t participant{};
    Side side{Side::Buy};
    Price price{};
    Quantity quantity{};
    AdvancedOrderResult result;
    std::uint64_t instrument_id{};
    Quantity cumulative_filled{};
    OrderStatus current_status{OrderStatus::New};
    std::uint64_t accepted_revision{};
    bool autonomous{};
    bool immediate{};
    std::uint64_t cumulative_buyer_fee_minor{};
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
    std::uint64_t instrument_id{};
    bool autonomous{};
};

struct ExecutionPage {
    std::vector<InstrumentTrade> executions;
    std::optional<TradeId> next_after;
};

// Complete in-memory exchange image, including bounded retained history.
// Persistent image codecs validate consistency but do not authenticate origin.
struct ExchangeState {
    std::uint32_t version{1};
    WorldState ownership;
    // Settled ownership at exchange creation; reservations must be empty.
    std::map<std::uint64_t, Account> opening_accounts;
    MultiInstrumentState engine;
    std::map<OrderId, OrderReceipt> receipts;
    std::map<std::uint64_t, std::deque<InstrumentTrade>> trades;
    std::map<std::uint64_t, MarketTotals> totals;
    std::set<std::uint64_t> trades_truncated;
    std::map<std::uint64_t, std::deque<TradeBar>> bars;
    std::set<std::uint64_t> bars_truncated;
    std::uint64_t completed_periods{};
};

// A single-threaded command boundary. Callers must serialize access.
class ExchangeWorld {
public:
    static constexpr std::size_t accepted_order_capacity = 100'000;
    static constexpr std::size_t book_depth_limit = 20;
    explicit ExchangeWorld(World world);
    ExchangeWorld(const ExchangeWorld& other);
    void swap(ExchangeWorld& other) noexcept { state_.swap(other.state_); }
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns = 0,
        std::uint64_t accepted_revision = 0, bool autonomous = false);
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_instrument(std::uint64_t instrument,
        std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity, TimestampNs virtual_time_ns = 0,
        std::uint64_t accepted_revision = 0, bool autonomous = false, bool immediate = false);
    [[nodiscard]] common::Result<void> validate_submission(std::uint64_t instrument,
        std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity) const;
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id);
    // Preview a complete validated result for callers that must also prepare
    // non-financial state before swapping. No failed preview escapes.
    using Preview = common::Result<std::unique_ptr<ExchangeWorld>>;
    [[nodiscard]] Preview preview_limit(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity, TimestampNs time,
        std::uint64_t revision, bool autonomous) const;
    [[nodiscard]] Preview preview_cancel(std::uint64_t participant, OrderId id) const;
    [[nodiscard]] const World& ownership() const noexcept;
    [[nodiscard]] BookSnapshot book() const;
    [[nodiscard]] BookSnapshot book(std::uint64_t instrument) const;
    [[nodiscard]] BestPrices best_prices(std::uint64_t instrument) const;
    // Most recent committed executions, oldest first; capped at 1000.
    [[nodiscard]] std::vector<InstrumentTrade> recent_trades() const;
    [[nodiscard]] std::vector<InstrumentTrade> recent_trades(std::uint64_t instrument) const;
    // Complete receipt-backed history, ordered by global trade ID. The caller
    // supplies a bounded nonzero limit and serializes access to this exchange.
    [[nodiscard]] ExecutionPage execution_history(std::uint64_t instrument, TradeId after, std::size_t limit) const;
    // Descending trade IDs; an absent cursor starts at the most recent trade.
    [[nodiscard]] ExecutionPage execution_history_reverse(std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const;
    [[nodiscard]] ExecutionPage participant_execution_history_reverse(std::uint64_t participant, std::uint64_t instrument,
        std::optional<TradeId> before, std::size_t limit) const;
    // Latest and previous committed trade prices, without copying retained history.
    [[nodiscard]] std::array<std::optional<Price>, 2> recent_trade_prices(std::uint64_t instrument) const noexcept;
    // All committed executions since genesis, including those outside retention.
    // A null field means its exact unsigned 64-bit total overflowed.
    [[nodiscard]] MarketTotals market_totals(std::uint64_t instrument) const noexcept;
    [[nodiscard]] bool trades_truncated() const noexcept;
    [[nodiscard]] bool trades_truncated(std::uint64_t instrument) const noexcept;
    [[nodiscard]] std::vector<TradeBar> bars() const;
    [[nodiscard]] std::vector<TradeBar> bars(std::uint64_t instrument) const;
    [[nodiscard]] bool bars_truncated() const noexcept;
    [[nodiscard]] bool bars_truncated(std::uint64_t instrument) const noexcept;
    [[nodiscard]] const OrderReceipt* receipt(OrderId id) const noexcept;
    [[nodiscard]] bool can_cancel(std::uint64_t participant, OrderId id) const noexcept;
    [[nodiscard]] std::size_t accepted_order_count() const noexcept;
    [[nodiscard]] std::vector<WorkingOrderView> working_orders() const;
    [[nodiscard]] std::vector<OrderId> working_order_ids(std::uint64_t participant) const;
    [[nodiscard]] std::map<std::uint64_t, std::vector<OrderId>> working_order_ids_by_participant() const;
    [[nodiscard]] bool verify_invariants() const;
    [[nodiscard]] ExchangeState capture_state() const;
    [[nodiscard]] const Operations& operations() const noexcept { return state_->operations; }
    [[nodiscard]] common::Result<void> close_operations() {
        return close_period(state_->world, state_->operations);
    }
    // The live exchange remains unchanged on validation failure.
    [[nodiscard]] common::Result<void> restore_state(const ExchangeState& image);
private:
    // Cycle is restricted to unpublished copies. Both the runtime and the
    // preview methods discard the entire candidate on the first failure.
    friend class WorldRuntime;
    enum class Boundary { Single, Cycle };
    [[nodiscard]] common::Result<AdvancedOrderResult> apply_order(Boundary boundary, std::uint64_t instrument,
        std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity,
        TimestampNs time, std::uint64_t revision, bool autonomous, bool immediate);
    [[nodiscard]] common::Result<void> apply_cancel(Boundary boundary, std::uint64_t participant, OrderId id);
    struct WorkingOrder { std::uint64_t participant; Side side; Price limit; Quantity remaining; std::uint64_t instrument; };
    struct State {
        explicit State(World value) : world(std::move(value)), opening_accounts(std::make_shared<const std::map<std::uint64_t, Account>>(world.accounts())) {}
        State(const State&) = default;
        World world;
        Operations operations{};
        std::shared_ptr<const std::map<std::uint64_t, Account>> opening_accounts;
        MultiInstrumentEngine engine;
        std::map<OrderId, WorkingOrder> working;
        using ReceiptMap = std::map<OrderId, OrderReceipt>;
        static constexpr std::size_t receipt_shards = 256;
        std::array<std::shared_ptr<ReceiptMap>, receipt_shards> receipts{};
        std::size_t receipt_count{};
        [[nodiscard]] static std::size_t receipt_shard(OrderId id) noexcept;
        [[nodiscard]] const OrderReceipt* receipt(OrderId id) const noexcept;
        [[nodiscard]] ReceiptMap& writable_receipts(OrderId id);
        void record_receipt(OrderId id, OrderReceipt receipt);
        bool update_receipt(OrderId id, Quantity fill, bool cancelled, std::uint64_t buyer_fee = 0);
        // Derived from immutable receipt executions; chunks are shared by
        // staged worlds and copied only when their tail is extended.
        struct ExecutionRef { TradeId trade_id; OrderId order_id; std::size_t offset; };
        using ExecutionChunk = std::vector<ExecutionRef>;
        static constexpr std::size_t execution_chunk_size = 256;
        std::map<std::uint64_t, std::vector<std::shared_ptr<ExecutionChunk>>> execution_index;
        using ParticipantExecutionMap = std::map<std::pair<std::uint64_t, std::uint64_t>, std::vector<std::shared_ptr<ExecutionChunk>>>;
        std::array<std::shared_ptr<ParticipantExecutionMap>, receipt_shards> participant_execution_index{};
        [[nodiscard]] static std::size_t participant_index_shard(std::uint64_t participant, std::uint64_t instrument) noexcept;
        [[nodiscard]] ParticipantExecutionMap& writable_participant_index(std::uint64_t participant, std::uint64_t instrument);
        static void append_execution(std::vector<std::shared_ptr<ExecutionChunk>>&, ExecutionRef);
        void index_execution(std::uint64_t instrument, TradeId trade, OrderId order, std::size_t offset,
            std::uint64_t buyer, std::uint64_t seller);
        [[nodiscard]] ExecutionPage reverse_executions(const std::vector<std::shared_ptr<ExecutionChunk>>&,
            std::optional<TradeId>, std::size_t) const;
        std::map<std::uint64_t, std::deque<InstrumentTrade>> trades;
        std::map<std::uint64_t, MarketTotals> totals;
        std::set<std::uint64_t> trades_truncated;
        std::map<std::uint64_t, std::deque<TradeBar>> bars;
        std::set<std::uint64_t> bars_truncated;
    };
    [[nodiscard]] static bool consistent(const State& state);
    [[nodiscard]] common::Result<Reservation> reservation_for_submission(std::uint64_t instrument,
        std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity) const;
    std::unique_ptr<State> state_;
};

} // namespace basalt::economy
