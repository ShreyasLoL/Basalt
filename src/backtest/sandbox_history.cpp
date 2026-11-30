#include "basalt/backtest/sandbox_history.hpp"
#include "basalt/economy/history_export.hpp"

namespace basalt::backtest {
common::Result<SandboxDataset> sandbox_dataset(const economy::RuntimeSnapshot& snapshot, std::uint64_t instrument_id) {
    using Result = common::Result<SandboxDataset>;
    const auto exported = economy::export_history(snapshot, instrument_id);
    if (!exported) return Result::failure(exported.error());
    const auto parsed = persistence::HistoryStore::parse_csv(exported.value().csv);
    if (!parsed) return Result::failure(parsed.error());
    SandboxDataset dataset{snapshot.genesis.world_id, snapshot.revision, snapshot.genesis.seed,
        instrument_id, snapshot.genesis.currency, exported.value().history_truncated,
        persistence::HistoryStore::sha256(exported.value().csv), {}};
    dataset.events.reserve(parsed.value().size());
    constexpr std::int64_t interval = 60'000'000'000LL;
    for (const auto& bar : parsed.value()) {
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
        item.event.provenance_label = "Sandbox virtual time (+2 ns); world " + snapshot.genesis.world_id;
        dataset.events.push_back(std::move(item));
    }
    return Result::success(std::move(dataset));
}
}
