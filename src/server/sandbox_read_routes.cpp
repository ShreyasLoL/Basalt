#include "basalt/server/http_server.hpp"
#include "basalt/economy/company_observation.hpp"
#include "operating_snapshot.hpp"
#include "basalt/economy/bar_aggregation.hpp"
#include "basalt/economy/portfolio_observation.hpp"
#include "basalt/economy/participant_risk.hpp"
#include "http_numbers.hpp"
#include "http_wire.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <limits>
#include <map>
#include <vector>

namespace basalt::server {
namespace {

using json = nlohmann::json;
using http::parse_unsigned_path;
using http::send_json;
using http::send_v1_error;
using detail::sandbox_exact_integer;

const char* lifecycle_state(bool running, bool storage_uncertain, const std::string& pacing_error) noexcept {
    if (storage_uncertain) return "RECOVERY_REQUIRED";
    if (!pacing_error.empty()) return "PAUSED_ERROR";
    return running ? "RUNNING" : "PAUSED";
}

std::uint64_t elapsed_steps(const std::int64_t virtual_time_ns, const std::int64_t start_time_ns) noexcept {
    return virtual_time_ns >= start_time_ns
        ? static_cast<std::uint64_t>((virtual_time_ns - start_time_ns) / 1'000'000'000LL)
        : 0ULL;
}

} // namespace

void HttpServer::register_sandbox_observation_routes() {
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/events)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto step = elapsed_steps(snapshot.virtual_time_ns, snapshot.genesis.start_time_ns);
        json events = json::array();
        for (const auto& event : snapshot.genesis.events) {
            const char* state = step < event.start_step ? "SCHEDULED" :
                (step - event.start_step < event.duration_steps ? "ACTIVE" : "COMPLETED");
            events.push_back({{"event_id", std::to_string(event.event_id)}, {"name", event.name},
                {"instrument_id", std::to_string(event.instrument_id)}, {"start_step", std::to_string(event.start_step)},
                {"duration_steps", std::to_string(event.duration_steps)}, {"reference_delta_ticks", event.reference_delta_ticks},
                {"cadence_multiplier", event.cadence_multiplier}, {"jitter_ticks", event.jitter_ticks}, {"status", state}});
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)}, {"scenario_name", snapshot.genesis.scenario_name},
            {"step", std::to_string(step)}, {"events", std::move(events)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/participants)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t after = 0, limit = 50;
        if (request.params.count("after") > 1 || request.params.count("limit") > 1 ||
            (request.has_param("after") && !parse_unsigned_path(request.get_param_value("after"), after)) ||
            (request.has_param("limit") && (!parse_unsigned_path(request.get_param_value("limit"), limit) || limit == 0 || limit > 100))) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "after must be an unsigned ID and limit must be between 1 and 100"); return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        std::map<std::uint64_t, const economy::ParticipantConfig*> configured;
        for (const auto& participant : snapshot.genesis.participants) configured.emplace(participant.participant_id, &participant);
        json participants = json::array();
        auto it = snapshot.accounts.upper_bound(after);
        std::uint64_t last = 0;
        for (; it != snapshot.accounts.end() && participants.size() < limit; ++it) {
            const auto id = it->first;
            json strategy = nullptr, instrument = nullptr;
            if (const auto config = configured.find(id); config != configured.end()) {
                switch (config->second->strategy) {
                case economy::ParticipantStrategy::Noise: strategy = "NOISE"; break;
                case economy::ParticipantStrategy::Value: strategy = "VALUE"; break;
                case economy::ParticipantStrategy::MarketMaker: strategy = "MARKET_MAKER"; break;
                case economy::ParticipantStrategy::Momentum: strategy = "MOMENTUM"; break;
                case economy::ParticipantStrategy::MeanReversion: strategy = "MEAN_REVERSION"; break;
                case economy::ParticipantStrategy::LiquidityTaker: strategy = "LIQUIDITY_TAKER"; break;
                case economy::ParticipantStrategy::Institutional: strategy = "INSTITUTIONAL"; break;
                case economy::ParticipantStrategy::Retail: strategy = "RETAIL"; break;
                }
                instrument = std::to_string(config->second->instrument_id ? config->second->instrument_id : snapshot.genesis.instrument_id);
            }
            participants.push_back({{"participant_id", std::to_string(id)}, {"strategy", std::move(strategy)}, {"instrument_id", std::move(instrument)}});
            last = id;
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"participants", std::move(participants)}, {"next_after", it == snapshot.accounts.end() ? json(nullptr) : json(std::to_string(last))}});
    });
    server_.Get(R"(/api/v1/sandbox/(?:worlds/([^/]+)|active)/catalog)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto snapshot = sandbox_->genesis_snapshot();
        if (request.matches[1].matched && !matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        json instruments = json::array(), companies = json::array();
        instruments.push_back({{"instrument_id", std::to_string(snapshot.genesis.instrument_id)},
            {"symbol", snapshot.genesis.asset_symbol}, {"tick_size_minor", std::to_string(snapshot.genesis.tick_size)}});
        for (const auto& instrument : snapshot.genesis.additional_instruments)
            instruments.push_back({{"instrument_id", std::to_string(instrument.instrument_id)},
                {"symbol", instrument.symbol}, {"tick_size_minor", std::to_string(instrument.tick_size)}});
        for (const auto& company : snapshot.genesis.companies)
            companies.push_back({{"company_id", std::to_string(company.company_id)}, {"instrument_id", std::to_string(company.instrument_id)},
                {"name", company.name}, {"sector", company.sector}});
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"currency", snapshot.genesis.currency}, {"currency_decimals", snapshot.genesis.currency_decimals},
            {"instruments", std::move(instruments)}, {"companies", std::move(companies)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/companies/([0-9]+))", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t company_id = 0;
        if (!parse_unsigned_path(request.matches[2], company_id) || company_id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive company ID is required"); return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto observations = economy::observe_companies(snapshot);
        const auto found = std::find_if(observations.begin(), observations.end(), [company_id](const auto& item) {
            return item.company.company_id == company_id;
        });
        if (found == observations.end()) { send_v1_error(response, request, 404, "COMPANY_NOT_FOUND", "Sandbox company was not found"); return; }
        const auto& item = *found;
        const auto optional_string = [](const auto& value) -> json { return value ? json(std::to_string(*value)) : json(nullptr); };
        const char* freshness = !item.last_trade_price ? "NO_TRADE" : !item.price_age ? "UNKNOWN" :
            (*item.price_age > economy::price_stale_after_ns ? "STALE" : "FRESH");
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)}, {"company_id", std::to_string(company_id)},
            {"name", item.company.name}, {"sector", item.company.sector}, {"instrument_id", std::to_string(item.company.instrument_id)},
            {"outstanding_shares", std::to_string(item.outstanding_shares)}, {"fundamental_reference_minor", std::to_string(item.fundamental_reference)},
            {"last_trade_price_minor", optional_string(item.last_trade_price)}, {"previous_trade_price_minor", optional_string(item.previous_trade_price)},
            {"last_trade_change_minor", optional_string(item.last_trade_change)}, {"price_age_ns", optional_string(item.price_age)},
            {"price_freshness", freshness}, {"price_stale_after_ns", std::to_string(economy::price_stale_after_ns)},
            {"market_cap_minor", optional_string(item.market_cap)}, {"market_cap_status", item.market_cap ? "AVAILABLE" :
                (item.market_cap_overflow ? "OVERFLOW" : "NO_TRADE")}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/participants/([0-9]+)/account)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t participant = 0;
        if (!parse_unsigned_path(request.matches[2], participant) || participant == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive participant ID is required"); return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto found = snapshot.accounts.find(participant);
        if (found == snapshot.accounts.end()) {
            send_v1_error(response, request, 404, "PARTICIPANT_NOT_FOUND", "Sandbox participant was not found"); return;
        }
        const auto& account = found->second;
        json positions = json::array();
        positions.push_back({{"instrument_id", std::to_string(snapshot.genesis.instrument_id)},
            {"quantity", std::to_string(account.asset_quantity)}, {"reserved", std::to_string(account.reserved_assets)},
            {"available", std::to_string(account.available_assets())}});
        for (const auto& [instrument, position] : account.additional_assets)
            positions.push_back({{"instrument_id", std::to_string(instrument)}, {"quantity", std::to_string(position.quantity)},
                {"reserved", std::to_string(position.reserved)}, {"available", std::to_string(position.quantity - position.reserved)}});
        json working_orders = json::array();
        for (const auto& order : snapshot.working_orders) {
            if (order.participant != participant) continue;
            working_orders.push_back({{"order_id", std::to_string(order.id)}, {"instrument_id", std::to_string(order.instrument_id)},
                {"side", order.side == Side::Buy ? "BUY" : "SELL"}, {"price_minor", std::to_string(order.price)},
                {"initial_quantity", std::to_string(order.initial_quantity)}, {"remaining_quantity", std::to_string(order.remaining_quantity)},
                {"reserved_cash_minor", std::to_string(order.reserved_cash)}, {"reserved_assets", std::to_string(order.reserved_assets)}, {"autonomous", order.autonomous}});
        }
        json inventory_risk = nullptr;
        if (const auto risk = economy::participant_inventory_risk(snapshot, participant))
            inventory_risk = {{"instrument_id", std::to_string(risk->instrument_id)}, {"inventory_limit", std::to_string(risk->inventory_limit)},
                {"settled_assets", std::to_string(risk->settled_assets)}, {"pending_buys_counted", std::to_string(risk->pending_buys_counted)},
                {"buy_capacity", std::to_string(risk->buy_capacity)}, {"counts_pending_buys", risk->counts_pending_buys}, {"enabled", risk->enabled}};
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"participant_id", std::to_string(participant)}, {"currency", snapshot.genesis.currency},
            {"cash_minor", std::to_string(account.cash)}, {"reserved_cash_minor", std::to_string(account.reserved_cash)},
            {"available_cash_minor", std::to_string(account.available_cash())}, {"positions", std::move(positions)},
            {"working_orders", std::move(working_orders)}, {"inventory_risk", std::move(inventory_risk)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/markets/([0-9]+)/public)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto interval = request.has_param("interval") ? request.get_param_value("interval") : "1m";
        if (request.params.count("interval") > 1 || (interval != "1m" && interval != "5m" && interval != "15m" && interval != "1h")) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Interval must be 1m, 5m, 15m or 1h"); return;
        }
        constexpr std::uint64_t minute_ns = 60'000'000'000ULL;
        const auto interval_ns = minute_ns * (interval == "5m" ? 5 : interval == "15m" ? 15 : interval == "1h" ? 60 : 1);
        std::uint64_t instrument = 0;
        if (!parse_unsigned_path(request.matches[2], instrument) || instrument == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive instrument ID is required"); return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const BookSnapshot* book = &snapshot.book;
        const std::vector<InstrumentTrade>* trades = &snapshot.trades;
        const std::vector<economy::TradeBar>* bars = &snapshot.bars;
        const economy::MarketTotals* totals = &snapshot.market_totals;
        bool trades_truncated = snapshot.trades_truncated, bars_truncated = snapshot.bars_truncated;
        std::string symbol = snapshot.genesis.asset_symbol;
        Price tick = snapshot.genesis.tick_size;
        if (instrument != snapshot.genesis.instrument_id) {
            const auto market = snapshot.additional_markets.find(instrument);
            const auto definition = std::find_if(snapshot.genesis.additional_instruments.begin(), snapshot.genesis.additional_instruments.end(),
                [instrument](const auto& item) { return item.instrument_id == instrument; });
            if (market == snapshot.additional_markets.end() || definition == snapshot.genesis.additional_instruments.end()) {
                send_v1_error(response, request, 404, "INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"); return;
            }
            book = &market->second.book; trades = &market->second.trades; bars = &market->second.bars;
            totals = &market->second.market_totals;
            trades_truncated = market->second.trades_truncated; bars_truncated = market->second.bars_truncated;
            symbol = definition->symbol; tick = definition->tick_size;
        }
        json bids = json::array(), asks = json::array(), executions = json::array(), candles = json::array();
        for (const auto& level : book->bids) bids.push_back({{"price_minor", std::to_string(level.price)}, {"quantity", std::to_string(level.total_volume)}});
        for (const auto& level : book->asks) asks.push_back({{"price_minor", std::to_string(level.price)}, {"quantity", std::to_string(level.total_volume)}});
        for (const auto& execution : *trades) executions.push_back({{"trade_id", std::to_string(execution.trade.trade_id)},
            {"price_minor", std::to_string(execution.trade.price)}, {"quantity", std::to_string(execution.trade.quantity)},
            {"virtual_time_ns", std::to_string(execution.trade.timestamp_ns)}, {"aggressor_side", execution.trade.aggressor_side == Side::Buy ? "BUY" : "SELL"}});
        const auto aggregated_bars = economy::aggregate_bars(*bars, interval_ns, static_cast<std::uint64_t>(snapshot.virtual_time_ns), bars_truncated);
        if (!aggregated_bars) {
            send_v1_error(response, request, 422, "CANDLE_AGGREGATION_OVERFLOW", "Candle volume or trade count exceeds the supported range"); return;
        }
        for (const auto& observed : *aggregated_bars) {
            const auto& bar = observed.bar;
            candles.push_back({{"start_ns", std::to_string(bar.start_ns)}, {"open_minor", std::to_string(bar.open)},
            {"high_minor", std::to_string(bar.high)}, {"low_minor", std::to_string(bar.low)}, {"close_minor", std::to_string(bar.close)},
            {"volume", std::to_string(bar.volume)}, {"trade_count", std::to_string(bar.trade_count)},
            {"finalized", observed.finalized}, {"partial_history", observed.partial_history}});
        }
        const json last = trades->empty() ? json(nullptr) : json(std::to_string(trades->back().trade.price));
        const auto exact_total = [](const std::optional<std::uint64_t>& value) -> json {
            return value ? json(std::to_string(*value)) : json(nullptr);
        };
        const auto depth_total = [](const auto& levels) -> std::optional<std::uint64_t> {
            std::uint64_t total = 0;
            for (const auto& level : levels) {
                if (level.total_volume > std::numeric_limits<std::uint64_t>::max() - total) return std::nullopt;
                total += level.total_volume;
            }
            return total;
        };
        const json statistics = {
            {"best_bid_minor", book->has_best_bid ? json(std::to_string(book->best_bid)) : json(nullptr)},
            {"best_ask_minor", book->has_best_ask ? json(std::to_string(book->best_ask)) : json(nullptr)},
            {"spread_minor", book->has_spread ? json(std::to_string(book->spread)) : json(nullptr)},
            {"visible_bid_quantity", exact_total(depth_total(book->bids))},
            {"visible_ask_quantity", exact_total(depth_total(book->asks))},
            {"execution_count", exact_total(totals->execution_count)},
            {"executed_quantity", exact_total(totals->volume)},
            {"executed_notional_minor", exact_total(totals->notional_minor)},
            {"buyer_fees_minor", exact_total(totals->buyer_fees_minor)}};
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"revision", std::to_string(snapshot.revision)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)}, {"instrument_id", std::to_string(instrument)},
            {"symbol", symbol}, {"currency", snapshot.genesis.currency}, {"tick_size_minor", std::to_string(tick)},
            {"last_trade_price_minor", last}, {"book_depth_limit", economy::ExchangeWorld::book_depth_limit},
            {"statistics", statistics},
            {"bids", std::move(bids)}, {"asks", std::move(asks)}, {"executions", std::move(executions)},
            {"executions_truncated", trades_truncated}, {"candles", std::move(candles)}, {"candles_truncated", bars_truncated},
            {"candle_interval_ns", std::to_string(interval_ns)}});
    });
}

void HttpServer::register_sandbox_snapshot_routes() {
    server_.Get(R"(/api/v1/sandbox/(?:worlds/([^/]+)|active)/status)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto status = sandbox_->status();
        if (request.matches[1].matched && !matches_world(request.matches[1].str(), status.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        json observed_speed = nullptr;
        if (status.observed_speed_milli) observed_speed = *status.observed_speed_milli;
        json controls = json::array({"STEP"});
        if (status.playback_supported) { controls.push_back("PLAY"); controls.push_back("PAUSE"); }
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", status.world_id}, {"world_route_id", world_route_id_}, {"instance_id", instance_id_},
            {"scenario_name", status.scenario_name}, {"seed", std::to_string(status.seed)},
            {"primary_instrument_id", sandbox_exact_integer(status.primary_instrument_id)},
            {"revision", status.revision}, {"virtual_time_ns", sandbox_exact_integer(static_cast<std::uint64_t>(status.virtual_time_ns))},
            {"participant_count", status.participant_count}, {"instrument_count", status.instrument_count},
            {"accepted_order_count", status.accepted_order_count}, {"accepted_order_capacity", status.accepted_order_capacity},
            {"command_capacity", status.command_capacity}, {"command_window", economy::WorldRuntime::max_commands}, {"journal_entry_count", status.journal_entry_count},
            {"journal_entry_capacity", status.journal_entry_capacity}, {"durable", status.durable}, {"checkpoint_compaction_supported", sandbox_->checkpoint_compaction_supported()}, {"checkpoint_export_supported", sandbox_->checkpoint_export_supported()}, {"automatic_checkpoint_rollover_supported", sandbox_->automatic_checkpoint_rollover_supported()}, {"conditional_step_supported", sandbox_->conditional_step_supported()}, {"storage_uncertain", status.storage_uncertain},
            {"reverse_execution_history_supported", sandbox_->reverse_execution_history_supported()},
            {"clock_mode", status.running ? "RUNNING" : "PAUSED"}, {"lifecycle_state", lifecycle_state(status.running, status.storage_uncertain, status.pacing_error)}, {"speed", status.speed},
            {"pacing_error", status.pacing_error}, {"pacing_error_message", status.pacing_error_message}, {"pacing_generation", std::to_string(status.pacing_generation)}, {"observed_speed_milli", std::move(observed_speed)}, {"controls", std::move(controls)}});
    });
    server_.Get(R"(/api/v1/sandbox/(?:worlds/([^/]+)|active))", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (sandbox_ == nullptr) {
            send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected");
            return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (request.matches[1].matched && !matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found");
            return;
        }
        json accounts = json::array();
        const auto encode_instrument_ids = [](const auto& ids) {
            json result = json::array();
            for (const auto id : ids) result.push_back(sandbox_exact_integer(id));
            return result;
        };
        std::map<std::uint64_t, economy::PortfolioObservation> portfolio_observations;
        for (auto& portfolio : economy::observe_portfolios(snapshot))
            portfolio_observations.emplace(portfolio.participant_id, std::move(portfolio));
        for (const auto& [id, account] : snapshot.accounts) {
            const auto& portfolio = portfolio_observations.at(id);
            json asset_value = nullptr, total_value = nullptr;
            if (portfolio.asset_value) asset_value = std::to_string(*portfolio.asset_value);
            json largest_instrument = nullptr, largest_value = nullptr;
            if (portfolio.largest_position_instrument_id) largest_instrument = sandbox_exact_integer(*portfolio.largest_position_instrument_id);
            if (portfolio.largest_position_value) largest_value = std::to_string(*portfolio.largest_position_value);
            if (portfolio.total_value) total_value = std::to_string(*portfolio.total_value);
            json sector_values = nullptr;
            if (portfolio.total_value) {
                sector_values = json::array();
                for (const auto& [sector, value] : portfolio.sector_values)
                    sector_values.push_back({{"sector", sector.empty() ? json(nullptr) : json(sector)},
                                             {"value_minor", std::to_string(value)}});
            }
            json holdings = json::array();
            for (const auto& [instrument, position] : account.additional_assets)
                holdings.push_back({{"instrument_id", sandbox_exact_integer(instrument)}, {"assets", sandbox_exact_integer(position.quantity)}, {"reserved_assets", sandbox_exact_integer(position.reserved)}});
            accounts.push_back({{"participant_id", sandbox_exact_integer(id)}, {"cash", sandbox_exact_integer(static_cast<std::uint64_t>(account.cash))},
                {"reserved_cash", sandbox_exact_integer(static_cast<std::uint64_t>(account.reserved_cash))}, {"assets", sandbox_exact_integer(account.asset_quantity)},
                {"reserved_assets", sandbox_exact_integer(account.reserved_assets)}, {"additional_assets", std::move(holdings)},
                {"available_cash", sandbox_exact_integer(static_cast<std::uint64_t>(portfolio.available_cash))}, {"asset_value_minor", std::move(asset_value)},
                {"total_value_minor", std::move(total_value)}, {"unpriced_instruments", encode_instrument_ids(portfolio.unpriced_instruments)},
                {"largest_position_instrument_id", std::move(largest_instrument)}, {"largest_position_value_minor", std::move(largest_value)},
                {"valuation_status", portfolio.overflow ? "OVERFLOW" : (portfolio.unpriced_instruments.empty() ? "COMPLETE" : "UNPRICED")},
                {"valuation_basis", "LATEST_COMMITTED_EXECUTION"}, {"sector_exposures", std::move(sector_values)},
                {"stale_instruments", encode_instrument_ids(portfolio.stale_instruments)}, {"unknown_age_instruments", encode_instrument_ids(portfolio.unknown_age_instruments)},
                {"price_stale_after_ns", std::to_string(economy::price_stale_after_ns)}});
        }
        const auto company_observations = economy::observe_companies(snapshot);
        const auto breadth = economy::observe_market_breadth(snapshot);
        json companies = json::array();
        for (const auto& item : company_observations) {
            json last_price = nullptr, market_cap = nullptr;
            if (item.last_trade_price) last_price = *item.last_trade_price;
            json previous_price = nullptr, last_change = nullptr;
            if (item.previous_trade_price) previous_price = *item.previous_trade_price;
            if (item.last_trade_change) last_change = *item.last_trade_change;
            if (item.market_cap) market_cap = std::to_string(*item.market_cap);
            json price_age = nullptr;
            if (item.price_age) price_age = std::to_string(*item.price_age);
            const char* freshness = !item.last_trade_price ? "NO_TRADE" : !item.price_age ? "UNKNOWN" :
                (*item.price_age > economy::price_stale_after_ns ? "STALE" : "FRESH");
            companies.push_back({{"company_id", sandbox_exact_integer(item.company.company_id)}, {"name", item.company.name},
                {"sector", item.company.sector}, {"instrument_id", sandbox_exact_integer(item.company.instrument_id)},
                {"outstanding_shares", std::to_string(item.outstanding_shares)},
                {"fundamental_reference", item.fundamental_reference}, {"last_trade_price", std::move(last_price)},
                {"previous_trade_price", std::move(previous_price)}, {"last_trade_change_minor", std::move(last_change)},
                {"price_age_ns", std::move(price_age)}, {"price_freshness", freshness},
                {"price_stale_after_ns", std::to_string(economy::price_stale_after_ns)},
                {"market_cap_minor", std::move(market_cap)}, {"market_cap_status", item.market_cap ? "AVAILABLE" :
                    (item.market_cap_overflow ? "OVERFLOW" : "NO_TRADE")}});
        }
        json sectors = json::array();
        for (const auto& item : economy::observe_sectors(company_observations)) {
            json market_cap = nullptr;
            if (item.market_cap) market_cap = std::to_string(*item.market_cap);
            sectors.push_back({{"sector", item.sector}, {"company_count", item.company_count},
                {"priced_companies", item.priced_companies}, {"stale_companies", item.stale_companies},
                {"unknown_age_companies", item.unknown_age_companies}, {"market_cap_minor", std::move(market_cap)},
                {"market_cap_status", item.market_cap ? "AVAILABLE" : (item.market_cap_overflow ? "OVERFLOW" : "MISSING_PRICES")}});
        }
        json indices = json::array();
        for (const auto& item : economy::observe_indices(snapshot.genesis.indices, company_observations)) {
            json value = nullptr;
            if (item.value) value = std::to_string(*item.value);
            indices.push_back({{"index_id", sandbox_exact_integer(item.index.index_id)}, {"name", item.index.name},
                {"base_value", std::to_string(item.index.base_value)}, {"company_ids", encode_instrument_ids(item.index.company_ids)},
                {"priced_companies", item.priced_companies}, {"stale_companies", item.stale_companies},
                {"unknown_age_companies", item.unknown_age_companies}, {"value", std::move(value)}, {"status", item.status},
                {"weighting", "ISSUED_SHARE_CAPITALIZATION"}, {"base", "GENESIS_FUNDAMENTAL_REFERENCES"},
                {"missing_price_policy", "REQUIRE_ALL"}, {"rebalancing", "NONE"}, {"rounding", "FLOOR"}});
        }
        json events = json::array();
        const auto step_number = elapsed_steps(snapshot.virtual_time_ns, snapshot.genesis.start_time_ns);
        for (const auto& event : snapshot.genesis.events) {
            const char* status = step_number < event.start_step ? "SCHEDULED" :
                (step_number - event.start_step < event.duration_steps ? "ACTIVE" : "COMPLETED");
            events.push_back({{"event_id", sandbox_exact_integer(event.event_id)}, {"name", event.name}, {"instrument_id", sandbox_exact_integer(event.instrument_id)},
                {"start_step", sandbox_exact_integer(event.start_step)}, {"duration_steps", sandbox_exact_integer(event.duration_steps)},
                {"reference_delta_ticks", event.reference_delta_ticks}, {"cadence_multiplier", event.cadence_multiplier},
                {"jitter_ticks", event.jitter_ticks}, {"status", status}});
        }
        json participants = json::array();
        for (const auto& participant : snapshot.genesis.participants) {
            const char* strategy = "UNKNOWN";
            switch (participant.strategy) {
            case economy::ParticipantStrategy::Noise: strategy = "NOISE"; break;
            case economy::ParticipantStrategy::Value: strategy = "VALUE"; break;
            case economy::ParticipantStrategy::MarketMaker: strategy = "MARKET_MAKER"; break;
            case economy::ParticipantStrategy::Momentum: strategy = "MOMENTUM"; break;
            case economy::ParticipantStrategy::MeanReversion: strategy = "MEAN_REVERSION"; break;
            case economy::ParticipantStrategy::LiquidityTaker: strategy = "LIQUIDITY_TAKER"; break;
            case economy::ParticipantStrategy::Institutional: strategy = "INSTITUTIONAL"; break;
            case economy::ParticipantStrategy::Retail: strategy = "RETAIL"; break;
            }
            participants.push_back({{"participant_id", sandbox_exact_integer(participant.participant_id)}, {"strategy", strategy},
                {"instrument_id", sandbox_exact_integer(participant.instrument_id == 0 ? snapshot.genesis.instrument_id : participant.instrument_id)},
                {"interval_steps", participant.interval_steps}, {"phase", participant.phase},
                {"reference_ticks", participant.reference_ticks}, {"inventory_limit", sandbox_exact_integer(participant.inventory_limit)}});
            if (snapshot.genesis.version >= 7) {
                const auto& m = participant.mandate;
                const auto step = elapsed_steps(snapshot.virtual_time_ns, snapshot.genesis.start_time_ns);
                const auto signal = economy::earnings_at(snapshot.genesis, snapshot.operations, participant, step);
                participants.back()["mandate"] = {{"risk_bps", m.risk_bps}, {"horizon", m.horizon},
                    {"feed_steps", m.feed_steps}, {"decision_steps", m.decision_steps}, {"reports", m.reports},
                    {"sensitivity", m.sensitivity}, {"eligible_period", signal ? json(signal->period) : json(nullptr)}};
            }
        }
        json bids = json::array(), asks = json::array(), trades = json::array(), bars = json::array();
        for (const auto& level : snapshot.book.bids) bids.push_back({{"price", level.price}, {"quantity", level.total_volume}});
        for (const auto& level : snapshot.book.asks) asks.push_back({{"price", level.price}, {"quantity", level.total_volume}});
        for (const auto& execution : snapshot.trades) trades.push_back({{"trade_id", execution.trade.trade_id},
            {"price", execution.trade.price}, {"quantity", execution.trade.quantity},
            {"buyer_fee_minor", std::to_string(execution.buyer_fee_minor)}, {"fee_recipient_participant_id", execution.fee_recipient_participant_id ? json(std::to_string(execution.fee_recipient_participant_id)) : json(nullptr)},
            {"buy_order_id", sandbox_exact_integer(execution.trade.buy_order_id)}, {"sell_order_id", sandbox_exact_integer(execution.trade.sell_order_id)},
            {"buyer_account_id", execution.buyer_account_id}, {"seller_account_id", execution.seller_account_id},
            {"aggressor_side", execution.trade.aggressor_side == Side::Buy ? "BUY" : "SELL"},
            {"sequence", execution.trade.sequence},
            {"virtual_time_ns", sandbox_exact_integer(execution.trade.timestamp_ns)}});
        for (const auto& bar : snapshot.bars) bars.push_back({{"start_ns", sandbox_exact_integer(bar.start_ns)},
            {"open", bar.open}, {"high", bar.high}, {"low", bar.low}, {"close", bar.close}, {"volume", bar.volume},
            {"trade_count", bar.trade_count}, {"finalized", bar.start_ns / 60000000000ULL < static_cast<std::uint64_t>(snapshot.virtual_time_ns) / 60000000000ULL}});
        auto encode_order = [](const auto& order) { return json{{"order_id", sandbox_exact_integer(order.id)}, {"instrument_id", sandbox_exact_integer(order.instrument_id)},
            {"participant_id", sandbox_exact_integer(order.participant)}, {"side", order.side == Side::Buy ? "BUY" : "SELL"},
            {"price", order.price}, {"initial_quantity", order.initial_quantity},
            {"remaining_quantity", order.remaining_quantity}, {"reserved_cash", sandbox_exact_integer(static_cast<std::uint64_t>(order.reserved_cash))}, {"autonomous", order.autonomous},
            {"reserved_assets", order.reserved_assets}}; };
        const auto encode_totals = [](const economy::MarketTotals& totals) {
            const auto exact = [](const std::optional<std::uint64_t>& value) -> json {
                return value ? json(std::to_string(*value)) : json(nullptr);
            };
            return json{{"execution_count", exact(totals.execution_count)}, {"volume", exact(totals.volume)},
                {"notional_minor", exact(totals.notional_minor)}, {"buyer_fees_minor", exact(totals.buyer_fees_minor)}};
        };
        std::map<std::uint64_t, json> orders_by_instrument;
        orders_by_instrument.emplace(snapshot.genesis.instrument_id, json::array());
        for (const auto& instrument : snapshot.genesis.additional_instruments)
            orders_by_instrument.emplace(instrument.instrument_id, json::array());
        for (const auto& order : snapshot.working_orders)
            orders_by_instrument.at(order.instrument_id).push_back(encode_order(order));
        json additional_markets = json::array();
        for (const auto& instrument : snapshot.genesis.additional_instruments) {
            const auto& market = snapshot.additional_markets.at(instrument.instrument_id);
            json market_bids = json::array(), market_asks = json::array(), market_trades = json::array();
            json market_bars = json::array();
            for (const auto& level : market.book.bids) market_bids.push_back({{"price", level.price}, {"quantity", level.total_volume}});
            for (const auto& level : market.book.asks) market_asks.push_back({{"price", level.price}, {"quantity", level.total_volume}});
            for (const auto& execution : market.trades) market_trades.push_back({{"trade_id", execution.trade.trade_id},
                {"price", execution.trade.price}, {"quantity", execution.trade.quantity},
                {"buyer_fee_minor", std::to_string(execution.buyer_fee_minor)}, {"fee_recipient_participant_id", execution.fee_recipient_participant_id ? json(std::to_string(execution.fee_recipient_participant_id)) : json(nullptr)},
                {"buy_order_id", sandbox_exact_integer(execution.trade.buy_order_id)}, {"sell_order_id", sandbox_exact_integer(execution.trade.sell_order_id)},
                {"buyer_account_id", execution.buyer_account_id}, {"seller_account_id", execution.seller_account_id},
                {"aggressor_side", execution.trade.aggressor_side == Side::Buy ? "BUY" : "SELL"},
                {"sequence", execution.trade.sequence}, {"virtual_time_ns", sandbox_exact_integer(execution.trade.timestamp_ns)}});
            for (const auto& bar : market.bars) market_bars.push_back({{"start_ns", sandbox_exact_integer(bar.start_ns)}, {"open", bar.open},
                {"high", bar.high}, {"low", bar.low}, {"close", bar.close}, {"volume", bar.volume},
                {"trade_count", bar.trade_count}, {"finalized", bar.start_ns / 60000000000ULL < static_cast<std::uint64_t>(snapshot.virtual_time_ns) / 60000000000ULL}});
            additional_markets.push_back({{"instrument_id", sandbox_exact_integer(instrument.instrument_id)}, {"asset_symbol", instrument.symbol},
                {"tick_size", instrument.tick_size}, {"issued_assets", sandbox_exact_integer(instrument.issued_assets)},
                {"bids", std::move(market_bids)}, {"asks", std::move(market_asks)},
                {"trades", std::move(market_trades)}, {"trades_truncated", market.trades_truncated},
                {"bars", std::move(market_bars)}, {"bars_truncated", market.bars_truncated},
                {"working_orders", std::move(orders_by_instrument.at(instrument.instrument_id))}, {"market_totals", encode_totals(market.market_totals)}});
        }
        json payload{{"schema_version", 1}, {"environment", "SANDBOX"},
            {"world_id", snapshot.genesis.world_id}, {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"scenario_name", snapshot.genesis.scenario_name}, {"revision", snapshot.revision},
            {"virtual_time_ns", sandbox_exact_integer(static_cast<std::uint64_t>(snapshot.virtual_time_ns))}, {"clock_mode", snapshot.running ? "RUNNING" : "PAUSED"},
            {"lifecycle_state", lifecycle_state(snapshot.running, snapshot.storage_uncertain, snapshot.pacing_error)}, {"reverse_execution_history_supported", sandbox_->reverse_execution_history_supported()},
            {"index_history_supported", true},
            {"sector_history_supported", true},
            {"participant_execution_history_supported", sandbox_->reverse_execution_history_supported() || sandbox_->indexed_participant_history_supported()},
            {"accepted_order_count", snapshot.accepted_order_count}, {"accepted_order_capacity", snapshot.accepted_order_capacity},
            {"command_capacity", snapshot.command_capacity}, {"command_window", economy::WorldRuntime::max_commands}, {"journal_entry_count", snapshot.journal_entry_count},
            {"journal_entry_capacity", snapshot.journal_entry_capacity},
            {"speed", snapshot.speed}, {"pacing_error", snapshot.pacing_error}, {"pacing_error_message", snapshot.pacing_error_message}, {"pacing_generation", std::to_string(snapshot.pacing_generation)},
            {"autonomous_demo", snapshot.genesis.autonomous_demo},
            {"participant_model_version", snapshot.genesis.participant_model_version},
            {"participants", std::move(participants)}, {"companies", std::move(companies)}, {"sectors", std::move(sectors)}, {"indices", std::move(indices)}, {"events", std::move(events)},
            {"market_breadth", {{"method", "LAST_TWO_EXECUTIONS"}, {"rising", breadth.rising}, {"falling", breadth.falling}, {"unchanged", breadth.unchanged}, {"unavailable", breadth.unavailable}, {"stale", breadth.stale}, {"unknown_age", breadth.unknown_age}}},
            {"currency", snapshot.genesis.currency}, {"currency_decimals", snapshot.genesis.currency_decimals},
            {"issued_cash", sandbox_exact_integer(static_cast<std::uint64_t>(snapshot.genesis.issued_cash))}, {"instrument_id", sandbox_exact_integer(snapshot.genesis.instrument_id)},
            {"buyer_fee_bps", snapshot.genesis.buyer_fee_bps}, {"fee_recipient_participant_id", snapshot.genesis.fee_recipient_participant_id ? json(std::to_string(snapshot.genesis.fee_recipient_participant_id)) : json(nullptr)},
            {"asset_symbol", snapshot.genesis.asset_symbol}, {"tick_size", snapshot.genesis.tick_size},
            {"book_depth_limit", economy::ExchangeWorld::book_depth_limit},
            {"max_order_price", MAX_ORDER_PRICE}, {"max_order_quantity", MAX_ORDER_QUANTITY},
            {"issued_assets", sandbox_exact_integer(snapshot.genesis.issued_assets)},
            {"market_totals", encode_totals(snapshot.market_totals)},
            {"accounts", std::move(accounts)}, {"additional_markets", std::move(additional_markets)}, {"bids", std::move(bids)}, {"asks", std::move(asks)}, {"working_orders", std::move(orders_by_instrument.at(snapshot.genesis.instrument_id))},
            {"trades", std::move(trades)}, {"trades_truncated", snapshot.trades_truncated},
            {"bars", std::move(bars)}, {"bar_interval_ns", 60000000000ULL},
            {"bars_truncated", snapshot.bars_truncated}, {"durable", sandbox_->durable()}, {"checkpoint_compaction_supported", sandbox_->checkpoint_compaction_supported()}, {"checkpoint_export_supported", sandbox_->checkpoint_export_supported()}, {"automatic_checkpoint_rollover_supported", sandbox_->automatic_checkpoint_rollover_supported()}, {"conditional_step_supported", sandbox_->conditional_step_supported()}, {"storage_uncertain", snapshot.storage_uncertain}};
        if (snapshot.genesis.version >= 7) payload["operations"] = operating_snapshot(snapshot);
        send_json(response, payload);
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/orders/([0-9]+))", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        std::uint64_t id = 0, participant = 0;
        if (!parse_unsigned_path(request.matches[2], id) || id == 0 || !request.has_param("participant_id") ||
            request.params.count("participant_id") != 1 ||
            !parse_unsigned_path(request.get_param_value("participant_id"), participant) || participant == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive order and participant IDs are required"); return;
        }
        const auto order = sandbox_->accepted_order(participant, id);
        if (!order) { send_v1_error(response, request, 404, "ORDER_NOT_FOUND", "Accepted order was not found"); return; }
        send_json(response, json{{"schema_version", 1}, {"world_id", sandbox_->status().world_id},
            {"participant_id", sandbox_exact_integer(participant)}, {"order_id", sandbox_exact_integer(id)}, {"instrument_id", sandbox_exact_integer(order->command.instrument_id == 0 ? sandbox_->status().primary_instrument_id : order->command.instrument_id)}, {"accepted_revision", order->accepted_revision},
            {"side", order->command.side == Side::Buy ? "BUY" : "SELL"}, {"type", order->command.kind == economy::WorldCommandKind::SubmitProtected ? "MARKET" : "LIMIT"},
            {"price", order->command.price}, {"quantity", order->command.quantity},
            {"origin", order->autonomous ? "PARTICIPANT" : "MANUAL"},
            {"current_status", std::string(to_string(order->current_status))}, {"cumulative_filled", order->cumulative_filled},
            {"cumulative_buyer_fee_minor", std::to_string(order->cumulative_buyer_fee_minor)},
            {"cancelled_quantity", order->current_status == OrderStatus::Cancelled ? order->command.quantity - order->cumulative_filled : 0},
            {"observed_revision", order->observed_revision},
            {"cancellation_reason", order->self_trade_prevented ? json("SELF_TRADE_PREVENTION") : order->command.kind == economy::WorldCommandKind::SubmitProtected && order->current_status == OrderStatus::Cancelled ? json("UNFILLED_IMMEDIATE") : json(nullptr)}, {"durable", sandbox_->durable()}, {"storage_uncertain", order->storage_uncertain}});
    });
}

} // namespace basalt::server
