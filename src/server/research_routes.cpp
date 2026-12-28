#include "basalt/server/http_server.hpp"
#include "basalt/backtest/sandbox_history.hpp"
#include "basalt/economy/history_export.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/server/research_archive.hpp"
#include "http_numbers.hpp"
#include "http_validation.hpp"
#include "http_wire.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace basalt::server {
namespace {

using json = nlohmann::json;
using http::parse_unsigned_path;
using http::send_json;
using http::send_v1_error;
using detail::json_unsigned_value;
using detail::sandbox_exact_integer;
using detail::sandbox_identifier_value;

json parse_stored_bundle(const std::string& bytes) {
    auto parsed = detail::parse_json_object(bytes);
    if (!parsed) throw std::runtime_error("invalid stored research bundle");
    return std::move(parsed.body);
}

struct BaselineRunFields {
    json equity_curve = json::array();
    json fills = json::array();
    json signals = json::array();
    json metrics = json::array();
    json final_equity = nullptr;
    std::ptrdiff_t test_bar_count{};
};

BaselineRunFields format_baseline_run_fields(const backtest::SandboxBaseline& run) {
    const auto& result = run.result;
    BaselineRunFields out;
    if (!result.equity_curve.empty()) out.final_equity = std::to_string(result.equity_curve.back().equity_micro);
    out.test_bar_count = std::count_if(run.dataset.events.begin(), run.dataset.events.end(), [&](const auto& event) {
        return event.close_time_ns >= run.splits.test.start_ns && event.close_time_ns < run.splits.test.end_ns;
    });
    for (const auto& point : result.equity_curve)
        out.equity_curve.push_back({{"time_ns", std::to_string(point.time_ns)}, {"equity_research_units", std::to_string(point.equity_micro)}});
    for (const auto& fill : result.fills)
        out.fills.push_back({{"execution_id", std::to_string(fill.execution_id)}, {"order_id", std::to_string(fill.order_id)},
            {"time_ns", std::to_string(fill.time_ns)}, {"side", fill.side == trading::Side::Buy ? "BUY" : "SELL"},
            {"price_research_units", std::to_string(fill.price_micro)}, {"quantity", std::to_string(fill.quantity)}, {"fee_research_units", std::to_string(fill.fee_micro)}});
    for (const auto& metric : result.analytics.metrics) {
        if (metric.name != "Total Return" && metric.name != "Maximum Drawdown" && metric.name != "Win Rate" &&
            metric.name != "Profit Factor" && metric.name != "Trade Count" && metric.name != "Fee Impact") continue;
        out.metrics.push_back({{"name", metric.name}, {"value", metric.value ? json(json(*metric.value).dump()) : json(nullptr)},
            {"status", metric.status}, {"units", metric.units}, {"amount_research_units", metric.amount_micro ? json(std::to_string(*metric.amount_micro)) : json(nullptr)}});
    }
    for (const auto& signal : result.signals)
        out.signals.push_back({{"event_sequence", std::to_string(signal.event_sequence)}, {"time_ns", std::to_string(signal.event_time_ns)},
            {"signal_id", signal.signal_id}, {"reason", signal.reason}, {"side", signal.side == trading::Side::Buy ? "BUY" : "SELL"},
            {"quantity", std::to_string(signal.quantity)}, {"reference_price_research_units", std::to_string(signal.reference_price_micro)},
            {"approved", signal.approved}, {"risk_code", signal.risk_code}});
    return out;
}

json baseline_payload(const backtest::SandboxBaseline& run, unsigned fast, unsigned slow, unsigned quantity,
                      unsigned slippage, unsigned fee, unsigned initial_cash, bool storage_uncertain, bool world_durable) {
    const auto& result = run.result;
    auto fields = format_baseline_run_fields(run);
    return json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", run.dataset.world_id},
        {"world_revision", run.dataset.world_revision}, {"storage_uncertain", storage_uncertain}, {"world_durable", world_durable}, {"seed", std::to_string(run.dataset.seed)},
        {"instrument_id", run.dataset.instrument_id}, {"currency", run.dataset.currency}, {"source", "SYNTHETIC_VIRTUAL_TIME"},
        {"strategy", "SMA_CROSSOVER"}, {"fast_period", fast}, {"slow_period", slow}, {"order_quantity", quantity},
        {"initial_cash_research_units", std::to_string(static_cast<std::int64_t>(initial_cash) * common::PRICE_SCALE)}, {"price_scale", common::PRICE_SCALE},
        {"cost_model", fee == 0 ? (slippage == 0 ? "ZERO_FEES_ZERO_SLIPPAGE" : "ZERO_FEES_FIXED_TICK_SLIPPAGE") : "SYNTHETIC_BPS_FEES_FIXED_TICK_SLIPPAGE"}, {"slippage_ticks", slippage}, {"fee_basis_points", fee}, {"execution_model", "NEXT_BAR_OPEN"},
        {"bar_count", run.dataset.events.size()}, {"test_bar_count", fields.test_bar_count}, {"history_truncated", run.dataset.history_truncated},
        {"empty_intervals_between_bars", run.dataset.empty_intervals_between_bars}, {"dataset_sha256", run.dataset.csv_sha256},
        {"dataset_csv", run.dataset.csv}, {"output_sha256", result.output_sha256}, {"manifest_json", result.manifest_json}, {"manifest_sha256", result.manifest_sha256},
        {"test_start_ns", std::to_string(run.splits.test.start_ns)}, {"test_end_ns", std::to_string(run.splits.test.end_ns)},
        {"valid", result.valid}, {"invalid_reason", result.invalid_reason}, {"execution_count", result.execution_count},
        {"total_fees_research_units", std::to_string(result.total_fees_micro)}, {"slippage_cost_research_units", std::to_string(result.absolute_slippage_micro)},
        {"final_equity_research_units", std::move(fields.final_equity)}, {"equity_curve", std::move(fields.equity_curve)},
        {"fills", std::move(fields.fills)}, {"signals", std::move(fields.signals)}, {"metrics", std::move(fields.metrics)}, {"warnings", result.warnings}};
}

common::Result<json> replay_saved_research(const json& bundle, const std::string& world_id) {
    using Result = common::Result<json>;
    const auto invalid = [] { return Result::failure({"RESEARCH_REPLAY_INVALID", "Saved run cannot be replayed because its metadata or hashes are inconsistent"}); };
    try {
        if (bundle.at("schema_version") != 1 || bundle.at("environment") != "SANDBOX" || bundle.at("world_id") != world_id ||
            bundle.at("source") != "SYNTHETIC_VIRTUAL_TIME" || bundle.at("strategy") != "SMA_CROSSOVER" ||
            bundle.at("execution_model") != "NEXT_BAR_OPEN" || bundle.at("price_scale") != common::PRICE_SCALE ||
            !bundle.at("history_truncated").is_boolean() ||
            (bundle.contains("storage_uncertain") && !bundle.at("storage_uncertain").is_boolean()) ||
            (bundle.contains("world_durable") && !bundle.at("world_durable").is_boolean()) ||
            (bundle.contains("storage_uncertain") && bundle.contains("world_durable") && bundle.at("storage_uncertain") == true && bundle.at("world_durable") == false)) return invalid();
        const auto csv = bundle.at("dataset_csv").get<std::string>();
        const auto manifest_text = bundle.at("manifest_json").get<std::string>();
        const auto dataset_hash = bundle.at("dataset_sha256").get<std::string>();
        const auto manifest_hash = bundle.at("manifest_sha256").get<std::string>();
        const auto output_hash = bundle.at("output_sha256").get<std::string>();
        if (dataset_hash.size() != 64 || manifest_hash.size() != 64 || output_hash.size() != 64 ||
            persistence::HistoryStore::sha256(csv) != dataset_hash || persistence::HistoryStore::sha256(manifest_text) != manifest_hash) return invalid();
        auto parsed_manifest = detail::parse_json_object(manifest_text);
        if (!parsed_manifest) return invalid();
        const auto& manifest = parsed_manifest.body;
        const auto input_hash = manifest.at("dataset").at("input_event_sha256").get<std::string>();
        if (input_hash.size() != 64 || manifest.at("dataset").at("sha256") != dataset_hash ||
            manifest.at("result_hashes").at("output_sha256") != output_hash ||
            manifest.at("result_hashes").at("input_events_sha256") != input_hash) return invalid();
        const auto number = [&](const char* key, std::uint64_t max) -> std::uint64_t {
            const auto& value = bundle.at(key);
            if (!value.is_number_unsigned()) throw std::runtime_error("invalid number");
            const auto n = value.get<std::uint64_t>();
            if (n > max) throw std::runtime_error("number out of range");
            return n;
        };
        std::uint64_t instrument = 0;
        if (!sandbox_identifier_value(bundle.at("instrument_id"), instrument) || instrument == 0) return invalid();
        const auto revision = number("world_revision", std::numeric_limits<std::uint64_t>::max());
        const auto fast = number("fast_period", 999), slow = number("slow_period", 1000);
        const auto quantity = number("order_quantity", 100), slippage = number("slippage_ticks", 10), fee = number("fee_basis_points", 1000);
        std::uint64_t seed = 0, initial_cash = 0;
        if (!parse_unsigned_path(bundle.at("seed").get<std::string>(), seed) ||
            !parse_unsigned_path(bundle.at("initial_cash_research_units").get<std::string>(), initial_cash) ||
            initial_cash == 0 || initial_cash > 10'000'000'000ULL || initial_cash % common::PRICE_SCALE != 0 ||
            instrument == 0 || fast == 0 || fast >= slow || quantity == 0) return invalid();
        const auto& original_instrument = manifest.at("instrument");
        const auto& original_strategy = manifest.at("strategy").at("config");
        if (original_instrument.at("instrument_id") != instrument || manifest.at("seed") != seed ||
            manifest.at("initial_cash_micro") != initial_cash || manifest.at("execution").at("slippage_ticks") != slippage ||
            original_strategy.at("order_quantity") != quantity || original_strategy.at("integer_parameters").at("fast_period") != fast ||
            original_strategy.at("integer_parameters").at("slow_period") != slow) return invalid();
        const auto tick = original_instrument.at("tick_size_micro").get<std::int64_t>();
        const auto symbol = original_instrument.at("symbol").get<std::string>();
        auto dataset = backtest::sandbox_dataset_from_csv(world_id, revision, seed, instrument,
            bundle.at("currency").get<std::string>(), bundle.at("history_truncated").get<bool>(), csv);
        if (!dataset) return Result::failure(dataset.error());
        auto replayed = backtest::run_sandbox_baseline_dataset(std::move(dataset.value()), symbol, tick,
            static_cast<std::uint32_t>(fast), static_cast<std::uint32_t>(slow), static_cast<std::uint32_t>(quantity),
            static_cast<std::uint32_t>(slippage), static_cast<std::uint32_t>(fee), static_cast<std::uint32_t>(initial_cash / common::PRICE_SCALE));
        if (!replayed) return Result::failure(replayed.error());
        const auto& result = replayed.value().result;
        const auto replay_manifest = json::parse(result.manifest_json);
        const auto fields = format_baseline_run_fields(replayed.value());
        const auto& replay_data = replayed.value().dataset;
        const auto& split = replayed.value().splits.test;
        const bool displayed_results_match = bundle.at("valid") == result.valid && bundle.at("invalid_reason") == result.invalid_reason &&
            bundle.at("execution_count") == result.execution_count && bundle.at("total_fees_research_units") == std::to_string(result.total_fees_micro) &&
            bundle.at("slippage_cost_research_units") == std::to_string(result.absolute_slippage_micro) &&
            bundle.at("final_equity_research_units") == fields.final_equity && bundle.at("equity_curve") == fields.equity_curve && bundle.at("fills") == fields.fills &&
            bundle.at("signals") == fields.signals && bundle.at("metrics") == fields.metrics && bundle.at("warnings") == json(result.warnings) &&
            bundle.at("bar_count") == replay_data.events.size() && bundle.at("test_bar_count") == fields.test_bar_count &&
            bundle.at("empty_intervals_between_bars") == replay_data.empty_intervals_between_bars &&
            bundle.at("test_start_ns") == std::to_string(split.start_ns) && bundle.at("test_end_ns") == std::to_string(split.end_ns);
        bool assumptions_match = true;
        for (const auto* key : {"strategy", "dataset", "instrument", "event_range", "timezone", "exchange_calendar", "seed",
                                "initial_cash_micro", "initial_positions", "allow_short", "fee_schedule", "execution", "risk_limits", "split",
                                "numeric_rounding_policy", "analytics_assumptions"})
            assumptions_match = assumptions_match && manifest.at(key) == replay_manifest.at(key);
        return Result::success(json{{"schema_version", 1}, {"world_id", world_id}, {"instrument_id", instrument},
            {"input_events_match", result.input_event_sha256 == input_hash}, {"output_match", result.output_sha256 == output_hash},
            {"manifest_match", result.manifest_sha256 == manifest_hash}, {"assumptions_match", assumptions_match}, {"displayed_results_match", displayed_results_match},
            {"original_output_sha256", output_hash}, {"replay_output_sha256", result.output_sha256},
            {"original_manifest_sha256", manifest_hash}, {"replay_manifest_sha256", result.manifest_sha256},
            {"valid", result.valid}, {"invalid_reason", result.invalid_reason}});
    } catch (const std::exception&) { return invalid(); }
}

} // namespace

void HttpServer::register_research_archive_routes() {
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/markets/([0-9]+)/research/baseline)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxResearch);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const bool save_run = validated.body.value("save", false);
        if (save_run && !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        std::uint64_t instrument = 0;
        if (!parse_unsigned_path(request.matches[2], instrument) || instrument == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive instrument ID is required"); return;
        }
        std::unique_lock lock(sandbox_research_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { send_v1_error(response, request, 429, "RESEARCH_BUSY", "A Sandbox research run is already in progress"); return; }
        const auto snapshot = runtime->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto fast = validated.body.value("fast_period", 1U);
        const auto slow = validated.body.value("slow_period", 2U);
        const auto quantity = validated.body.value("order_quantity", 1U);
        const auto slippage = validated.body.value("slippage_ticks", 0U);
        const auto fee = validated.body.value("fee_basis_points", 0U);
        const auto initial_cash = validated.body.value("initial_cash_units", 1000U);
        auto run = backtest::run_sandbox_baseline(snapshot, instrument, fast, slow, quantity, slippage, fee, initial_cash);
        if (!run) { send_v1_error(response, request, run.error().code == "INSTRUMENT_NOT_FOUND" ? 404 : 422, run.error().code, run.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        json payload = baseline_payload(run.value(), fast, slow, quantity, slippage, fee, initial_cash, snapshot.storage_uncertain, runtime->durable());
        payload["instrument_id"] = sandbox_exact_integer(instrument);
        if (save_run) {
            const auto saved = research_archive_->save(payload.dump());
            if (!saved) { send_v1_error(response, request, 503, saved.error().code, saved.error().message); return; }
            payload["saved_run_id"] = saved.value();
        }
        send_json(response, payload);
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/research/runs)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto entries = research_archive_->list();
        if (!entries) { send_v1_error(response, request, 503, entries.error().code, entries.error().message); return; }
        json runs = json::array();
        try {
            for (const auto& entry : entries.value()) {
                const auto bundle = parse_stored_bundle(entry.bundle);
                std::uint64_t instrument = 0;
                if (bundle.at("environment") != "SANDBOX" || !bundle.at("world_id").is_string() ||
                    !sandbox_identifier_value(bundle.at("instrument_id"), instrument) || instrument == 0 || !bundle.at("world_revision").is_number_unsigned()) throw std::runtime_error("invalid bundle");
                if (bundle.at("world_id") == world_id) runs.push_back({{"id", entry.id}, {"instrument_id", sandbox_exact_integer(instrument)}, {"world_revision", bundle.at("world_revision")}});
            }
        } catch (const std::exception&) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_CORRUPT", "Research archive contains an invalid bundle"); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"world_id", world_id}, {"runs", std::move(runs)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/research/runs/([0-9a-f]{64}))", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto loaded = research_archive_->load(request.matches[2].str());
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        if (request.params.count("view") > 1 || (request.has_param("view") && request.get_param_value("view") != "exact")) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Unsupported research view"); return;
        }
        try {
            auto bundle = parse_stored_bundle(loaded.value());
            if (bundle.at("environment") != "SANDBOX" || bundle.at("world_id") != world_id) {
                send_v1_error(response, request, 404, "RESEARCH_NOT_FOUND", "Research run was not found"); return;
            }
            std::uint64_t instrument = 0;
            if (!sandbox_identifier_value(bundle.at("instrument_id"), instrument) || instrument == 0) throw std::runtime_error("invalid instrument");
            if (request.has_param("view") && bundle.at("instrument_id").is_number_unsigned() && instrument > 9'007'199'254'740'991ULL) {
                bundle["instrument_id"] = std::to_string(instrument);
                bundle["archive_view_normalized"] = true;
                response.set_header("Cache-Control", "no-store");
                send_json(response, bundle); return;
            }
        } catch (const std::exception&) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_CORRUPT", "Research archive contains an invalid bundle"); return; }
        response.set_header("Cache-Control", "no-store");
        response.set_content(loaded.value(), "application/json");
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/history/chunk)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxHistoryChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto& body = validated.body;
        const auto hash = body.at("sha256").get<std::string>();
        std::lock_guard import_guard(history_import_request_mutex_);
        auto progress = history_import_.append(world_id, hash, body.at("total").get<std::size_t>(), body.at("offset").get<std::size_t>(), body.at("hex").get<std::string>());
        if (!progress) { send_v1_error(response, request, progress.error().code == "RESEARCH_IMPORT_BUSY" ? 409 : 400, progress.error().code, progress.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        if (progress.value().completed_bytes.empty()) { send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", false}}); return; }
        std::unique_lock run_guard(sandbox_research_mutex_, std::try_to_lock);
        if (!run_guard.owns_lock()) { send_v1_error(response, request, 429, "RESEARCH_BUSY", "A Sandbox research run is already in progress"); return; }
        const auto parsed = detail::parse_json_object(progress.value().completed_bytes);
        if (!parsed) { history_import_.discard(world_id, hash); send_v1_error(response, request, 422, parsed.code, parsed.message); return; }
        try {
            const auto& bundle = parsed.body;
            const auto decimal = [&](const char* key) {
                const auto text = bundle.at(key).get<std::string>();
                std::uint64_t value = 0;
                if (text.empty() || text.size() > 20 || !parse_unsigned_path(text, value)) throw std::invalid_argument("decimal");
                return value;
            };
            if (bundle.at("schema_version") != 1 || bundle.at("environment") != "SANDBOX" || bundle.at("source") != "SYNTHETIC_VIRTUAL_TIME" ||
                bundle.at("price_scale") != std::to_string(common::PRICE_SCALE) || bundle.at("virtual_time_offset_ns") != "2" ||
                !bundle.at("history_truncated").is_boolean() || !bundle.at("world_durable").is_boolean() || !bundle.at("storage_uncertain").is_boolean() ||
                (bundle.at("storage_uncertain") == true && bundle.at("world_durable") == false)) throw std::invalid_argument("metadata");
            const auto source_world = bundle.at("world_id").get<std::string>();
            const auto currency = bundle.at("currency").get<std::string>();
            const auto symbol = bundle.at("symbol").get<std::string>();
            const auto csv = bundle.at("dataset_csv").get<std::string>();
            const auto revision = decimal("world_revision"), seed = decimal("seed"), instrument = decimal("instrument_id");
            const auto virtual_time = decimal("virtual_time_ns"), tick = decimal("tick_size_minor");
            std::uint64_t decimals = 0, count = 0;
            if (source_world.empty() || source_world.size() > 4096 || currency.empty() || currency.size() > 128 || symbol.empty() || symbol.size() > 128 ||
                instrument == 0 || tick == 0 || tick > static_cast<std::uint64_t>(MAX_ORDER_PRICE) || virtual_time > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
                !json_unsigned_value(bundle.at("currency_decimals"), decimals) || decimals > 9 || !json_unsigned_value(bundle.at("bar_count"), count) || count == 0 || count > 1000 ||
                csv.empty() || csv.back() != '\n' || static_cast<std::uint64_t>(std::count(csv.begin(), csv.end(), '\n')) != count + 1 ||
                bundle.at("csv_sha256") != persistence::HistoryStore::sha256(csv)) throw std::invalid_argument("history");
            auto dataset = backtest::sandbox_dataset_from_csv(source_world, revision, seed, instrument, currency, bundle.at("history_truncated").get<bool>(), csv);
            const auto scaled_tick = economy::research_price(static_cast<Price>(tick), static_cast<std::uint32_t>(decimals));
            if (!dataset || !scaled_tick || dataset.value().events.size() != count) throw std::invalid_argument("dataset");
            constexpr std::uint64_t minute = 60'000'000'000ULL;
            for (const auto& event : dataset.value().events) {
                if (event.open_time_ns < 2 || (static_cast<std::uint64_t>(event.open_time_ns) - 2) % minute != 0 ||
                    virtual_time < minute || static_cast<std::uint64_t>(event.open_time_ns) - 2 > virtual_time - minute || !event.event.bar)
                    throw std::invalid_argument("time");
                const auto& bar = *event.event.bar;
                if (bar.open_micro % scaled_tick.value() || bar.high_micro % scaled_tick.value() || bar.low_micro % scaled_tick.value() || bar.close_micro % scaled_tick.value())
                    throw std::invalid_argument("tick");
            }
            const auto fast = body.value("fast_period", 1U), slow = body.value("slow_period", 2U), quantity = body.value("order_quantity", 1U);
            const auto slippage = body.value("slippage_ticks", 0U), fee = body.value("fee_basis_points", 0U), cash = body.value("initial_cash_units", 1000U);
            auto run = backtest::run_sandbox_baseline_dataset(std::move(dataset.value()), symbol, scaled_tick.value(), fast, slow, quantity, slippage, fee, cash);
            if (!run) { history_import_.discard(world_id, hash); send_v1_error(response, request, 422, run.error().code, run.error().message); return; }
            auto result = baseline_payload(run.value(), fast, slow, quantity, slippage, fee, cash, bundle.at("storage_uncertain").get<bool>(), bundle.at("world_durable").get<bool>());
            result["world_revision"] = std::to_string(revision); result["instrument_id"] = std::to_string(instrument);
            result["history_file_sha256"] = hash; result["history_source"] = "IMPORTED_UNAUTHENTICATED_BUNDLE";
            history_import_.discard(world_id, hash);
            send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", true}, {"result", std::move(result)}});
        } catch (const std::exception&) {
            history_import_.discard(world_id, hash);
            send_v1_error(response, request, 422, "HISTORY_BUNDLE_INVALID", "History bundle metadata or data is invalid");
        }
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/history/cancel)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::lock_guard lock(history_import_request_mutex_);
        send_json(response, json{{"schema_version", 1}, {"cancelled", history_import_.discard(world_id, validated.body.at("sha256").get<std::string>())}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/import/chunk)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto& body = validated.body;
        std::lock_guard import_guard(research_import_request_mutex_);
        const auto hash = body.at("sha256").get<std::string>();
        auto progress = research_import_.append(world_id, hash, body.at("total").get<std::size_t>(),
            body.at("offset").get<std::size_t>(), body.at("hex").get<std::string>());
        if (!progress) { send_v1_error(response, request, progress.error().code == "RESEARCH_IMPORT_BUSY" ? 409 : 400, progress.error().code, progress.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        if (progress.value().completed_bytes.empty()) {
            send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", false}}); return;
        }
        std::unique_lock lock(sandbox_research_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { send_v1_error(response, request, 429, "RESEARCH_BUSY", "A Sandbox research run is already in progress"); return; }
        auto parsed = detail::parse_json_object(progress.value().completed_bytes);
        if (!parsed) {
            research_import_.discard(world_id, hash);
            send_v1_error(response, request, 422, parsed.code, parsed.message); return;
        }
        auto& bundle = parsed.body;
        try {
            constexpr std::uint64_t max_safe_integer = 9'007'199'254'740'991ULL;
            std::uint64_t imported_instrument = 0;
            if (!sandbox_identifier_value(bundle.at("instrument_id"), imported_instrument) || imported_instrument == 0 ||
                !bundle.at("world_revision").is_number_unsigned() || bundle.at("world_revision").get<std::uint64_t>() > max_safe_integer ||
                !bundle.at("valid").is_boolean() || !bundle.at("equity_curve").is_array() || !bundle.at("fills").is_array() ||
                !bundle.at("signals").is_array() || !bundle.at("metrics").is_array() || !bundle.at("warnings").is_array())
                throw std::runtime_error("invalid bundle");
            auto replay = replay_saved_research(bundle, world_id);
            if (!replay) {
                research_import_.discard(world_id, hash);
                send_v1_error(response, request, 422, replay.error().code, replay.error().message); return;
            }
            bundle.erase("saved_run_id");
            bundle.erase("archive_view_normalized");
            bundle["instrument_id"] = sandbox_exact_integer(imported_instrument);
            bundle["imported"] = true;
            bundle["imported_file_sha256"] = hash;
            bundle["import_check"] = {{"input_events_match", replay.value().at("input_events_match")},
                {"output_match", replay.value().at("output_match")}, {"assumptions_match", replay.value().at("assumptions_match")},
                {"displayed_results_match", replay.value().at("displayed_results_match")}};
            auto saved = research_archive_->save(bundle.dump());
            if (!saved) { send_v1_error(response, request, 503, saved.error().code, saved.error().message); return; }
            research_import_.discard(world_id, hash);
            send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", true},
                {"saved_run_id", saved.value()}, {"instrument_id", sandbox_exact_integer(imported_instrument)}, {"input_events_match", replay.value().at("input_events_match")},
                {"output_match", replay.value().at("output_match")}, {"assumptions_match", replay.value().at("assumptions_match")},
                {"displayed_results_match", replay.value().at("displayed_results_match")}});
        } catch (const std::exception&) {
            research_import_.discard(world_id, hash);
            send_v1_error(response, request, 422, "RESEARCH_IMPORT_INVALID", "Imported research bundle has invalid fields");
        }
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/import/cancel)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::lock_guard import_guard(research_import_request_mutex_);
        const auto cancelled = research_import_.discard(world_id, validated.body.at("sha256").get<std::string>());
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"cancelled", cancelled}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/runs/([0-9a-f]{64})/replay)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::unique_lock lock(sandbox_research_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { send_v1_error(response, request, 429, "RESEARCH_BUSY", "A Sandbox research run is already in progress"); return; }
        const auto id = request.matches[2].str();
        const auto loaded = research_archive_->load(id);
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        try {
            const auto bundle = parse_stored_bundle(loaded.value());
            if (bundle.at("environment") != "SANDBOX" || bundle.at("world_id") != world_id) {
                send_v1_error(response, request, 404, "RESEARCH_NOT_FOUND", "Research run was not found"); return;
            }
            auto replay = replay_saved_research(bundle, world_id);
            if (!replay) { send_v1_error(response, request, 422, replay.error().code, replay.error().message); return; }
            replay.value()["saved_run_id"] = id;
            replay.value()["instrument_id"] = sandbox_exact_integer(replay.value().at("instrument_id").get<std::uint64_t>());
            response.set_header("Cache-Control", "no-store");
            send_json(response, replay.value());
        } catch (const std::exception&) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_CORRUPT", "Research archive contains an invalid bundle"); }
    });
    server_.Delete(R"(/api/v1/sandbox/worlds/([^/]+)/research/runs/([0-9a-f]{64}))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!runtime || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = runtime->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto id = request.matches[2].str();
        const auto loaded = research_archive_->load(id);
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        try {
            const auto bundle = parse_stored_bundle(loaded.value());
            if (bundle.at("environment") != "SANDBOX" || bundle.at("world_id") != world_id) {
                send_v1_error(response, request, 404, "RESEARCH_NOT_FOUND", "Research run was not found"); return;
            }
        } catch (const std::exception&) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_CORRUPT", "Research archive contains an invalid bundle"); return; }
        const auto removed = research_archive_->remove(id);
        if (!removed) { send_v1_error(response, request, removed.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, removed.error().code, removed.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"deleted_run_id", id}});
    });
}

} // namespace basalt::server
