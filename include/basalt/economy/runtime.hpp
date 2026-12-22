#pragma once

#include "basalt/economy/exchange_world.hpp"
#include "basalt/economy/participant_strategy.hpp"
#include "basalt/economy/mandate.hpp"
#include <limits>
#include <algorithm>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

namespace basalt::economy {

// Ephemeral local research data. No callback into the world and no
// externally supplied quotes or participant inputs.
struct ObservedOrder {
    std::uint64_t participant{};
    Side side{};
    Price limit{};
    BestPrices before;
    AdvancedOrderResult result;
};
struct CycleTrace {
    std::vector<OrderId> cancelled;
    std::vector<ObservedOrder> submitted;
};

enum class WorldCommandKind { Submit, Cancel, Step, SubmitProtected };
struct WorldCommand {
    WorldCommandKind kind{};
    std::uint64_t participant{};
    OrderId id{};
    Side side{Side::Buy};
    Price price{};
    Quantity quantity{};
    std::uint64_t instrument_id{};
    std::uint64_t repeat{1}; // Only step commands may represent consecutive transitions.
};
// Coherent image of a world at a single revision.
struct RuntimeStateImage {
    std::uint32_t version{1};
    std::uint64_t revision{};
    std::int64_t virtual_time_ns{};
    ExchangeState exchange;
};
struct WorldJournal {
    GenesisConfig genesis;
    std::vector<WorldCommand> commands;
    // When present, commands are only the tail after this base. Consumers must
    // retain it when persisting or replaying the journal.
    std::shared_ptr<const RuntimeStateImage> base{};
};
struct AcceptedOrder {
    WorldCommand command;
    std::uint64_t accepted_revision{};
    bool autonomous{};
    Quantity cumulative_filled{};
    OrderStatus current_status{OrderStatus::New};
    std::uint64_t observed_revision{};
    bool self_trade_prevented{};
    std::uint64_t cumulative_buyer_fee_minor{};
    bool storage_uncertain{};
};

struct InstrumentSnapshot {
    BookSnapshot book;
    std::vector<InstrumentTrade> trades;
    bool trades_truncated{};
    std::vector<TradeBar> bars;
    bool bars_truncated{};
    MarketTotals market_totals{};
};

struct RuntimeSnapshot {
    GenesisConfig genesis;
    std::uint64_t revision{};
    std::int64_t virtual_time_ns{};
    std::map<std::uint64_t, Account> accounts;
    BookSnapshot book;
    std::vector<WorkingOrderView> working_orders;
    std::vector<InstrumentTrade> trades;
    bool trades_truncated{};
    std::vector<TradeBar> bars;
    bool bars_truncated{};
    bool running{};
    unsigned speed{1};
    std::string pacing_error;
    std::map<std::uint64_t, InstrumentSnapshot> additional_markets{};
    std::size_t accepted_order_count{};
    std::size_t accepted_order_capacity{};
    std::uint64_t command_capacity{};
    std::size_t journal_entry_count{};
    std::size_t journal_entry_capacity{};
    std::string pacing_error_message{};
    MarketTotals market_totals{};
    std::uint64_t pacing_generation{};
    bool storage_uncertain{};
    Operations operations{};
};

struct RuntimeStatus {
    std::string world_id;
    std::string scenario_name;
    std::uint64_t seed{};
    std::uint64_t primary_instrument_id{};
    std::uint64_t revision{};
    std::int64_t virtual_time_ns{};
    std::size_t participant_count{};
    std::size_t instrument_count{};
    std::size_t accepted_order_count{};
    std::size_t accepted_order_capacity{};
    std::uint64_t command_capacity{};
    bool durable{};
    bool running{};
    unsigned speed{1};
    std::string pacing_error;
    bool playback_supported{};
    std::optional<std::uint64_t> observed_speed_milli;
    std::size_t journal_entry_count{};
    std::size_t journal_entry_capacity{};
    std::string pacing_error_message{};
    std::uint64_t pacing_generation{};
    bool storage_uncertain{};
};

struct RuntimeGenesisSnapshot {
    GenesisConfig genesis;
    std::uint64_t revision{};
    bool storage_uncertain{};
};

struct RuntimeIntegrity {
    std::string world_id;
    std::uint64_t revision{};
    bool ledger_ok{};
    bool exchange_ok{};
    bool storage_uncertain{};
};

struct CheckpointExport {
    std::string bytes;
    std::uint64_t revision{};
    bool storage_uncertain{};
};

struct RuntimeExecutionPage {
    std::string world_id;
    std::uint64_t revision{};
    std::int64_t virtual_time_ns{};
    bool storage_uncertain{};
    ExecutionPage page;
};

class SandboxRuntime {
public:
    virtual ~SandboxRuntime() = default;
    [[nodiscard]] virtual common::Result<AdvancedOrderResult> submit(std::uint64_t, OrderId, Side, Price, Quantity) = 0;
    [[nodiscard]] virtual common::Result<AdvancedOrderResult> submit_instrument(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) = 0;
    [[nodiscard]] virtual common::Result<AdvancedOrderResult> submit_protected(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) {
        return common::Result<AdvancedOrderResult>::failure({"PROTECTED_ORDER_UNAVAILABLE", "Protected orders are unavailable in this runtime"});
    }
    [[nodiscard]] virtual common::Result<void> cancel(std::uint64_t, OrderId) = 0;
    [[nodiscard]] virtual common::Result<void> step() = 0;
    [[nodiscard]] virtual common::Result<void> step_if_revision(std::uint64_t) {
        return common::Result<void>::failure({"REVISION_PRECONDITION_UNAVAILABLE", "Conditional stepping is unavailable in this runtime"});
    }
    [[nodiscard]] virtual common::Result<void> compact_checkpoint() {
        return common::Result<void>::failure({"COMPACTION_UNAVAILABLE", "Checkpoint compaction is unavailable in this runtime"});
    }
    [[nodiscard]] virtual common::Result<CheckpointExport> export_checkpoint() const {
        return common::Result<CheckpointExport>::failure({"CHECKPOINT_EXPORT_UNAVAILABLE", "Checkpoint export is unavailable in this runtime"});
    }
    [[nodiscard]] virtual RuntimeGenesisSnapshot genesis_snapshot() const {
        auto state = snapshot();
        return {std::move(state.genesis), state.revision, state.storage_uncertain};
    }
    [[nodiscard]] virtual RuntimeSnapshot snapshot() const = 0;
    [[nodiscard]] virtual RuntimeStatus status() const = 0;
    [[nodiscard]] virtual RuntimeIntegrity integrity() const = 0;
    [[nodiscard]] virtual std::optional<AcceptedOrder> accepted_order(std::uint64_t, OrderId) const = 0;
    [[nodiscard]] virtual common::Result<RuntimeExecutionPage> execution_history(std::uint64_t, TradeId, std::size_t) const {
        return common::Result<RuntimeExecutionPage>::failure({"HISTORY_UNAVAILABLE", "Execution history is unavailable"});
    }
    [[nodiscard]] virtual common::Result<RuntimeExecutionPage> execution_history_reverse(std::uint64_t, std::optional<TradeId>, std::size_t) const {
        return common::Result<RuntimeExecutionPage>::failure({"HISTORY_UNAVAILABLE", "Execution history is unavailable"});
    }
    [[nodiscard]] virtual common::Result<RuntimeExecutionPage> participant_execution_history_reverse(std::uint64_t, std::uint64_t, std::optional<TradeId>, std::size_t) const {
        return common::Result<RuntimeExecutionPage>::failure({"HISTORY_UNAVAILABLE", "Participant execution history is unavailable"});
    }
    [[nodiscard]] virtual bool durable() const noexcept = 0;
    [[nodiscard]] virtual bool conditional_step_supported() const noexcept { return false; }
    [[nodiscard]] virtual bool checkpoint_compaction_supported() const noexcept { return false; }
    [[nodiscard]] virtual bool automatic_checkpoint_rollover_supported() const noexcept { return false; }
    [[nodiscard]] virtual bool checkpoint_export_supported() const noexcept { return false; }
    [[nodiscard]] virtual bool reverse_execution_history_supported() const noexcept { return false; }
    [[nodiscard]] virtual bool indexed_participant_history_supported() const noexcept { return false; }
    [[nodiscard]] virtual common::Result<void> play(unsigned) { return common::Result<void>::failure({"PACING_UNAVAILABLE", "Automatic pacing is unavailable"}); }
    [[nodiscard]] virtual common::Result<void> pause() { return common::Result<void>::failure({"PACING_UNAVAILABLE", "Automatic pacing is unavailable"}); }
};

// Owns one world; commands and value snapshots share a single serialization boundary.
class WorldRuntime : public SandboxRuntime {
    [[nodiscard]] std::uint64_t command_capacity_locked() const noexcept {
        const auto base = base_image_ ? base_image_->revision : 0;
        return base + std::min<std::uint64_t>(max_commands, max_revision - base);
    }
    [[nodiscard]] common::Result<void> validate_new_order_capacity_locked() const {
        if (revision_ >= command_capacity_locked()) return common::Result<void>::failure({"JOURNAL_FULL", "World transition limit reached"});
        if (journal_.size() >= max_journal_entries) return common::Result<void>::failure({"JOURNAL_FULL", "World journal entry limit reached"});
        return common::Result<void>::success();
    }
    [[nodiscard]] common::Result<std::int64_t> validate_step_locked() const {
        using Result = common::Result<std::int64_t>;
        if (revision_ >= command_capacity_locked()) return Result::failure({"JOURNAL_FULL", "World transition limit reached"});
        if (journal_.size() >= max_journal_entries && (journal_.empty() || journal_.back().kind != WorldCommandKind::Step))
            return Result::failure({"JOURNAL_FULL", "World journal entry limit reached"});
        return common::checked_add(virtual_time_ns_, 1'000'000'000LL);
    }
    [[nodiscard]] common::Result<void> validate_cancel_locked(std::uint64_t participant, OrderId id) const {
        if (revision_ >= command_capacity_locked()) return common::Result<void>::failure({"JOURNAL_FULL", "World transition limit reached"});
        if (journal_.size() >= max_journal_entries) return common::Result<void>::failure({"JOURNAL_FULL", "World journal entry limit reached"});
        if (!exchange_.can_cancel(participant, id)) return common::Result<void>::failure({"ORDER_REJECTED", "Order not owned or not working"});
        return common::Result<void>::success();
    }
    [[nodiscard]] bool cancel_already_applied_locked(std::uint64_t participant, OrderId id) const noexcept {
        const auto* receipt = exchange_.receipt(id);
        // Scheduler replacement only cancels autonomous orders. Protected orders
        // and self-trade prevention can cancel at admission without a user cancel.
        return receipt && receipt->participant == participant && !receipt->autonomous && !receipt->immediate &&
            receipt->current_status == OrderStatus::Cancelled && receipt->result.stp_cancellations.empty();
    }
    [[nodiscard]] std::optional<common::Result<AdvancedOrderResult>> existing_order_locked(
        std::uint64_t instrument, std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity, bool immediate) const {
        if (instrument == 0) instrument = exchange_.ownership().genesis().instrument_id;
        const auto* receipt = exchange_.receipt(id);
        if (!receipt) return std::nullopt;
        if (receipt->instrument_id != instrument || receipt->participant != participant || receipt->side != side || receipt->price != limit || receipt->quantity != quantity || receipt->immediate != immediate)
            return common::Result<AdvancedOrderResult>::failure({"ORDER_REJECTED", "Order ID was already used with different parameters"});
        return common::Result<AdvancedOrderResult>::success(receipt->result);
    }
public:
    static constexpr std::size_t max_commands = 100'000;
    // Leaves deterministic autonomous order-ID allocation below its subtraction bound.
    static constexpr std::uint64_t max_revision = 899'000'000'000ULL;
    static constexpr std::size_t max_journal_entries = 20'000;
    explicit WorldRuntime(World world) : exchange_(std::move(world)), virtual_time_ns_(exchange_.ownership().genesis().start_time_ns) {
        journal_.reserve(max_journal_entries);
    }
    WorldRuntime(const WorldRuntime&) = delete;
    WorldRuntime& operator=(const WorldRuntime&) = delete;

    // Durable callers hold their serialization lock across this check and staging.
    [[nodiscard]] common::Result<void> validate_cancel(std::uint64_t participant, OrderId id) const {
        std::lock_guard lock(mutex_);
        return validate_cancel_locked(participant, id);
    }
    [[nodiscard]] bool cancel_already_applied(std::uint64_t participant, OrderId id) const {
        std::lock_guard lock(mutex_);
        return cancel_already_applied_locked(participant, id);
    }
    // Capacity-independent checks let durable callers reject invalid commands
    // before preparing a potentially large checkpoint rollover.
    [[nodiscard]] common::Result<void> validate_cancel_ownership(std::uint64_t participant, OrderId id) const {
        std::lock_guard lock(mutex_);
        if (!exchange_.can_cancel(participant, id)) return common::Result<void>::failure({"ORDER_REJECTED", "Order not owned or not working"});
        return common::Result<void>::success();
    }
    [[nodiscard]] common::Result<void> validate_order_ownership(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) const {
        std::lock_guard lock(mutex_);
        if (instrument == 0) instrument = exchange_.ownership().genesis().instrument_id;
        return exchange_.validate_submission(instrument, participant, id, side, limit, quantity);
    }

    // These preflights do not admit a command; callers must still execute it.
    [[nodiscard]] common::Result<void> validate_new_order_capacity() const {
        std::lock_guard lock(mutex_);
        return validate_new_order_capacity_locked();
    }
    [[nodiscard]] common::Result<void> validate_new_order(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) const {
        std::lock_guard lock(mutex_);
        const auto capacity = validate_new_order_capacity_locked();
        if (!capacity) return capacity;
        if (instrument == 0) instrument = exchange_.ownership().genesis().instrument_id;
        return exchange_.validate_submission(instrument, participant, id, side, limit, quantity);
    }
    [[nodiscard]] common::Result<std::int64_t> validate_step() const {
        std::lock_guard lock(mutex_);
        return validate_step_locked();
    }

    // Resolve an already accepted command without cloning or mutating the world.
    [[nodiscard]] std::optional<common::Result<AdvancedOrderResult>> existing_order(
        std::uint64_t instrument, std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity, bool immediate) const {
        std::lock_guard lock(mutex_);
        return existing_order_locked(instrument, participant, id, side, limit, quantity, immediate);
    }

    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) override {
        return submit_instrument(0, participant, id, side, limit, quantity);
    }
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_instrument(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) override {
        return submit_instrument_kind(instrument, participant, id, side, limit, quantity, false);
    }
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_protected(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price protection, Quantity quantity) override {
        return submit_instrument_kind(instrument, participant, id, side, protection, quantity, true);
    }
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_instrument_kind(std::uint64_t instrument, std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity, bool immediate) {
        std::lock_guard lock(mutex_);
        if (instrument == 0) instrument = exchange_.ownership().genesis().instrument_id;
        if (auto existing = existing_order_locked(instrument, participant, id, side, limit, quantity, immediate)) return std::move(*existing);
        const auto capacity = validate_new_order_capacity_locked();
        if (!capacity) return common::Result<AdvancedOrderResult>::failure(capacity.error());
        auto result = exchange_.submit_instrument(instrument, participant, id, side, limit, quantity, static_cast<TimestampNs>(virtual_time_ns_), revision_ + 1, false, immediate);
        if (result) { journal_.push_back({immediate ? WorldCommandKind::SubmitProtected : WorldCommandKind::Submit, participant, id, side, limit, quantity,
            instrument == exchange_.ownership().genesis().instrument_id ? 0 : instrument}); ++revision_; }
        return result;
    }
    // One step is one virtual second and, if configured, one deterministic participant cycle.
    [[nodiscard]] common::Result<void> step() override { return step_impl(std::nullopt); }
    [[nodiscard]] common::Result<void> step_if_revision(std::uint64_t expected) override { return step_impl(expected); }
    [[nodiscard]] bool conditional_step_supported() const noexcept override { return true; }
    [[nodiscard]] common::Result<void> step_impl(std::optional<std::uint64_t> expected, CycleTrace* trace = nullptr) {
        std::lock_guard lock(mutex_);
        CycleTrace pending;
        if (expected && *expected != revision_) return common::Result<void>::failure({"REVISION_MISMATCH", "World revision changed; refresh before stepping"});
        const auto next = validate_step_locked();
        if (!next) return common::Result<void>::failure(next.error());
        const auto& genesis = exchange_.ownership().genesis();
        if (genesis.autonomous_demo && genesis.participant_model_version >= 3) {
            std::optional<ExchangeWorld> staged_cycle;
            const auto step_number = static_cast<std::uint64_t>((next.value() - genesis.start_time_ns) / 1'000'000'000LL);
            OrderId candidate = 9'000'000'000'000'000ULL - revision_ * 10001;
            // A cycle visits each participant once. No participant can create an
            // order on another's behalf, so group the initial working IDs once.
            // Earlier participants may fill them; recheck liveness before use.
            std::map<std::uint64_t, std::vector<OrderId>> initial_orders;
            const std::vector<OrderId> empty_orders;
            if (genesis.version >= 7 && step_number % genesis.economy.period_steps == 0) {
                initial_orders = exchange_.working_order_ids_by_participant();
                staged_cycle.emplace(exchange_);
                auto result = staged_cycle->close_operations();
                if (!result) return result;
            }
            for (const auto& participant : genesis.participants) {
                const auto& x = genesis.economy.trial;
                const bool withdrawn = participant.strategy == ParticipantStrategy::MarketMaker &&
                    step_number >= x.pause_step && step_number - x.pause_step < x.pause_steps;
                // Withdraw live maker quotes immediately on entry, even off cadence.
                if (withdrawn ? step_number != x.pause_step :
                    step_number % participant.interval_steps != participant.phase) continue;
                if (!staged_cycle) {
                    initial_orders = exchange_.working_order_ids_by_participant();
                    staged_cycle.emplace(exchange_);
                }
                auto& staged = *staged_cycle;
                // Only replace orders created by the scheduler, never manually submitted orders.
                const auto found_orders = initial_orders.find(participant.participant_id);
                const auto& participant_orders = found_orders == initial_orders.end() ? empty_orders : found_orders->second;
                for (const auto id : participant_orders) {
                    const auto* existing = staged.receipt(id);
                    if (!existing || !existing->autonomous || !staged.can_cancel(participant.participant_id, id))
                        continue;
                    if (!staged.apply_cancel(ExchangeWorld::Boundary::Cycle, participant.participant_id, id))
                        return common::Result<void>::failure({"PARTICIPANT_CYCLE", "Participant order replacement failed"});
                    if (trace) pending.cancelled.push_back(id);
                }
                if (withdrawn) continue;
                const auto instrument = participant.instrument_id == 0 ? genesis.instrument_id : participant.instrument_id;
                const bool primary = instrument == genesis.instrument_id;
                Price tick = genesis.tick_size;
                if (!primary) for (const auto& item : genesis.additional_instruments)
                    if (item.instrument_id == instrument) { tick = item.tick_size; break; }
                auto effective = participant;
                if (genesis.version >= 7)
                    adjust_reference(effective, earnings_at(genesis, staged.operations(), participant, step_number), tick);
                if (genesis.participant_model_version >= 9) {
                    std::int64_t reference = effective.reference_ticks;
                    std::uint32_t cadence = 1;
                    for (const auto& event : genesis.events) {
                        if (event.instrument_id != instrument || step_number < event.start_step ||
                            step_number - event.start_step >= event.duration_steps) continue;
                        reference += event.reference_delta_ticks;
                        cadence = std::max(cadence, event.cadence_multiplier);
                        if (event.jitter_ticks != 0) {
                            std::uint64_t z = genesis.seed ^ participant.participant_id ^ event.event_id ^
                                (step_number * 0x9e3779b97f4a7c15ULL);
                            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
                            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
                            z ^= z >> 31;
                            reference += static_cast<std::int64_t>(z % (2 * event.jitter_ticks + 1)) - event.jitter_ticks;
                        }
                    }
                    // On skipped scheduled decisions, existing autonomous quotes were
                    // cancelled above; manual orders remain untouched.
                    const auto slot = (step_number - participant.phase) / participant.interval_steps;
                    if (slot % cadence != 0) continue;
                    const auto max_ticks = std::min<std::int64_t>(UINT32_MAX, MAX_ORDER_PRICE / tick - 2);
                    effective.reference_ticks = static_cast<std::uint32_t>(std::clamp(reference, std::int64_t{3}, max_ticks));
                }
                const auto& account = staged.ownership().accounts().at(participant.participant_id);
                const auto available_assets = primary ? account.available_assets() :
                    account.additional_assets.at(instrument).quantity - account.additional_assets.at(instrument).reserved;
                const auto total_assets = primary ? account.asset_quantity : account.additional_assets.at(instrument).quantity;
                std::uint64_t pending_buys = 0;
                if (genesis.participant_model_version >= 10 && total_assets < participant.inventory_limit) {
                    const auto remaining_room = participant.inventory_limit - total_assets;
                    for (const auto id : participant_orders) {
                        const auto* order = staged.receipt(id);
                        if (!order || !staged.can_cancel(participant.participant_id, id) || order->instrument_id != instrument || order->side != Side::Buy) continue;
                        const auto remaining = order->quantity - order->cumulative_filled;
                        if (remaining >= remaining_room - pending_buys) { pending_buys = remaining_room; break; }
                        pending_buys += remaining;
                    }
                }
                const auto trade_prices = staged.recent_trade_prices(instrument);
                const auto quotes = staged.best_prices(instrument);
                const auto available_cash = account.available_cash();
                const auto bps = static_cast<std::int64_t>(participant.mandate.risk_bps);
                const auto budget = genesis.version >= 7 ?
                    (available_cash / 10000) * bps + ((available_cash % 10000) * bps) / 10000 : available_cash;
                const ParticipantObservation observation{participant.participant_id, genesis.seed, step_number,
                    budget, available_assets, total_assets, tick,
                    trade_prices[0],
                    quotes.bid, quotes.ask,
                    trade_prices[1], genesis.buyer_fee_bps, pending_buys};
                std::array<std::optional<ParticipantDecision>, 2> decisions{};
                if (participant.strategy == ParticipantStrategy::MarketMaker)
                    decisions = decide_market_maker(effective, observation);
                else if (participant.strategy == ParticipantStrategy::Value)
                    decisions[0] = decide_value(effective, observation);
                else if (participant.strategy == ParticipantStrategy::Momentum)
                    decisions[0] = decide_momentum(effective, observation);
                else if (participant.strategy == ParticipantStrategy::MeanReversion)
                    decisions[0] = decide_mean_reversion(effective, observation);
                else if (participant.strategy == ParticipantStrategy::LiquidityTaker)
                    decisions[0] = decide_liquidity_taker(effective, observation);
                else if (participant.strategy == ParticipantStrategy::Institutional)
                    decisions[0] = rebalance(effective, observation);
                else if (participant.strategy == ParticipantStrategy::Retail)
                    decisions[0] = retail_order(effective, observation);
                else
                    decisions[0] = decide_noise(effective, observation);
                for (const auto& decision : decisions) {
                    if (!decision) continue;
                    while (candidate > 1 && staged.receipt(candidate)) --candidate;
                    if (candidate <= 1) return common::Result<void>::failure({"PARTICIPANT_IDS", "Participant order IDs exhausted"});
                    const auto id = candidate--;
                    const auto before = trace ? staged.best_prices(instrument) : BestPrices{};
                    auto submitted = staged.apply_order(ExchangeWorld::Boundary::Cycle, instrument,
                        participant.participant_id, id, decision->side, decision->limit, decision->quantity,
                        static_cast<TimestampNs>(next.value()), revision_ + 1, true, false);
                    if (!submitted) return common::Result<void>::failure(submitted.error());
                    if (trace) pending.submitted.push_back({participant.participant_id, decision->side,
                        decision->limit, before, std::move(submitted.value())});
                }
            }
            if (staged_cycle) exchange_.swap(*staged_cycle);
        } else if (genesis.autonomous_demo) {
            ExchangeWorld staged(exchange_);
            const auto tick = genesis.tick_size;
            const auto max_limit = common::checked_multiply(tick, genesis.participant_model_version == 1 ? 50 : 54);
            if (!max_limit || max_limit.value() > MAX_ORDER_PRICE)
                return common::Result<void>::failure({"PARTICIPANT_CONFIG", "Participant limit price is outside exchange bounds"});
            const auto valuation = [&](std::uint64_t participant, bool buying) -> Price {
                if (genesis.participant_model_version == 1) return max_limit.value();
                // Independent stateless streams: same seed, command ordering and participant ID replay identically.
                std::uint64_t z = genesis.seed ^ (revision_ * 0x9e3779b97f4a7c15ULL) ^ participant ^
                    (buying ? 0x243f6a8885a308d3ULL : 0x13198a2e03707344ULL);
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
                z ^= z >> 31;
                return tick * static_cast<Price>((buying ? 50U : 48U) + z % 5U);
            };
            std::uint64_t buyer = 0, seller = 0;
            for (const auto& [id, account] : staged.ownership().accounts()) {
                const auto needed = buyer_reservation_per_unit(valuation(id, true), genesis.buyer_fee_bps);
                if (needed && account.available_cash() >= needed.value()) {
                    for (const auto& [other, candidate] : staged.ownership().accounts()) {
                        if (id != other && candidate.available_assets() > 0) { buyer = id; seller = other; break; }
                    }
                }
                if (buyer != 0) break;
            }
            if (buyer != 0) {
                // Reserve a deterministic, JavaScript-safe ID range, skipping IDs already used by users.
                OrderId id = 9'000'000'000'000'000ULL - revision_ * 2;
                while (id > 2 && (staged.receipt(id) || staged.receipt(id - 1))) id -= 2;
                if (id <= 2) return common::Result<void>::failure({"PARTICIPANT_IDS", "Participant order IDs exhausted"});
                const auto sell = staged.submit(seller, id, Side::Sell, valuation(seller, false), 1, static_cast<TimestampNs>(next.value()), revision_ + 1, true);
                const auto buy = sell ? staged.submit(buyer, id - 1, Side::Buy, valuation(buyer, true), 1, static_cast<TimestampNs>(next.value()), revision_ + 1, true)
                                      : common::Result<AdvancedOrderResult>::failure(sell.error());
                if (!sell || !buy) return common::Result<void>::failure({"PARTICIPANT_CYCLE", "Participant cycle could not commit"});
                exchange_.swap(staged);
            }
        }
        virtual_time_ns_ = next.value();
        if (!journal_.empty() && journal_.back().kind == WorldCommandKind::Step) ++journal_.back().repeat;
        else journal_.push_back({WorldCommandKind::Step});
        ++revision_;
        if (trace) *trace = std::move(pending);
        return common::Result<void>::success();
    }
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id) override {
        std::lock_guard lock(mutex_);
        if (cancel_already_applied_locked(participant, id)) return common::Result<void>::success();
        const auto validation = validate_cancel_locked(participant, id);
        if (!validation) return validation;
        auto result = exchange_.cancel(participant, id);
        if (result) { journal_.push_back({WorldCommandKind::Cancel, participant, id}); ++revision_; }
        return result;
    }
    [[nodiscard]] RuntimeGenesisSnapshot genesis_snapshot() const override {
        std::lock_guard lock(mutex_);
        return {exchange_.ownership().genesis(), revision_, false};
    }
    [[nodiscard]] RuntimeStatus status() const override {
        std::lock_guard lock(mutex_);
        const auto& genesis = exchange_.ownership().genesis();
        return {genesis.world_id, genesis.scenario_name, genesis.seed, genesis.instrument_id, revision_, virtual_time_ns_,
            exchange_.ownership().accounts().size(), genesis.additional_instruments.size() + 1,
            exchange_.accepted_order_count(), ExchangeWorld::accepted_order_capacity, command_capacity_locked(),
            false, false, 1, {}, false, {}, journal_.size(), max_journal_entries, {}};
    }
    [[nodiscard]] RuntimeSnapshot snapshot() const override {
        std::lock_guard lock(mutex_);
        RuntimeSnapshot result{exchange_.ownership().genesis(), revision_, virtual_time_ns_, exchange_.ownership().accounts(),
                exchange_.book(), exchange_.working_orders(), exchange_.recent_trades(), exchange_.trades_truncated(),
                exchange_.bars(), exchange_.bars_truncated(), false, 1, {}, {},
                exchange_.accepted_order_count(), ExchangeWorld::accepted_order_capacity, command_capacity_locked(), journal_.size(), max_journal_entries, {}};
        for (const auto& instrument : result.genesis.additional_instruments)
            result.additional_markets.emplace(instrument.instrument_id, InstrumentSnapshot{exchange_.book(instrument.instrument_id),
                exchange_.recent_trades(instrument.instrument_id), exchange_.trades_truncated(instrument.instrument_id),
                exchange_.bars(instrument.instrument_id), exchange_.bars_truncated(instrument.instrument_id), exchange_.market_totals(instrument.instrument_id)});
        result.market_totals = exchange_.market_totals(result.genesis.instrument_id);
        result.operations = exchange_.operations();
        return result;
    }
    [[nodiscard]] RuntimeIntegrity integrity() const override {
        std::lock_guard lock(mutex_);
        return {exchange_.ownership().genesis().world_id, revision_,
            static_cast<bool>(exchange_.ownership().verify_invariants()), exchange_.verify_invariants()};
    }
    [[nodiscard]] bool durable() const noexcept override { return false; }
    [[nodiscard]] bool reverse_execution_history_supported() const noexcept override { return true; }
    [[nodiscard]] bool indexed_participant_history_supported() const noexcept override { return true; }
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history(std::uint64_t instrument, TradeId after, std::size_t limit) const override {
        std::lock_guard lock(mutex_);
        if (limit == 0 || limit > 100) return common::Result<RuntimeExecutionPage>::failure({"INVALID_ARGUMENT", "History limit must be between 1 and 100"});
        const auto& genesis = exchange_.ownership().genesis();
        if (instrument != genesis.instrument_id && std::none_of(genesis.additional_instruments.begin(), genesis.additional_instruments.end(),
                [instrument](const auto& item) { return item.instrument_id == instrument; }))
            return common::Result<RuntimeExecutionPage>::failure({"INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"});
        return common::Result<RuntimeExecutionPage>::success({genesis.world_id, revision_, virtual_time_ns_, false,
            exchange_.execution_history(instrument, after, limit)});
    }
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history_reverse(std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const override {
        std::lock_guard lock(mutex_);
        if (limit == 0 || limit > 100) return common::Result<RuntimeExecutionPage>::failure({"INVALID_ARGUMENT", "History limit must be between 1 and 100"});
        const auto& genesis = exchange_.ownership().genesis();
        if (instrument != genesis.instrument_id && std::none_of(genesis.additional_instruments.begin(), genesis.additional_instruments.end(),
                [instrument](const auto& item) { return item.instrument_id == instrument; }))
            return common::Result<RuntimeExecutionPage>::failure({"INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"});
        return common::Result<RuntimeExecutionPage>::success({genesis.world_id, revision_, virtual_time_ns_, false,
            exchange_.execution_history_reverse(instrument, before, limit)});
    }
    [[nodiscard]] common::Result<RuntimeExecutionPage> participant_execution_history_reverse(std::uint64_t participant, std::uint64_t instrument,
        std::optional<TradeId> before, std::size_t limit) const override {
        std::lock_guard lock(mutex_);
        if (limit == 0 || limit > 100) return common::Result<RuntimeExecutionPage>::failure({"INVALID_ARGUMENT", "History limit must be between 1 and 100"});
        const auto& genesis = exchange_.ownership().genesis();
        if (!exchange_.ownership().accounts().contains(participant)) return common::Result<RuntimeExecutionPage>::failure({"PARTICIPANT_NOT_FOUND", "Sandbox participant was not found"});
        if (instrument != genesis.instrument_id && std::none_of(genesis.additional_instruments.begin(), genesis.additional_instruments.end(),
                [instrument](const auto& item) { return item.instrument_id == instrument; }))
            return common::Result<RuntimeExecutionPage>::failure({"INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"});
        return common::Result<RuntimeExecutionPage>::success({genesis.world_id, revision_, virtual_time_ns_, false,
            exchange_.participant_execution_history_reverse(participant, instrument, before, limit)});
    }
    [[nodiscard]] std::optional<AcceptedOrder> accepted_order(std::uint64_t participant, OrderId id) const override {
        std::lock_guard lock(mutex_);
        const auto* receipt = exchange_.receipt(id);
        if (!receipt || receipt->participant != participant) return std::nullopt;
        if (receipt->accepted_revision == 0) return std::nullopt;
        return AcceptedOrder{{receipt->immediate ? WorldCommandKind::SubmitProtected : WorldCommandKind::Submit, participant, id, receipt->side, receipt->price, receipt->quantity,
            receipt->instrument_id == exchange_.ownership().genesis().instrument_id ? 0 : receipt->instrument_id},
            receipt->accepted_revision, receipt->autonomous, receipt->cumulative_filled, receipt->current_status,
            revision_, !receipt->result.stp_cancellations.empty(), receipt->cumulative_buyer_fee_minor};
    }
    // A coherent independent copy for transactional staging; replay remains the
    // recovery mechanism for serialized checkpoints.
    [[nodiscard]] std::unique_ptr<WorldRuntime> clone() const {
        std::lock_guard lock(mutex_);
        return std::unique_ptr<WorldRuntime>(new WorldRuntime(exchange_, virtual_time_ns_, revision_,
                                                               journal_, base_image_));
    }
    // Captures the exchange and ownership under the runtime serialization lock.
    // The runtime revision, clock and journal are not included in this image.
    [[nodiscard]] ExchangeState capture_exchange_state() const {
        std::lock_guard lock(mutex_);
        return exchange_.capture_state();
    }
    [[nodiscard]] RuntimeStateImage capture_state_image() const {
        std::lock_guard lock(mutex_);
        return {1, revision_, virtual_time_ns_, exchange_.capture_state()};
    }
    [[nodiscard]] common::Result<CheckpointExport> export_checkpoint() const override;
    [[nodiscard]] bool checkpoint_export_supported() const noexcept override { return true; }
    [[nodiscard]] bool checkpoint_compaction_supported() const noexcept override { return true; }
    [[nodiscard]] common::Result<void> compact_checkpoint() override {
        std::lock_guard lock(mutex_);
        if (!journal_.empty()) {
            base_image_ = std::make_shared<const RuntimeStateImage>(
                RuntimeStateImage{1, revision_, virtual_time_ns_, exchange_.capture_state()});
            journal_.clear();
        }
        return common::Result<void>::success();
    }
    [[nodiscard]] WorldJournal journal() const {
        std::lock_guard lock(mutex_);
        return {exchange_.ownership().genesis(), journal_, base_image_};
    }
    // Restores a runtime with an immutable journal base.
    [[nodiscard]] static common::Result<std::unique_ptr<WorldRuntime>> restore_state_image(const RuntimeStateImage& image) {
        using Result = common::Result<std::unique_ptr<WorldRuntime>>;
        const auto invalid = [] { return Result::failure({"RUNTIME_STATE_INVALID", "Runtime image is inconsistent"}); };
        const auto start = image.exchange.ownership.genesis.start_time_ns;
        if (image.version != 1 || image.revision > max_revision || start < 0 || image.virtual_time_ns < start) return invalid();
        const auto elapsed = image.virtual_time_ns - start;
        const auto steps = static_cast<std::uint64_t>(elapsed / 1'000'000'000LL);
        if (elapsed % 1'000'000'000LL != 0 || steps > image.revision) return invalid();
        const auto& config = image.exchange.ownership.genesis;
        if (config.version >= 7 && (config.economy.period_steps == 0 ||
            image.exchange.completed_periods != steps / config.economy.period_steps)) return invalid();
        if (image.revision == 0 && (!image.exchange.receipts.empty() || image.exchange.engine.next_sequence != 0 ||
            image.exchange.engine.next_trade_id != 0 || image.exchange.engine.logical_time != 0 || !image.exchange.engine.instruments.empty())) return invalid();
        std::set<std::uint64_t> manual_revisions, autonomous_revisions;
        for (const auto& [id, receipt] : image.exchange.receipts) {
            (void)id;
            if (receipt.accepted_revision == 0 || receipt.accepted_revision > image.revision) return invalid();
            if (receipt.autonomous) {
                if (!image.exchange.ownership.genesis.autonomous_demo) return invalid();
                autonomous_revisions.insert(receipt.accepted_revision);
            } else if (!manual_revisions.insert(receipt.accepted_revision).second) return invalid();
            for (const auto& execution : receipt.result.trades)
                if (execution.trade.timestamp_ns < static_cast<std::uint64_t>(start) ||
                    execution.trade.timestamp_ns > static_cast<std::uint64_t>(image.virtual_time_ns)) return invalid();
        }
        if (manual_revisions.size() > image.revision - steps || autonomous_revisions.size() > steps) return invalid();
        for (const auto revision : manual_revisions) if (autonomous_revisions.contains(revision)) return invalid();
        auto world = World::create(image.exchange.ownership.genesis);
        if (!world) return invalid();
        auto runtime = std::make_unique<WorldRuntime>(std::move(world.value()));
        if (!runtime->exchange_.restore_state(image.exchange)) return invalid();
        runtime->revision_ = image.revision;
        runtime->virtual_time_ns_ = image.virtual_time_ns;
        runtime->base_image_ = std::make_shared<const RuntimeStateImage>(image);
        return Result::success(std::move(runtime));
    }
    [[nodiscard]] static common::Result<std::unique_ptr<WorldRuntime>> replay(const WorldJournal& journal) {
        using Result = common::Result<std::unique_ptr<WorldRuntime>>;
        if (journal.commands.size() > max_journal_entries)
            return Result::failure({"INVALID_JOURNAL", "World command journal exceeds its bound"});
        std::unique_ptr<WorldRuntime> runtime;
        if (journal.base) {
            if (!(journal.genesis == journal.base->exchange.ownership.genesis))
                return Result::failure({"INVALID_JOURNAL", "Journal genesis does not match its base image"});
            auto restored = restore_state_image(*journal.base);
            if (!restored) return Result::failure(restored.error());
            runtime = std::move(restored.value());
        } else {
            auto world = World::create(journal.genesis);
            if (!world) return Result::failure(world.error());
            runtime = std::make_unique<WorldRuntime>(std::move(world.value()));
        }
        for (const auto& command : journal.commands) {
            if (command.repeat == 0 || (command.kind != WorldCommandKind::Step && command.repeat != 1) ||
                command.repeat > runtime->command_capacity_locked() - runtime->revision_)
                return Result::failure({"INVALID_JOURNAL", "Invalid command run length"});
            for (std::uint64_t i = 0; i < command.repeat; ++i) {
                const auto previous_revision = runtime->revision_;
                bool accepted = false;
                switch (command.kind) {
                case WorldCommandKind::Submit:
                    accepted = static_cast<bool>(runtime->submit_instrument(command.instrument_id, command.participant, command.id, command.side, command.price, command.quantity));
                    break;
                case WorldCommandKind::SubmitProtected:
                    accepted = static_cast<bool>(runtime->submit_protected(command.instrument_id, command.participant, command.id, command.side, command.price, command.quantity));
                    break;
                case WorldCommandKind::Cancel:
                    accepted = static_cast<bool>(runtime->cancel(command.participant, command.id));
                    break;
                case WorldCommandKind::Step:
                    accepted = static_cast<bool>(runtime->step());
                    break;
                default: break;
                }
                if (!accepted || runtime->revision_ != previous_revision + 1)
                    return Result::failure({"INVALID_JOURNAL", "World command did not produce exactly one committed transition"});
            }
        }
        return Result::success(std::move(runtime));
    }
private:
    WorldRuntime(const ExchangeWorld& exchange, std::int64_t time, std::uint64_t revision,
                 const std::vector<WorldCommand>& journal, std::shared_ptr<const RuntimeStateImage> base)
        : exchange_(exchange), revision_(revision), virtual_time_ns_(time), journal_(journal), base_image_(std::move(base)) {
        journal_.reserve(max_journal_entries);
    }
    mutable std::mutex mutex_;
    ExchangeWorld exchange_;
    std::uint64_t revision_{};
    std::int64_t virtual_time_ns_{};
    std::vector<WorldCommand> journal_;
    std::shared_ptr<const RuntimeStateImage> base_image_{};
};

} // namespace basalt::economy
