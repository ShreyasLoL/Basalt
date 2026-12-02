#include "basalt/backtest/sandbox_history.hpp"
#include "basalt/economy/history_export.hpp"
#include "basalt/strategy/builtins.hpp"
#include <algorithm>

namespace basalt::backtest {
common::Result<SandboxDataset> sandbox_dataset(const economy::RuntimeSnapshot& snapshot, std::uint64_t instrument_id) {
    using Result = common::Result<SandboxDataset>;
    const auto exported = economy::export_history(snapshot, instrument_id);
    if (!exported) return Result::failure(exported.error());
    return sandbox_dataset_from_csv(snapshot.genesis.world_id, snapshot.revision, snapshot.genesis.seed,
        instrument_id, snapshot.genesis.currency, exported.value().history_truncated, exported.value().csv);
}

common::Result<SandboxDataset> sandbox_dataset_from_csv(std::string world_id, std::uint64_t revision,
    std::uint64_t seed, std::uint64_t instrument_id, std::string currency, bool history_truncated, std::string csv) {
    using Result = common::Result<SandboxDataset>;
    if (world_id.empty() || currency.empty() || instrument_id == 0)
        return Result::failure({"RESEARCH_CONFIG", "Dataset provenance is incomplete"});
    const auto parsed = persistence::HistoryStore::parse_csv(csv);
    if (!parsed) return Result::failure(parsed.error());
    const auto digest = persistence::HistoryStore::sha256(csv);
    SandboxDataset dataset{std::move(world_id), revision, seed, instrument_id, std::move(currency),
        history_truncated, digest, std::move(csv), 0, {}};
    dataset.events.reserve(parsed.value().size());
    constexpr std::int64_t interval = 60'000'000'000LL;
    std::optional<std::int64_t> previous_open;
    for (const auto& bar : parsed.value()) {
        if (previous_open) {
            if (bar.open_time_ns <= *previous_open || (bar.open_time_ns - *previous_open) % interval != 0)
                return Result::failure({"HISTORY_TIME", "Sandbox candle times are not aligned to virtual minutes"});
            dataset.empty_intervals_between_bars += static_cast<std::uint64_t>((bar.open_time_ns - *previous_open) / interval - 1);
        }
        previous_open = bar.open_time_ns;
        const auto close = common::checked_add(bar.open_time_ns, interval - 1);
        if (!close) return Result::failure({"HISTORY_TIME", "Sandbox bar end exceeds the research time range"});
        BacktestEvent item{};
        item.sequence = dataset.events.size() + 1;
        item.open_time_ns = bar.open_time_ns;
        item.close_time_ns = close.value();
        item.session_key = "SANDBOX-VIRTUAL";
        item.event.event_id = "sandbox-" + std::to_string(instrument_id) + "-" + std::to_string(item.sequence);
        item.event.instrument_id = instrument_id;
        item.event.provider = "BASALT_SANDBOX";
        item.event.kind = market_data::MarketEventKind::Bar;
        item.event.event_time_ns = item.close_time_ns;
        item.event.receive_time_utc_ns = item.close_time_ns;
        item.event.source = common::DataSourceType::Synthetic;
        item.event.quality = common::FeedQualityState::Ok;
        item.event.bar = market_data::OhlcvBar{bar.open_micro, bar.high_micro, bar.low_micro, bar.close_micro, bar.volume};
        item.event.provenance_label = "Sandbox virtual time (+2 ns); world " + dataset.world_id;
        dataset.events.push_back(std::move(item));
    }
    return Result::success(std::move(dataset));
}
common::Result<SandboxBaseline> run_sandbox_baseline_dataset(SandboxDataset dataset, std::string symbol,
    std::int64_t scaled_tick, std::uint32_t fast_period, std::uint32_t slow_period,
    std::uint32_t order_quantity, std::uint32_t slippage_ticks, std::uint32_t fee_basis_points,
    std::uint32_t initial_cash_units) {
    using Result = common::Result<SandboxBaseline>;
    if (scaled_tick <= 0 || symbol.empty() || dataset.instrument_id == 0)
        return Result::failure({"RESEARCH_CONFIG", "Instrument metadata is incomplete"});
    if (fast_period == 0 || fast_period >= slow_period || slow_period > 1000)
        return Result::failure({"RESEARCH_CONFIG", "SMA periods must satisfy 1 <= fast < slow <= 1000"});
    if (order_quantity == 0 || order_quantity > 100)
        return Result::failure({"RESEARCH_CONFIG", "Order quantity must be between 1 and 100"});
    if (slippage_ticks > 10)
        return Result::failure({"RESEARCH_CONFIG", "Slippage must be between 0 and 10 ticks"});
    if (fee_basis_points > 1000)
        return Result::failure({"RESEARCH_CONFIG", "Fee must be between 0 and 1000 basis points"});
    if (initial_cash_units == 0 || initial_cash_units > 1'000'000)
        return Result::failure({"RESEARCH_CONFIG", "Initial cash must be between 1 and 1000000 currency units"});
    const auto count = dataset.events.size();
    if (count < 5) return Result::failure({"RESEARCH_INSUFFICIENT_BARS", "At least five finalized one-minute candles are required"});
    const auto train = std::min(count * 3 / 5, count - 4);
    const auto validation = std::min(std::max<std::size_t>(1, count / 5), count - train - 3);
    const auto& events = dataset.events;
    const auto end = common::checked_add(events.back().close_time_ns, 1);
    if (!end) return Result::failure({"HISTORY_TIME", "Sandbox test range exceeds the research time range"});
    DatasetSplits splits{{events.front().open_time_ns, events[train].open_time_ns},
        {events[train].open_time_ns, events[train + validation].open_time_ns},
        {events[train + validation].open_time_ns, end.value()}, 0};
    BacktestConfig config{};
    config.dataset_id = "sandbox-" + std::to_string(dataset.instrument_id);
    config.dataset_sha256 = dataset.csv_sha256;
    config.data_source = "SANDBOX_SYNTHETIC_VIRTUAL_TIME";
    config.license_tag = "SANDBOX";
    config.corporate_action_policy = "SANDBOX_NO_CORPORATE_ACTIONS";
    config.instrument_master_version = 1;
    config.instrument.id = dataset.instrument_id;
    config.instrument.symbol = symbol; config.instrument.display_symbol = symbol;
    config.instrument.segment = "SIM"; config.instrument.tick_size_micro = scaled_tick; config.instrument.lot_size = 1;
    config.account_id = 1; config.strategy_id = 1; config.initial_cash_micro = static_cast<std::int64_t>(initial_cash_units) * common::PRICE_SCALE;
    config.timezone = "VIRTUAL"; config.exchange_calendar = "SANDBOX-VIRTUAL"; config.seed = dataset.seed;
    config.execution.model = trading::PaperExecutionModel::BarApproximation;
    config.execution.tick_size_micro = scaled_tick;
    config.execution.slippage_ticks = slippage_ticks; config.execution.participation_bps = 10'000;
    if (fee_basis_points > 0) {
        config.execution.fee_schedule.schedule_id = "SANDBOX_SYNTHETIC_FEE";
        config.execution.fee_schedule.source = "user_configured_synthetic_assumption";
        config.execution.fee_schedule.components.push_back({trading::FeeComponentKind::Other, fee_basis_points, fee_basis_points, 0, 0, false});
    }
    config.half_spread_micro = 0; config.splits = splits; config.selected_split = DataSplit::Test;
    config.bar_interval_ns = 60'000'000'000ULL;
    strategy::StrategyConfig strategy_config{};
    strategy_config.order_quantity = order_quantity;
    strategy_config.integer_parameters = {{"fast_period", fast_period}, {"slow_period", slow_period}};
    BacktestEngine engine;
    auto result = engine.run(strategy::make_builtin(strategy::BuiltinKind::SmaCrossover), strategy_config, events, config);
    if (!result) return Result::failure(result.error());
    return Result::success({std::move(dataset), std::move(result.value()), splits});
}

common::Result<SandboxBaseline> run_sandbox_baseline(const economy::RuntimeSnapshot& snapshot,
    std::uint64_t instrument_id, std::uint32_t fast_period, std::uint32_t slow_period,
    std::uint32_t order_quantity, std::uint32_t slippage_ticks, std::uint32_t fee_basis_points,
    std::uint32_t initial_cash_units) {
    using Result = common::Result<SandboxBaseline>;
    auto dataset = sandbox_dataset(snapshot, instrument_id);
    if (!dataset) return Result::failure(dataset.error());
    basalt::Price tick = snapshot.genesis.tick_size;
    std::string symbol = snapshot.genesis.asset_symbol;
    if (instrument_id != snapshot.genesis.instrument_id) {
        tick = 0;
        for (const auto& item : snapshot.genesis.additional_instruments)
            if (item.instrument_id == instrument_id) { tick = item.tick_size; symbol = item.symbol; break; }
    }
    const auto scaled_tick = economy::research_price(tick, snapshot.genesis.currency_decimals);
    if (!scaled_tick) return Result::failure({"RESEARCH_TICK_PRECISION", "Instrument tick cannot be represented exactly at the research price scale"});
    return run_sandbox_baseline_dataset(std::move(dataset.value()), std::move(symbol), scaled_tick.value(),
        fast_period, slow_period, order_quantity, slippage_ticks, fee_basis_points, initial_cash_units);
}

}
