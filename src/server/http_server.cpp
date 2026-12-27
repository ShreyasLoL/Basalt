#include "basalt/server/http_server.hpp"
#include "basalt/economy/company_observation.hpp"
#include "operating_snapshot.hpp"
#include "basalt/economy/bar_aggregation.hpp"
#include "basalt/economy/history_export.hpp"
#include "basalt/economy/index_history.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include "../persistence/storage_io.hpp"
#include "basalt/backtest/sandbox_history.hpp"
#include "basalt/economy/portfolio_observation.hpp"
#include "basalt/economy/participant_risk.hpp"
#include "basalt/economy/paced_world.hpp"
#include "basalt/common/logger.hpp"
#include "basalt/server/http_errors.hpp"
#include "basalt/server/request_guard.hpp"
#include "basalt/server/research_archive.hpp"

#include "basalt_embedded_ui.hpp"
#include "http_validation.hpp"
#include "chronos_inspection.hpp"
#include "chronos_path.hpp"
#include "chronos_lookup.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace basalt::server {
namespace {

using json = nlohmann::json;

bool valid_genesis_transfer_id(const json& value) {
    if (!value.is_string()) return false;
    const auto& id = value.get_ref<const std::string&>();
    return id.size() == 32 && std::all_of(id.begin(), id.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

void prune_genesis_transfers(std::map<std::string, std::chrono::steady_clock::time_point>& transfers) {
    const auto cutoff = std::chrono::steady_clock::now() - std::chrono::minutes(5);
    for (auto it = transfers.begin(); it != transfers.end();) {
        if (it->second < cutoff) it = transfers.erase(it); else ++it;
    }
}

bool valid_archive_marker(const persistence::Checkpoint& record, const std::string& id, std::string& digest) {
    digest.clear();
    if (record.state_hash == "basalt-world-archive-v1") return record.state_blob == id;
    if (record.state_hash != "basalt-world-archive-v2" || record.state_blob.size() != id.size() + 65 ||
        !record.state_blob.starts_with(id + "\n")) return false;
    digest = record.state_blob.substr(id.size() + 1);
    return std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

common::Result<std::unique_ptr<economy::DurableWorld>> open_archived_checkpoint(
    const std::filesystem::path& checkpoint, const std::string& id, std::uint64_t revision, const std::string& digest,
    std::optional<economy::CheckpointExport>* verified_export = nullptr) {
    using Result = common::Result<std::unique_ptr<economy::DurableWorld>>;
    auto restored = economy::DurableWorld::open_existing(checkpoint, id);
    if (!restored || restored.value()->status().revision != revision)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint could not be validated"});
    auto marker = checkpoint; marker += ".archived";
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(marker, ec);
    if (ec || !std::filesystem::is_regular_file(status) || std::filesystem::file_size(marker, ec) > 512 || ec)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archive marker could not be validated"});
    const auto record = persistence::CheckpointStore(marker).load();
    std::string marker_digest;
    if (!record || !valid_archive_marker(record.value(), id, marker_digest) || record.value().event_sequence != revision || marker_digest != digest)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archive marker could not be validated"});
    if (!digest.empty() || verified_export) {
        auto exported = restored.value()->export_checkpoint();
        if (!exported) return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint could not be read"});
        if (!digest.empty() && persistence::HistoryStore::sha256(exported.value().bytes) != digest)
            return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint differs from the saved archive checksum"});
        if (verified_export) *verified_export = std::move(exported.value());
    }
    return restored;
}

bool valid_durable_world_id(const std::string& id) {
    if (id.size() < 36 || id.size() > 128 || !id.starts_with("d-") || id[34] != '-') return false;
    if (!std::all_of(id.begin() + 2, id.begin() + 34, [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    })) return false;
    return std::all_of(id.begin() + 35, id.end(), [](unsigned char ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
}

const char* lifecycle_state(bool running, bool storage_uncertain, const std::string& pacing_error) noexcept {
    if (storage_uncertain) return "RECOVERY_REQUIRED";
    if (!pacing_error.empty()) return "PAUSED_ERROR";
    return running ? "RUNNING" : "PAUSED";
}

// Preserve the numeric form when exact in JavaScript; larger nonnegative
// Sandbox quantities use decimal strings to avoid rounding.
json sandbox_exact_integer(std::uint64_t value) {
    constexpr std::uint64_t max_exact = 9'007'199'254'740'991ULL;
    return value <= max_exact ? json(value) : json(std::to_string(value));
}

common::Logger& http_logger() {
    static common::Logger logger(std::clog, common::LogFormat::Json, common::LogLevel::Warning);
    return logger;
}

// CORS is not wildcarded. The pre-routing guard echoes only same-origin or
// explicitly configured origins; preflight responses add the method/header list.
void set_preflight_headers(httplib::Response& response) {
    response.set_header("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
    response.set_header("Access-Control-Allow-Headers", "Content-Type, X-Request-ID, Idempotency-Key, X-Basalt-Instance");
    response.set_header("Access-Control-Max-Age", "600");
}

void send_json(httplib::Response& response, const json& value, const int status = 200) {
    response.status = status;
    response.set_content(value.dump(), "application/json; charset=utf-8");
}

std::uint64_t elapsed_steps(const std::int64_t virtual_time_ns, const std::int64_t start_time_ns) noexcept {
    return virtual_time_ns >= start_time_ns
        ? static_cast<std::uint64_t>((virtual_time_ns - start_time_ns) / 1'000'000'000LL)
        : 0ULL;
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

std::optional<std::string_view> optional_header(const httplib::Request& request, const char* name) {
    if (!request.has_header(name)) return std::nullopt;
    const auto range = request.headers.equal_range(name);
    return std::string_view(range.first->second);
}

json error_json(const std::string& message) {
    return json{{"error", "request_error"}, {"message", message}};
}

void send_request_error(httplib::Response& response, const char* code,
                        const char* message) {
    send_json(response, json{{"error", "request_error"}, {"code", code},
                             {"message", message}}, 400);
}

bool json_unsigned_value(const json& value, std::uint64_t& output) {
    if (value.type() == json::value_t::number_unsigned) {
        output = value.get<std::uint64_t>();
        return true;
    }
    if (value.type() != json::value_t::number_integer) return false;
    const auto signed_value = value.get<std::int64_t>();
    if (signed_value < 0) return false;
    output = static_cast<std::uint64_t>(signed_value);
    return true;
}

bool json_unsigned_range(const json& value, const std::uint64_t minimum,
                         const std::uint64_t maximum, std::uint64_t& output) {
    return json_unsigned_value(value, output) && output >= minimum && output <= maximum;
}

bool json_signed_range(const json& value, const std::int64_t minimum,
                       const std::int64_t maximum, std::int64_t& output) {
    if (value.type() == json::value_t::number_integer) {
        output = value.get<std::int64_t>();
    } else if (value.type() == json::value_t::number_unsigned) {
        const auto unsigned_value = value.get<std::uint64_t>();
        if (unsigned_value > static_cast<std::uint64_t>(maximum)) return false;
        output = static_cast<std::int64_t>(unsigned_value);
    } else {
        return false;
    }
    return output >= minimum && output <= maximum;
}

std::string uppercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](const unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return value;
}

bool parse_side(const std::string& value, Side& side) {
    const std::string normalized = uppercase(value);
    if (normalized == "BUY") { side = Side::Buy; return true; }
    if (normalized == "SELL") { side = Side::Sell; return true; }
    return false;
}

bool parse_order_type(const std::string& value, OrderType& type) {
    const std::string normalized = uppercase(value);
    if (normalized == "LIMIT") { type = OrderType::Limit; return true; }
    if (normalized == "MARKET") { type = OrderType::Market; return true; }
    return false;
}

json to_json(const Trade& trade) {
    return json{{"trade_id", trade.trade_id}, {"buy_order_id", trade.buy_order_id},
                {"sell_order_id", trade.sell_order_id},
                {"aggressor_order_id", trade.aggressor_order_id},
                {"resting_order_id", trade.resting_order_id},
                {"aggressor_side", std::string(basalt::to_string(trade.aggressor_side))},
                {"price", trade.price}, {"quantity", trade.quantity},
                {"sequence", trade.sequence}, {"timestamp_ns", trade.timestamp_ns}};
}

json to_json(const Order& order) {
    return json{{"id", order.id}, {"side", std::string(basalt::to_string(order.side))},
                {"type", std::string(basalt::to_string(order.type))}, {"price", order.price},
                {"initial_quantity", order.initial_quantity},
                {"remaining_quantity", order.remaining_quantity},
                {"sequence", order.sequence}, {"timestamp_ns", order.timestamp_ns}};
}

json to_json(const PriceLevelSummary& level) {
    return json{{"price", level.price}, {"total_volume", level.total_volume},
                {"order_count", level.order_count}};
}

json to_json(const ActivityRecord& activity) {
    return json{{"sequence", activity.sequence},
                {"action", std::string(basalt::to_string(activity.action))},
                {"order_id", activity.order_id},
                {"side", std::string(basalt::to_string(activity.side))},
                {"order_type", std::string(basalt::to_string(activity.order_type))},
                {"price", activity.price}, {"quantity", activity.quantity},
                {"status", std::string(basalt::to_string(activity.status))},
                {"message", activity.message}};
}

template <typename Range, typename Convert>
json to_json_array(const Range& values, Convert convert) {
    json result = json::array();
    for (const auto& value : values) result.push_back(convert(value));
    return result;
}

bool parse_unsigned_path(const std::string& text, std::uint64_t& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

bool sandbox_identifier_value(const json& value, std::uint64_t& output) {
    if (!value.is_string()) return json_unsigned_value(value, output);
    const auto& text = value.get_ref<const std::string&>();
    return !text.empty() && text.size() <= 20 && (text.size() == 1 || text.front() != '0') && parse_unsigned_path(text, output);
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

std::string request_id(const httplib::Request& request) {
    constexpr std::size_t max_request_id_length = 128;
    std::string value;
    if (request.has_header("X-Request-ID")) value = request.get_header_value("X-Request-ID");
    else if (request.has_param("request_id")) value = request.get_param_value("request_id");
    else return {};
    if (value.size() > max_request_id_length ||
        !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return ch >= 0x20 && ch <= 0x7e; })) {
        return {};
    }
    return value;
}

void send_v1_error(httplib::Response& response, const httplib::Request& request,
                   const int status, const std::string& code, const std::string& message,
                   json details = json::object()) {
    send_json(response, json{{"schema_version", 1}, {"code", code}, {"message", message},
                             {"request_id", request_id(request)}, {"details", std::move(details)}}, status);
}

void send_sandbox_command_error(httplib::Response& response, const httplib::Request& request,
                                const common::Error& error) {
    if (error.code == "STORAGE_COMMIT_UNCERTAIN") {
        send_v1_error(response, request, 503, "SANDBOX_STORAGE_UNCERTAIN", "Checkpoint replacement could not be confirmed durable; reopen the world before further commands");
    } else if (error.code == "WORLD_RUNNING" || error.code == "ORDER_CAPACITY" || error.code == "JOURNAL_FULL" || error.code == "REVISION_MISMATCH") {
        send_v1_error(response, request, 409, error.code, error.message);
    } else if (error.code == "PROTECTED_ORDER_UNAVAILABLE") {
        send_v1_error(response, request, 503, error.code, "Protected orders are unavailable in this runtime");
    } else if (error.code == "ORDER_REJECTED" || error.code == "ARITHMETIC_OVERFLOW" || error.code == "INVALID_SPEED") {
        send_v1_error(response, request, 400, error.code, error.message);
    } else {
        // Storage and recovery errors may contain filesystem details; do not expose them.
        send_v1_error(response, request, 503, "SANDBOX_COMMAND_UNAVAILABLE",
                      "Sandbox command could not be committed; inspect server diagnostics");
    }
}

json market_row(const platform::PlatformMarketSnapshot& item) {
    const auto& event = item.event;
    json last = nullptr;
    json bid = nullptr;
    json ask = nullptr;
    json spread = nullptr;
    json volume = nullptr;
    json source = nullptr;
    std::string quality = "DISCONNECTED";
    json event_time = nullptr;
    json receive_time = nullptr;
    if (event) {
        last = event->price_micro ? json(*event->price_micro) : json(nullptr);
        bid = event->bid_micro ? json(*event->bid_micro) : json(nullptr);
        ask = event->ask_micro ? json(*event->ask_micro) : json(nullptr);
        if (event->bid_micro && event->ask_micro) spread = *event->ask_micro - *event->bid_micro;
        volume = event->quantity ? json(*event->quantity) : json(nullptr);
        source = std::string(common::to_string(event->source));
        quality = std::string(common::to_string(event->quality));
        event_time = event->event_time_ns;
        receive_time = event->receive_time_utc_ns;
    }
    return json{{"instrumentId", std::to_string(item.instrument.id)},
                {"symbol", item.instrument.display_symbol.empty()
                    ? item.instrument.symbol : item.instrument.display_symbol},
                {"exchange", std::string(market_data::to_string(item.instrument.exchange))},
                {"priceUnit", "MICRO_INR"}, {"lastPrice", std::move(last)},
                {"bidPrice", std::move(bid)}, {"askPrice", std::move(ask)},
                {"spread", std::move(spread)}, {"volume", std::move(volume)},
                {"source", std::move(source)}, {"quality", quality},
                {"eventTimeNs", std::move(event_time)}, {"receiveTimeNs", std::move(receive_time)}};
}

bool parse_bounded_depth(const httplib::Request& request, std::size_t& depth) {
    depth = 20;
    if (request.params.count("depth") > 1) return false;
    if (!request.has_param("depth")) return true;
    std::uint64_t requested = 0;
    if (!parse_unsigned_path(request.get_param_value("depth"), requested) || requested < 1 || requested > 200)
        return false;
    depth = static_cast<std::size_t>(requested);
    return true;
}

json trade_json(const trading::ExecutionFill& fill) {
    const bool is_buy = fill.side == trading::Side::Buy;
    return json{{"tradeId", fill.execution_id},
                {"instrumentId", std::to_string(fill.instrument_id)},
                {"price", fill.price_micro}, {"priceUnit", "MICRO_INR"},
                {"quantity", fill.quantity}, {"buyOrderId", is_buy ? fill.order_id : 0},
                {"sellOrderId", is_buy ? 0 : fill.order_id},
                {"aggressorSide", is_buy ? "BUY" : "SELL"},
                {"eventTimeNs", fill.time_ns},
                {"model", "Conservative quote paper execution"}};
}

} // namespace

struct HttpServer::WorldRegistryLock {
#ifdef _WIN32
    HANDLE handle{INVALID_HANDLE_VALUE};
    ~WorldRegistryLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
#else
    int handle{-1};
    ~WorldRegistryLock() { if (handle >= 0) { (void)flock(handle, LOCK_UN); (void)close(handle); } }
#endif
};

HttpServer::~HttpServer() = default;

std::string HttpServer::make_instance_id() {
    std::random_device entropy;
    std::ostringstream value;
    value << std::hex << std::setfill('0');
    for (int i = 0; i < 4; ++i) value << std::setw(8) << static_cast<std::uint32_t>(entropy());
    return value.str();
}

bool HttpServer::matches_world(const std::string& requested, const std::string& actual) const noexcept {
    return requested == actual || (!world_route_id_.empty() && requested == world_route_id_);
}

HttpServer::WorldSelection HttpServer::select_world(const std::string& route) const {
    std::lock_guard lock(worlds_mutex_);
    const auto found = volatile_worlds_.find(route);
    if (found != volatile_worlds_.end()) return {found->second.get(), found->second, found->first};
    const auto durable = durable_worlds_.find(route);
    if (durable != durable_worlds_.end()) return {durable->second.get(), durable->second, durable->first};
    return {sandbox_, {}, world_route_id_};
}

common::Result<void> HttpServer::enable_durable_worlds(const std::filesystem::path& directory) {
    using Result = common::Result<void>;
    std::lock_guard lock(worlds_mutex_);
    if (directory.empty() || !durable_world_directory_.empty())
        return Result::failure({"WORLD_DIRECTORY", "Durable world directory is invalid or already configured"});
    auto registry_lock = std::make_unique<WorldRegistryLock>();
    const auto lock_path = directory / "basalt-world-registry.lock";
#ifdef _WIN32
    registry_lock->handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (registry_lock->handle == INVALID_HANDLE_VALUE)
        return Result::failure({"WORLD_REGISTRY_LOCKED", "Could not exclusively lock the durable world registry"});
    BY_HANDLE_FILE_INFORMATION lock_info{};
    if (GetFileType(registry_lock->handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(registry_lock->handle, &lock_info) ||
        (lock_info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) || lock_info.nNumberOfLinks != 1)
        return Result::failure({"WORLD_REGISTRY_LOCK_PATH", "Registry lock must be a regular file without additional hard links"});
#else
    registry_lock->handle = ::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (registry_lock->handle < 0)
        return Result::failure({"WORLD_REGISTRY_LOCKED", "Could not exclusively lock the durable world registry"});
    struct stat lock_info{};
    if (fstat(registry_lock->handle, &lock_info) != 0 || !S_ISREG(lock_info.st_mode) || lock_info.st_nlink != 1)
        return Result::failure({"WORLD_REGISTRY_LOCK_PATH", "Registry lock must be a regular file without additional hard links"});
    if (flock(registry_lock->handle, LOCK_EX | LOCK_NB) != 0)
        return Result::failure({"WORLD_REGISTRY_LOCKED", "Could not exclusively lock the durable world registry"});
#endif
    std::error_code ec;
    std::filesystem::directory_iterator it(directory, ec), end;
    if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not read durable world directory"});
    std::map<std::string, std::shared_ptr<economy::SandboxRuntime>> recovered;
    std::map<std::string, ArchivedWorld> archived;
    constexpr std::string_view prefix = "basalt-world-", suffix = ".bcp";
    for (; it != end; it.increment(ec)) {
        if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not enumerate durable worlds"});
        const auto encoded_name = it->path().filename().u8string();
        const std::string name(encoded_name.begin(), encoded_name.end());
        if (!name.starts_with(prefix) || !name.ends_with(suffix)) continue;
        const auto id = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
        if (!valid_durable_world_id(id) || id == world_route_id_ || (sandbox_ && id == sandbox_->status().world_id))
            return Result::failure({"WORLD_DIRECTORY", "Invalid or excessive durable world checkpoints"});
        auto marker = it->path(); marker += ".archived";
        const auto marker_status = std::filesystem::symlink_status(marker, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) return Result::failure({"WORLD_DIRECTORY", "Could not inspect world archive marker"});
        ec.clear();
        if (std::filesystem::exists(marker_status)) {
            if (!std::filesystem::is_regular_file(marker_status) || archived.size() >= 1024 || std::filesystem::file_size(marker, ec) > 512 || ec)
                return Result::failure({"WORLD_ARCHIVE_INVALID", "Invalid world archive marker"});
            auto record = persistence::CheckpointStore(marker).load();
            std::string digest;
            if (!record || !valid_archive_marker(record.value(), id, digest))
                return Result::failure({"WORLD_ARCHIVE_INVALID", "Invalid world archive marker"});
            archived.emplace(id, ArchivedWorld{record.value().event_sequence, std::move(digest)});
            continue;
        }
        if (recovered.size() >= 8) return Result::failure({"WORLD_DIRECTORY", "Invalid or excessive durable world checkpoints"});
        auto opened = economy::DurableWorld::open_existing(it->path(), id);
        if (!opened) return Result::failure(opened.error());
        recovered.emplace(id, std::make_shared<economy::PacedWorld>(std::move(opened.value())));
    }
    if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not enumerate durable worlds"});
    durable_worlds_ = std::move(recovered);
    archived_worlds_ = std::move(archived);
    durable_world_directory_ = directory;
    durable_world_lock_ = std::move(registry_lock);
    return Result::success();
}

HttpServer::HttpServer(const int port) : port_(port) {
    if (port_ < 1 || port_ > 65535) throw std::invalid_argument("Port must be between 1 and 65535");
    register_routes();
}

HttpServer::HttpServer(const common::AppConfig& config, platform::PlatformRunner* platform_runner,
                       economy::SandboxRuntime* sandbox, ResearchArchive* research_archive)
    : port_(static_cast<int>(config.port)), bind_address_(config.bind_address),
      cors_allowed_origins_(config.cors_allowed_origins), platform_runner_(platform_runner), sandbox_(sandbox), research_archive_(research_archive) {
    const auto validated = common::ConfigLoader::validate(config);
    if (!validated) throw std::invalid_argument(validated.error().message);
    if (sandbox_) {
        const auto world_id = sandbox_->status().world_id;
        const bool safe = !world_id.empty() && world_id.size() <= 128 && std::all_of(world_id.begin(), world_id.end(), [](unsigned char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
        });
        world_route_id_ = safe ? world_id : "w-" + persistence::HistoryStore::sha256(world_id);
    }
    register_routes();
}

std::string HttpServer::ui_html() {
#ifdef BASALT_FRONTEND_DIST_DIR
    {
        std::ifstream app_input(BASALT_FRONTEND_DIST_DIR "/index.html", std::ios::binary);
        if (app_input) {
            std::string contents((std::istreambuf_iterator<char>(app_input)), std::istreambuf_iterator<char>());
            if (!contents.empty()) return contents;
        }
    }
#endif
    constexpr std::array<const char*, 4> candidates{
        "web/index.html", "../web/index.html", "../../web/index.html", "../../../web/index.html"};
    for (const char* path : candidates) {
        std::ifstream input(path, std::ios::binary);
        if (!input) continue;
        std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (!contents.empty()) return contents;
    }
    return embedded::INDEX_HTML;
}

bool HttpServer::guard_request(const httplib::Request& request, httplib::Response& response) const {
    constexpr std::array<const char*, 6> unique_security_headers{
        "Host", "Origin", "Content-Type", "Content-Length", "Transfer-Encoding", "X-Basalt-Instance"};
    for (const char* name : unique_security_headers) {
        if (request.headers.count(name) > 1) {
            send_json(response, json{{"error", "AMBIGUOUS_HEADERS"},
                                     {"code", "AMBIGUOUS_HEADERS"},
                                     {"message", "Security-sensitive headers must not be repeated"}}, 400);
            return false;
        }
    }
    const auto origin = optional_header(request, "Origin");
    const auto decision = validate_request_origin(optional_header(request, "Host"), origin,
                                                  optional_header(request, "Content-Type"),
                                                  request.method, port_,
                                                  cors_allowed_origins_);
    response.set_header("Vary", "Origin");
    if (!decision.allowed()) {
        send_json(response, json{{"error", decision.code}, {"code", decision.code},
                                 {"message", decision.message}}, decision.status);
        return false;
    }
    if (origin) response.set_header("Access-Control-Allow-Origin", std::string(*origin));
    const bool sandbox_path = request.path == "/api/v1/sandbox/worlds" ||
                              request.path.starts_with("/api/v1/sandbox/worlds/") ||
                              request.path == "/api/v1/sandbox/active" ||
                              request.path.starts_with("/api/v1/sandbox/active/");
    const bool download = sandbox_path && (request.method == "GET" || request.method == "HEAD") &&
        (request.path.ends_with("/genesis.json") || request.path.ends_with("/history.csv") || request.path.ends_with("/history.json") || request.path.ends_with("/checkpoint.bcp"));
    // cpp-httplib deduplicates identical query pairs in request.params, so
    // inspect the original target when enforcing a single precondition.
    std::size_t instance_parameters = 0;
    if (download) {
        const auto query = request.target.find('?');
        if (query != std::string::npos) {
            auto start = query + 1;
            while (start <= request.target.size()) {
                const auto end = request.target.find('&', start);
                const auto field = request.target.substr(start, end == std::string::npos ? std::string::npos : end - start);
                const auto separator = field.find('=');
                if (httplib::decode_query_component(field.substr(0, separator)) == "instance_id") ++instance_parameters;
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
    }
    if (download && instance_parameters > 1) {
        send_json(response, json{{"error", "INVALID_ARGUMENT"}, {"code", "INVALID_ARGUMENT"},
                                 {"message", "Instance identifier must not be repeated"}}, 400);
        return false;
    }
    if (sandbox_path && ((request.has_header("X-Basalt-Instance") && request.get_header_value("X-Basalt-Instance") != instance_id_) ||
                         (download && request.has_param("instance_id") && request.get_param_value("instance_id") != instance_id_))) {
        send_json(response, json{{"error", "SANDBOX_INSTANCE_CHANGED"}, {"code", "SANDBOX_INSTANCE_CHANGED"},
                                 {"message", "The Sandbox instance changed; refresh before retrying"}}, 409);
        return false;
    }
    return true;
}

void HttpServer::register_routes() {
    server_.set_default_headers({
        {"X-Content-Type-Options", "nosniff"},
        {"X-Frame-Options", "DENY"},
        {"Referrer-Policy", "no-referrer"},
        {"Permissions-Policy", "camera=(), microphone=(), geolocation=()"},
    });
    server_.set_payload_max_length(64U * 1024U);
    server_.set_read_timeout(5, 0);
    server_.set_write_timeout(5, 0);
    server_.set_keep_alive_timeout(2);
    server_.set_keep_alive_max_count(5);

    register_chronos_routes();
    register_world_registry_routes();
    register_research_archive_routes();
    register_sandbox_observation_routes();
    register_sandbox_history_routes();
    register_sandbox_export_routes();
    register_sandbox_snapshot_routes();
    register_sandbox_command_routes();
    configure_request_guards();
    register_ui_routes();
    register_platform_routes();
    register_legacy_routes();
    register_benchmark_routes();
    // The catch-all must follow every concrete v1 route.
    register_unsupported_v1_routes();
}

void HttpServer::register_chronos_routes() {
    server_.Post("/api/v1/research/chronos/run", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        response.set_header("Cache-Control", "no-store");
        using Clock = std::chrono::steady_clock;
        std::unique_lock lease(chronos_mutex_, std::try_to_lock);
        if (!lease.owns_lock()) {
            send_v1_error(response, request, 409, "CHRONOS_BUSY", "Another Chronos run is active. Retry when it finishes.");
            return;
        }
        const auto start = Clock::now();
        while (!chronos_requests_.empty() && chronos_requests_.front() <= start - std::chrono::minutes(1))
            chronos_requests_.pop_front();
        if (chronos_requests_.size() >= 60) {
            response.set_header("Retry-After", "60");
            send_v1_error(response, request, 429, "CHRONOS_RATE", "Please wait a minute before running Chronos again.");
            return;
        }
        struct Interrupted {};
        try {
            using namespace chronos::protocol;
            auto spec = decode(request.body);
            const auto& source = spec.contains("resume") ? spec.at("resume") : spec;
            const auto& config = source.at("config");
            const auto skip = spec.contains("trace_skip") ? number(spec.at("trace_skip"), 100000) : 0;
            spec.erase("trace_skip");
            const auto pause = spec.contains("pause_on") ? spec.at("pause_on").get<std::string>() : "";
            spec.erase("pause_on");
            const auto actor = spec.contains("track_actor") ? number(spec.at("track_actor"),256) : 0;
            spec.erase("track_actor");
            std::optional<detail::ChronosLookup> lookup;
            if (spec.contains("lookup")) {
                if (spec.contains("resume") || !pause.empty())
                    throw std::invalid_argument("lookup requires an uninterrupted replay");
                lookup.emplace(spec.at("lookup"));
                spec.erase("lookup");
            }
            const auto sample_count = spec.contains("max_events") ? number(spec.at("max_events"),2000000) : 100000;
            if (actor && (spec.contains("resume") ||
                actor > (config.contains("population") ? number(config.at("population")) : 96)))
                throw std::invalid_argument("invalid tracked actor");
            if (!pause.empty() && pause != "trade" && pause != "reject" && pause != "wait" &&
                pause != "close" && pause != "decide" && pause != "drop")
                throw std::invalid_argument("unsupported breakpoint");
            if (config.dump().size() > 48 * 1024 ||
                (config.contains("population") && number(config.at("population")) > 256) ||
                (config.contains("commands") && config.at("commands").size() > 256) ||
                (config.contains("capacity") && number(config.at("capacity")) > 100000) ||
                (spec.contains("trace_limit") && number(spec.at("trace_limit")) > 1024)) {
                send_v1_error(response, request, 422, "CHRONOS_LIMIT",
                    "Desktop limits are 256 traders, 256 commands, 100000 pending events, 1024 trace rows and 48 KiB of configuration.");
                return;
            }
            for (auto seed : {"economy_seed", "strategy_seed", "latency_seed", "tie_seed"})
                if (config.contains(seed)) (void)number(config.at(seed), 9007199254740991ULL);
            chronos_requests_.push_back(start);
            detail::ActorPath path(actor,sample_count);
            RunLimits limits{100000, [&] {
                if (Clock::now() - start >= std::chrono::seconds(20) || request.is_connection_closed())
                    throw Interrupted{};
            }, [&](const chronos::Simulation& s) {
                if (actor) path.sample(s,true);
                return detail::inspect_chronos(s);
            }, skip, detail::breakpoint(pause)};
            if (actor) limits.sample = [&](const chronos::Simulation& s) { path.sample(s); };
            if (lookup) limits.pause = [&](const chronos::Simulation& s, const Json& row) {
                lookup->observe(s.calendar().revision().value,row);
                return false;
            };
            auto result = chronos::protocol::run(spec, limits);
            if (actor) result["inspection"]["path"] = path.take();
            if (lookup) result["inspection"]["lookup"] = lookup->take();
            detail::stringify_large_ids(result.at("trace"));
            detail::stringify_large_ids(result.at("inspection"));
            send_json(response, result);
        } catch (const Interrupted&) {
            send_v1_error(response, request, 408, "CHRONOS_STOP", "Run interrupted. Try fewer events or a smaller population.");
        } catch (const json::exception&) {
            send_v1_error(response, request, 400, "CHRONOS_JSON", "Invalid Chronos JSON. Check required fields and their types.");
        } catch (const std::bad_alloc&) {
            send_v1_error(response, request, 503, "CHRONOS_MEMORY", "Insufficient resources for this run.");
        } catch (const std::exception&) {
            send_v1_error(response, request, 422, "CHRONOS_INVALID",
                "Unable to run Chronos. Check the configuration, checkpoint integrity, time range and event budgets.");
        }
    });
}

void HttpServer::register_world_registry_routes() {
    server_.Get("/api/v1/sandbox/worlds", [this](const httplib::Request&, httplib::Response& response) {
        std::vector<std::pair<std::string, std::shared_ptr<economy::SandboxRuntime>>> worlds;
        std::vector<std::string> archived;
        std::vector<std::string> legacy_archived;
        json archive_metadata = json::array();
        bool durable_creation = false;
        bool registry_uncertain = false;
        {
            std::lock_guard lock(worlds_mutex_);
            for (const auto& item : volatile_worlds_) worlds.push_back(item);
            for (const auto& item : durable_worlds_) worlds.push_back(item);
            for (const auto& item : archived_worlds_) {
                archived.push_back(item.first);
                if (item.second.checkpoint_sha256.empty()) legacy_archived.push_back(item.first);
                archive_metadata.push_back({{"world_id", item.first}, {"revision", std::to_string(item.second.revision)},
                    {"checkpoint_sha256", item.second.checkpoint_sha256.empty() ? json(nullptr) : json(item.second.checkpoint_sha256)}});
            }
            durable_creation = !durable_world_directory_.empty();
            registry_uncertain = world_registry_uncertain_;
        }
        json entries = json::array();
        if (sandbox_) {
            const auto status = sandbox_->status();
            entries.push_back({{"world_id", status.world_id}, {"world_route_id", world_route_id_},
                {"durable", status.durable}, {"default", true}});
        }
        for (const auto& [route, world] : worlds) {
            const auto status = world->status();
            entries.push_back({{"world_id", status.world_id}, {"world_route_id", route}, {"durable", status.durable}, {"default", false}});
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"instance_id", instance_id_},
            {"durable_world_creation_supported", durable_creation}, {"genesis_import_supported", true},
            {"genesis_chunk_import_supported", true},
            {"genesis_transfer_id_supported", true},
            {"scenario_presets", json::array({"normal", "positive-sentiment", "sector-shock", "liquidity-contraction", "high-volatility", "equilibrium", "steady"})},
            {"scenario_seed_supported", true},
            {"scenario_warmup_supported", true},
            {"archived_checkpoint_export_supported", true},
            {"world_registry_uncertain", registry_uncertain}, {"worlds", std::move(entries)}, {"archived_worlds", std::move(archived)},
            {"legacy_archived_worlds", std::move(legacy_archived)}, {"archived_world_metadata", std::move(archive_metadata)}});
    });
    server_.Post("/api/v1/sandbox/worlds/genesis-import/chunk", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto raw = detail::parse_json_object(request.body);
        if (!raw) { send_v1_error(response, request, 400, raw.code, raw.message); return; }
        std::string transfer = instance_id_;
        const bool identified = raw.body.contains("transfer_id");
        if (identified) {
            if (!valid_genesis_transfer_id(raw.body.at("transfer_id"))) { send_v1_error(response, request, 400, "INVALID_TRANSFER_ID", "Invalid genesis transfer ID"); return; }
            transfer = raw.body.at("transfer_id").get<std::string>(); raw.body.erase("transfer_id");
        }
        const auto validated = detail::validate_mutation_object(raw.body, detail::MutationBodySchema::SandboxImportChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto& body = raw.body;
        std::lock_guard lock(genesis_import_mutex_);
        prune_genesis_transfers(revoked_genesis_transfers_);
        if (identified && revoked_genesis_transfers_.contains(transfer)) { send_v1_error(response, request, 409, "GENESIS_TRANSFER_CLOSED", "Genesis transfer is closed"); return; }
        auto progress = genesis_import_.append(transfer, body.at("sha256").get_ref<const std::string&>(), body.at("total").get<std::size_t>(),
            body.at("offset").get<std::size_t>(), body.at("hex").get_ref<const std::string&>());
        if (!progress) { send_v1_error(response, request, progress.error().code == "RESEARCH_IMPORT_BUSY" ? 409 : 400, progress.error().code, progress.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", !progress.value().completed_bytes.empty()}});
    });
    server_.Post("/api/v1/sandbox/worlds/genesis-import/cancel", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto raw = detail::parse_json_object(request.body);
        if (!raw) { send_v1_error(response, request, 400, raw.code, raw.message); return; }
        std::string transfer = instance_id_;
        const bool identified = raw.body.contains("transfer_id");
        if (identified) {
            if (!valid_genesis_transfer_id(raw.body.at("transfer_id"))) { send_v1_error(response, request, 400, "INVALID_TRANSFER_ID", "Invalid genesis transfer ID"); return; }
            transfer = raw.body.at("transfer_id").get<std::string>(); raw.body.erase("transfer_id");
        }
        const auto validated = detail::validate_mutation_object(raw.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        std::lock_guard lock(genesis_import_mutex_);
        prune_genesis_transfers(revoked_genesis_transfers_);
        if (identified) {
            if (!revoked_genesis_transfers_.contains(transfer) && revoked_genesis_transfers_.size() >= 1024) { send_v1_error(response, request, 503, "GENESIS_TRANSFER_CAPACITY", "Genesis transfer cancellation capacity is full"); return; }
            revoked_genesis_transfers_[transfer] = std::chrono::steady_clock::now();
        }
        const auto discarded = genesis_import_.discard(transfer, raw.body.at("sha256").get_ref<const std::string&>());
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"discarded", discarded}});
    });
    server_.Post("/api/v1/sandbox/worlds", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto parsed = detail::parse_json_object(request.body);
        const bool has_genesis = parsed && parsed.body.contains("genesis");
        const bool has_upload = parsed && parsed.body.contains("genesis_upload_sha256");
        const bool has_transfer = parsed && parsed.body.contains("genesis_transfer_id");
        const bool has_scenario = parsed && parsed.body.contains("scenario");
        const bool has_seed = parsed && parsed.body.contains("seed");
        const bool has_warmup = parsed && parsed.body.contains("warmup_steps");
        if (!parsed || parsed.body.size() < 2 || parsed.body.size() > 6 || !parsed.body.contains("storage") ||
            (parsed.body.at("storage") != "VOLATILE" && parsed.body.at("storage") != "DURABLE") ||
            static_cast<unsigned>(has_genesis) + static_cast<unsigned>(has_scenario) + static_cast<unsigned>(has_upload) != 1 ||
            (has_genesis && !parsed.body.at("genesis").is_object()) ||
            (has_upload && (!parsed.body.at("genesis_upload_sha256").is_string() || !parsed.body.contains("name"))) ||
            (has_transfer && (!has_upload || !valid_genesis_transfer_id(parsed.body.at("genesis_transfer_id")))) ||
            (has_scenario && (!parsed.body.at("scenario").is_string() || !parsed.body.contains("name"))) ||
            (parsed.body.size() >= 3 && !parsed.body.contains("name")) ||
            (has_seed && (!has_scenario || !parsed.body.at("seed").is_string())) ||
            (has_warmup && !has_scenario) ||
            parsed.body.size() != 1U + static_cast<std::size_t>(has_genesis) + static_cast<std::size_t>(has_scenario) + static_cast<std::size_t>(has_upload) +
                static_cast<std::size_t>(parsed.body.contains("name")) + static_cast<std::size_t>(has_seed) + static_cast<std::size_t>(has_warmup) + static_cast<std::size_t>(has_transfer)) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Provide storage and either a genesis object or a named scenario"); return;
        }
        unsigned warmup_steps = 0;
        if (has_warmup) {
            const auto& value = parsed.body.at("warmup_steps");
            if (!value.is_number_integer() || (value.is_number_unsigned() ? value.get<std::uint64_t>() > 200 :
                value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > 200)) {
                send_v1_error(response, request, 400, "INVALID_WARMUP", "Warm-up steps must be a whole number from 0 through 200"); return;
            }
            warmup_steps = value.get<unsigned>();
        }
        const bool durable = parsed.body.at("storage") == "DURABLE";
        std::optional<economy::GenesisConfig> direct_genesis;
        json genesis_body;
        if (has_scenario) {
            auto preset = economy::scenario_genesis(parsed.body.at("scenario").get_ref<const std::string&>());
            if (!preset) { send_v1_error(response, request, 400, "INVALID_SCENARIO", "Unknown Sandbox scenario"); return; }
            if (has_seed) {
                const auto& seed = parsed.body.at("seed").get_ref<const std::string&>();
                std::uint64_t value = 0;
                const auto [end, error] = std::from_chars(seed.data(), seed.data() + seed.size(), value);
                if (seed.empty() || seed.size() > 20 || error != std::errc{} || end != seed.data() + seed.size()) {
                    send_v1_error(response, request, 400, "INVALID_SEED", "Scenario seed must be an unsigned 64-bit decimal integer"); return;
                }
                preset->seed = value;
            }
            direct_genesis = std::move(*preset);
        } else if (has_upload) {
            const auto& hash = parsed.body.at("genesis_upload_sha256").get_ref<const std::string&>();
            std::string upload_bytes;
            {
                std::lock_guard lock(genesis_import_mutex_);
                prune_genesis_transfers(revoked_genesis_transfers_);
                const auto transfer = has_transfer ? parsed.body.at("genesis_transfer_id").get<std::string>() : instance_id_;
                if (has_transfer && revoked_genesis_transfers_.contains(transfer)) { send_v1_error(response, request, 409, "GENESIS_TRANSFER_CLOSED", "Genesis transfer is closed"); return; }
                if (has_transfer && revoked_genesis_transfers_.size() >= 1024) { send_v1_error(response, request, 503, "GENESIS_TRANSFER_CAPACITY", "Genesis transfer capacity is full"); return; }
                auto upload = genesis_import_.completed(transfer, hash);
                if (!upload) { send_v1_error(response, request, 409, upload.error().code, upload.error().message); return; }
                upload_bytes = std::move(upload.value());
                if (has_transfer) {
                    revoked_genesis_transfers_[transfer] = std::chrono::steady_clock::now();
                    genesis_import_.discard(transfer, hash);
                }
            }
            auto uploaded_json = detail::parse_json_object(upload_bytes);
            if (!uploaded_json) { send_v1_error(response, request, 400, uploaded_json.code, uploaded_json.message); return; }
            genesis_body = std::move(uploaded_json.body);
        } else genesis_body = parsed.body.at("genesis");
        if (parsed.body.contains("name")) {
            if (!parsed.body.at("name").is_string()) { send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World name must be URL-safe"); return; }
            const auto& name = parsed.body.at("name").get_ref<const std::string&>();
            if (name.empty() || name.size() > 32 || !std::all_of(name.begin(), name.end(), [](unsigned char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
            })) { send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World name must be URL-safe and at most 32 characters"); return; }
            const auto world_id = std::string(durable ? "d-" : "v-") + instance_id_ + "-" + name;
            if (direct_genesis) direct_genesis->world_id = world_id;
            else genesis_body["world_id"] = world_id;
        }
        auto genesis = direct_genesis
            ? common::Result<economy::GenesisConfig>::success(std::move(*direct_genesis))
            : economy::parse_genesis_json(genesis_body.dump());
        if (!genesis) { send_v1_error(response, request, 400, genesis.error().code, genesis.error().message); return; }
        if (genesis.value().tick_size > MAX_ORDER_PRICE || std::any_of(genesis.value().additional_instruments.begin(), genesis.value().additional_instruments.end(),
            [](const auto& instrument) { return instrument.tick_size > MAX_ORDER_PRICE; })) {
            send_v1_error(response, request, 400, "INVALID_TICK_SIZE", "A price increment cannot exceed the maximum order price"); return;
        }
        const auto id = genesis.value().world_id;
        const auto prefix = std::string(durable ? "d-" : "v-") + instance_id_ + "-";
        if (id.size() <= prefix.size() || id.size() > 128 || !id.starts_with(prefix) ||
            !std::all_of(id.begin() + static_cast<std::ptrdiff_t>(prefix.size()), id.end(), [](unsigned char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
            })) {
            send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World IDs must use the current instance prefix and a URL-safe suffix"); return;
        }
        auto created = economy::World::create(std::move(genesis.value()));
        if (!created) { send_v1_error(response, request, 400, created.error().code, created.error().message); return; }
        economy::WarmupReport warmup_report;
        std::filesystem::path checkpoint;
        std::function<void(const std::string&)> after_reservation;
        {
            std::lock_guard lock(worlds_mutex_);
            if (volatile_worlds_.contains(id) || durable_worlds_.contains(id) || archived_worlds_.contains(id) || pending_world_ids_.contains(id) || retired_world_ids_.contains(id) || id == world_route_id_ ||
                (sandbox_ && id == sandbox_->status().world_id)) {
                send_v1_error(response, request, 409, "WORLD_EXISTS", "World ID is already in use or retired"); return;
            }
            if (volatile_worlds_.size() + durable_worlds_.size() + pending_world_ids_.size() >= 8 || retired_world_ids_.size() + volatile_worlds_.size() + pending_world_ids_.size() >= 1024) {
                send_v1_error(response, request, 409, "WORLD_CAPACITY", "Additional world capacity is full"); return;
            }
            if (durable) {
                if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
                if (durable_world_directory_.empty()) {
                    send_v1_error(response, request, 409, "DURABLE_WORLDS_UNAVAILABLE", "Durable world storage is not configured"); return;
                }
                checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
                auto marker = checkpoint; marker += ".archived";
                std::error_code ec;
                const auto marker_status = std::filesystem::symlink_status(marker, ec);
                if ((ec && ec != std::errc::no_such_file_or_directory) || std::filesystem::exists(marker_status)) {
                    send_v1_error(response, request, 409, "WORLD_EXISTS", "World archive marker already exists or cannot be inspected"); return;
                }
            }
            after_reservation = after_world_reservation_for_test_;
            pending_world_ids_.insert(id);
        }
        // Reserve identity and capacity under the registry lock, then run the
        // bounded initialization without blocking reads or commands in other worlds.
        const auto release_reservation = [this, &id](void*) {
            std::lock_guard lock(worlds_mutex_); pending_world_ids_.erase(id);
        };
        const std::unique_ptr<void, decltype(release_reservation)> reservation(this, release_reservation);
        static_cast<void>(reservation);
        if (after_reservation) after_reservation(id);
        std::unique_ptr<economy::SandboxRuntime> initialized;
        if (durable) {
            try {
                auto opened = economy::DurableWorld::create_new(checkpoint, created.value().genesis(), warmup_steps, &warmup_report);
                if (!opened) {
                    if (opened.error().code == "STORAGE_COMMIT_UNCERTAIN") { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; }
                    send_v1_error(response, request, opened.error().code == "WORLD_EXISTS" ? 409 : 503, opened.error().code, opened.error().message); return;
                }
                initialized = std::move(opened.value());
            } catch (...) { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; throw; }
        } else {
            auto runtime = std::make_unique<economy::WorldRuntime>(std::move(created.value()));
            const auto warmed = economy::warm_up(*runtime, warmup_steps);
            if (!warmed) { send_v1_error(response, request, 422, warmed.error().code, warmed.error().message); return; }
            warmup_report = warmed.value();
            initialized = std::move(runtime);
        }
        std::shared_ptr<economy::SandboxRuntime> paced;
        try { paced = std::make_shared<economy::PacedWorld>(std::move(initialized)); }
        catch (...) {
            if (durable) { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; }
            throw;
        }
        {
            std::lock_guard lock(worlds_mutex_);
            if (durable && world_registry_uncertain_) {
                send_v1_error(response, request, 503, "WORLD_REGISTRY_UNCERTAIN", "World creation completed but registry recovery is required; restart before retrying"); return;
            }
            try {
                if (durable) durable_worlds_.emplace(id, std::move(paced));
                else volatile_worlds_.emplace(id, std::move(paced));
            } catch (...) { if (durable) world_registry_uncertain_ = true; throw; }
            pending_world_ids_.erase(id);
        }
        response.set_header("Cache-Control", "no-store");
        if (has_upload && !has_transfer) { std::lock_guard lock(genesis_import_mutex_); genesis_import_.discard(instance_id_, parsed.body.at("genesis_upload_sha256").get<std::string>()); }
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", id},
            {"world_route_id", id}, {"instance_id", instance_id_}, {"durable", durable}, {"revision", warmup_steps},
            {"warmup_steps", warmup_report.steps}, {"warmup_elapsed_ms", warmup_report.elapsed_ms}}, 201);
    });
    server_.Delete(R"(/api/v1/sandbox/worlds/([^/]+))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto id = request.matches[1].str();
        std::shared_ptr<economy::SandboxRuntime> removed;
        bool archived = false;
        bool uncertain = false;
        {
            std::lock_guard lock(worlds_mutex_);
            const auto found = volatile_worlds_.find(id);
            if (found != volatile_worlds_.end()) {
                // Selection leases are acquired under the same mutex.
                if (found->second.use_count() != 1) {
                    send_v1_error(response, request, 409, "WORLD_BUSY", "World is in use; try removal again after current requests finish"); return;
                }
                retired_world_ids_.insert(id);
                removed = std::move(found->second);
                volatile_worlds_.erase(found);
            } else {
                const auto durable = durable_worlds_.find(id);
                if (durable == durable_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Additional world was not found"); return; }
                if (durable->second.use_count() != 1) { send_v1_error(response, request, 409, "WORLD_BUSY", "World is in use; try removal again after current requests finish"); return; }
                if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
                if (archived_worlds_.size() >= 1024) { send_v1_error(response, request, 409, "WORLD_ARCHIVE_CAPACITY", "World archive capacity is full"); return; }
                const auto paused = durable->second->pause();
                if (!paused) { send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "World could not be paused for archiving"); return; }
                const auto status = durable->second->status();
                if (status.storage_uncertain) { send_v1_error(response, request, 409, "SANDBOX_STORAGE_UNCERTAIN", "Reopen the world before archiving"); return; }
                const auto checkpoint = durable->second->export_checkpoint();
                if (!checkpoint || checkpoint.value().revision != status.revision) {
                    send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "Checkpoint could not be verified for archiving"); return;
                }
                const auto digest = persistence::HistoryStore::sha256(checkpoint.value().bytes);
                auto marker = durable_world_directory_ / ("basalt-world-" + id + ".bcp.archived");
                std::error_code ec;
                const auto marker_status = std::filesystem::symlink_status(marker, ec);
                if ((ec && ec != std::errc::no_such_file_or_directory) || std::filesystem::exists(marker_status)) {
                    send_v1_error(response, request, 409, "WORLD_ARCHIVE_EXISTS", "World archive marker already exists or cannot be inspected"); return;
                }
                const auto written = persistence::CheckpointStore(marker).save({status.revision, "basalt-world-archive-v2", id + "\n" + digest});
                if (!written && written.error().code != "STORAGE_COMMIT_UNCERTAIN") {
                    send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "World could not be archived"); return;
                }
                uncertain = !written;
                if (uncertain) world_registry_uncertain_ = true;
                archived_worlds_.emplace(id, ArchivedWorld{status.revision, digest});
                removed = std::move(durable->second);
                durable_worlds_.erase(durable);
                archived = true;
            }
        }
        if (uncertain) { send_v1_error(response, request, 503, "WORLD_ARCHIVE_UNCERTAIN", "Archive durability could not be confirmed; restart before retrying"); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"world_id", id}, {"deleted", true}, {"archived", archived}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/restore)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto id = request.matches[1].str();
        ArchivedWorld entry;
        std::filesystem::path checkpoint;
        {
            std::lock_guard lock(worlds_mutex_);
            if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
            const auto archived = archived_worlds_.find(id);
            if (archived == archived_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Archived world was not found"); return; }
            if (pending_world_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World restoration is already in progress"); return; }
            if (archive_export_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "Archived checkpoint export is in progress"); return; }
            if (volatile_worlds_.size() + durable_worlds_.size() + pending_world_ids_.size() >= 8) { send_v1_error(response, request, 409, "WORLD_CAPACITY", "Additional world capacity is full"); return; }
            entry = archived->second;
            checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
            pending_world_ids_.insert(id);
        }
        const auto release_reservation = [this, &id](void*) { std::lock_guard lock(worlds_mutex_); pending_world_ids_.erase(id); };
        const std::unique_ptr<void, decltype(release_reservation)> reservation(this, release_reservation);
        static_cast<void>(reservation);
        auto restored = open_archived_checkpoint(checkpoint, id, entry.revision, entry.checkpoint_sha256);
        if (!restored) { send_v1_error(response, request, 503, "WORLD_RESTORE_FAILED", restored.error().message); return; }
        auto paced = std::make_shared<economy::PacedWorld>(std::move(restored.value()));
        auto marker = checkpoint; marker += ".archived";
        std::error_code ec;
        if (!std::filesystem::remove(marker, ec) || ec) { send_v1_error(response, request, 503, "WORLD_RESTORE_FAILED", "Archive marker could not be removed"); return; }
        const auto synced = persistence::detail::sync_parent_directory(marker);
        {
            std::lock_guard lock(worlds_mutex_);
            archived_worlds_.erase(id);
            if (!synced || world_registry_uncertain_) { world_registry_uncertain_ = true; send_v1_error(response, request, 503, "WORLD_RESTORE_UNCERTAIN", "Restore durability could not be confirmed; restart before retrying"); return; }
            try { durable_worlds_.emplace(id, std::move(paced)); }
            catch (...) { world_registry_uncertain_ = true; throw; }
            pending_world_ids_.erase(id);
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"world_id", id}, {"world_route_id", id}, {"instance_id", instance_id_}, {"restored", true}});
    });
}

void HttpServer::register_research_archive_routes() {
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/markets/([0-9]+)/research/baseline)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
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
        const auto snapshot = sandbox_->snapshot();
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
        json payload = baseline_payload(run.value(), fast, slow, quantity, slippage, fee, initial_cash, snapshot.storage_uncertain, sandbox_->durable());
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto entries = research_archive_->list();
        if (!entries) { send_v1_error(response, request, 503, entries.error().code, entries.error().message); return; }
        json runs = json::array();
        try {
            for (const auto& entry : entries.value()) {
                const auto bundle = json::parse(entry.bundle);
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto loaded = research_archive_->load(request.matches[2].str());
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        if (request.params.count("view") > 1 || (request.has_param("view") && request.get_param_value("view") != "exact")) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Unsupported research view"); return;
        }
        try {
            auto bundle = json::parse(loaded.value());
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxHistoryChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto world_id = sandbox_->status().world_id;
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::lock_guard lock(history_import_request_mutex_);
        send_json(response, json{{"schema_version", 1}, {"cancelled", history_import_.discard(world_id, validated.body.at("sha256").get<std::string>())}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/import/chunk)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::lock_guard import_guard(research_import_request_mutex_);
        const auto cancelled = research_import_.discard(world_id, validated.body.at("sha256").get<std::string>());
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"cancelled", cancelled}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/research/runs/([0-9a-f]{64})/replay)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        std::unique_lock lock(sandbox_research_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { send_v1_error(response, request, 429, "RESEARCH_BUSY", "A Sandbox research run is already in progress"); return; }
        const auto id = request.matches[2].str();
        const auto loaded = research_archive_->load(id);
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        try {
            const auto bundle = json::parse(loaded.value());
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
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!sandbox_ || !research_archive_) { send_v1_error(response, request, 503, "RESEARCH_ARCHIVE_UNAVAILABLE", "Saved research runs are unavailable"); return; }
        const auto world_id = sandbox_->status().world_id;
        if (!matches_world(request.matches[1].str(), world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto id = request.matches[2].str();
        const auto loaded = research_archive_->load(id);
        if (!loaded) { send_v1_error(response, request, loaded.error().code == "RESEARCH_NOT_FOUND" ? 404 : 503, loaded.error().code, loaded.error().message); return; }
        try {
            const auto bundle = json::parse(loaded.value());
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

void HttpServer::register_sandbox_history_routes() {
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/markets/([0-9]+)/executions)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t instrument = 0, after = 0, before = 0, limit = 100;
        const auto order = request.has_param("order") ? request.get_param_value("order") : "asc";
        if (!parse_unsigned_path(request.matches[2], instrument) || instrument == 0 ||
            request.params.count("after") > 1 || request.params.count("before") > 1 || request.params.count("limit") > 1 || request.params.count("order") > 1 ||
            (order != "asc" && order != "desc") || (order == "asc" && request.has_param("before")) || (order == "desc" && request.has_param("after")) ||
            (request.has_param("after") && !parse_unsigned_path(request.get_param_value("after"), after)) ||
            (request.has_param("before") && !parse_unsigned_path(request.get_param_value("before"), before)) ||
            (request.has_param("limit") && (!parse_unsigned_path(request.get_param_value("limit"), limit) || limit == 0 || limit > 100))) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Valid instrument, cursor and limit are required"); return;
        }
        const auto status = sandbox_->status();
        if (!matches_world(request.matches[1].str(), status.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto history = order == "desc" ? sandbox_->execution_history_reverse(instrument,
            request.has_param("before") ? std::optional<TradeId>{before} : std::nullopt, static_cast<std::size_t>(limit))
            : sandbox_->execution_history(instrument, after, static_cast<std::size_t>(limit));
        if (!history) {
            const auto& error = history.error();
            send_v1_error(response, request, error.code == "INSTRUMENT_NOT_FOUND" ? 404 : 503, error.code, error.message); return;
        }
        json executions = json::array();
        for (const auto& item : history.value().page.executions) executions.push_back({
            {"trade_id", std::to_string(item.trade.trade_id)}, {"price_minor", std::to_string(item.trade.price)},
            {"quantity", std::to_string(item.trade.quantity)}, {"virtual_time_ns", std::to_string(item.trade.timestamp_ns)},
            {"aggressor_side", item.trade.aggressor_side == Side::Buy ? "BUY" : "SELL"}});
        const auto& observed = history.value();
        response.set_header("Cache-Control", "no-store");
        json result{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", observed.world_id},
            {"world_route_id", world_route_id_}, {"instance_id", instance_id_}, {"instrument_id", std::to_string(instrument)},
            {"revision", std::to_string(observed.revision)}, {"virtual_time_ns", std::to_string(observed.virtual_time_ns)},
            {"storage_uncertain", observed.storage_uncertain}, {"executions", std::move(executions)}};
        result[order == "desc" ? "next_before" : "next_after"] = observed.page.next_after ? json(std::to_string(*observed.page.next_after)) : json(nullptr);
        send_json(response, result);
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/participants/([0-9]+)/markets/([0-9]+)/executions)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t participant = 0, instrument = 0, before = 0, limit = 100;
        if (!parse_unsigned_path(request.matches[2], participant) || participant == 0 ||
            !parse_unsigned_path(request.matches[3], instrument) || instrument == 0 ||
            request.params.count("before") > 1 || request.params.count("limit") > 1 ||
            (request.has_param("before") && !parse_unsigned_path(request.get_param_value("before"), before)) ||
            (request.has_param("limit") && (!parse_unsigned_path(request.get_param_value("limit"), limit) || limit == 0 || limit > 100))) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Valid participant, instrument, cursor and scan limit are required"); return;
        }
        const auto status = sandbox_->status();
        if (!matches_world(request.matches[1].str(), status.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const bool indexed = sandbox_->indexed_participant_history_supported();
        if (!indexed && !sandbox_->snapshot().accounts.contains(participant)) { send_v1_error(response, request, 404, "PARTICIPANT_NOT_FOUND", "Sandbox participant was not found"); return; }
        const auto cursor = request.has_param("before") ? std::optional<TradeId>{before} : std::nullopt;
        const auto history = indexed ? sandbox_->participant_execution_history_reverse(participant, instrument, cursor, static_cast<std::size_t>(limit))
                                     : sandbox_->execution_history_reverse(instrument, cursor, static_cast<std::size_t>(limit));
        if (!history) {
            const auto& error = history.error();
            send_v1_error(response, request, error.code == "INSTRUMENT_NOT_FOUND" || error.code == "PARTICIPANT_NOT_FOUND" ? 404 : 503, error.code, error.message); return;
        }
        json executions = json::array();
        const auto participant_id = std::to_string(participant);
        for (const auto& item : history.value().page.executions) {
            const bool buyer = item.buyer_account_id == participant_id;
            if (!buyer && item.seller_account_id != participant_id) continue;
            executions.push_back({{"trade_id", std::to_string(item.trade.trade_id)}, {"order_id", std::to_string(buyer ? item.trade.buy_order_id : item.trade.sell_order_id)},
                {"role", buyer ? "BUYER" : "SELLER"}, {"price_minor", std::to_string(item.trade.price)},
                {"quantity", std::to_string(item.trade.quantity)}, {"virtual_time_ns", std::to_string(item.trade.timestamp_ns)}});
        }
        const auto& observed = history.value();
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"access", "PRIVILEGED_RESEARCH"},
            {"world_id", observed.world_id}, {"world_route_id", world_route_id_}, {"instance_id", instance_id_},
            {"participant_id", participant_id}, {"instrument_id", std::to_string(instrument)},
            {"revision", std::to_string(observed.revision)}, {"virtual_time_ns", std::to_string(observed.virtual_time_ns)},
            {"storage_uncertain", observed.storage_uncertain}, {"index_mode", indexed ? "PARTICIPANT" : "MARKET_SCAN"}, {"scanned", observed.page.executions.size()},
            {"next_before", observed.page.next_after ? json(std::to_string(*observed.page.next_after)) : json(nullptr)}, {"executions", std::move(executions)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/sectors/history)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (request.params.count("sector") != 1 || request.get_param_value("sector").empty()) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Exactly one sector is required"); return;
        }
        const auto sector = request.get_param_value("sector");
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto count = std::count_if(snapshot.genesis.companies.begin(), snapshot.genesis.companies.end(), [&](const auto& company) { return company.sector == sector; });
        if (!count) { send_v1_error(response, request, 404, "SECTOR_NOT_FOUND", "Sandbox sector was not found"); return; }
        const auto history = economy::observe_sector_history(snapshot, sector);
        json points = json::array();
        for (const auto& point : history.points) points.push_back({{"start_ns", std::to_string(point.start_ns)},
            {"market_cap_minor", point.value ? json(std::to_string(*point.value)) : json(nullptr)}, {"status", point.status}, {"priced_companies", point.priced_companies}});
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", selection.route}, {"instance_id", instance_id_}, {"sector", sector}, {"currency", snapshot.genesis.currency},
            {"company_count", count}, {"revision", std::to_string(snapshot.revision)}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"source_history_truncated", history.source_history_truncated},
            {"earlier_points_omitted", history.earlier_points_omitted}, {"interval_ns", "60000000000"}, {"points", std::move(points)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/indices/([0-9]+)/history)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t id = 0;
        if (!parse_unsigned_path(request.matches[2], id) || id == 0) { send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive index ID is required"); return; }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return; }
        const auto index = std::find_if(snapshot.genesis.indices.begin(), snapshot.genesis.indices.end(), [id](const auto& item) { return item.index_id == id; });
        if (index == snapshot.genesis.indices.end()) { send_v1_error(response, request, 404, "INDEX_NOT_FOUND", "Sandbox index was not found"); return; }
        const auto history = economy::observe_index_history(snapshot, *index);
        json points = json::array();
        for (const auto& point : history.points) points.push_back({{"start_ns", std::to_string(point.start_ns)},
            {"value", point.value ? json(std::to_string(*point.value)) : json(nullptr)}, {"status", point.status}, {"priced_companies", point.priced_companies}});
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", snapshot.genesis.world_id},
            {"world_route_id", selection.route}, {"instance_id", instance_id_}, {"index_id", std::to_string(id)},
            {"revision", std::to_string(snapshot.revision)}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)},
            {"storage_uncertain", snapshot.storage_uncertain}, {"source_history_truncated", history.source_history_truncated},
            {"earlier_points_omitted", history.earlier_points_omitted}, {"interval_ns", "60000000000"}, {"points", std::move(points)}});
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/markets/([0-9]+)/history\.(csv|json))", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        std::uint64_t instrument = 0;
        if (!parse_unsigned_path(request.matches[2], instrument) || instrument == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Positive instrument ID is required"); return;
        }
        const auto snapshot = sandbox_->snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto exported = economy::export_history(snapshot, instrument);
        if (!exported) {
            send_v1_error(response, request, exported.error().code == "INSTRUMENT_NOT_FOUND" ? 404 : 422,
                exported.error().code, exported.error().message); return;
        }
        response.set_header("Cache-Control", "no-store");
        if (request.matches[3] == "json") {
            std::string symbol = snapshot.genesis.asset_symbol;
            Price tick = snapshot.genesis.tick_size;
            if (instrument != snapshot.genesis.instrument_id) {
                const auto definition = std::find_if(snapshot.genesis.additional_instruments.begin(), snapshot.genesis.additional_instruments.end(),
                    [instrument](const auto& item) { return item.instrument_id == instrument; });
                if (definition == snapshot.genesis.additional_instruments.end()) {
                    send_v1_error(response, request, 404, "INSTRUMENT_NOT_FOUND", "Sandbox instrument was not found"); return;
                }
                symbol = definition->symbol; tick = definition->tick_size;
            }
            response.set_header("Content-Disposition", "attachment; filename=basalt-sandbox-history.json");
            const auto csv_sha256 = persistence::HistoryStore::sha256(exported.value().csv);
            send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"source", "SYNTHETIC_VIRTUAL_TIME"},
                {"world_id", snapshot.genesis.world_id}, {"world_route_id", world_route_id_}, {"instance_id", instance_id_},
                {"world_revision", std::to_string(snapshot.revision)}, {"virtual_time_ns", std::to_string(snapshot.virtual_time_ns)},
                {"seed", std::to_string(snapshot.genesis.seed)}, {"instrument_id", std::to_string(instrument)},
                {"currency", snapshot.genesis.currency}, {"currency_decimals", snapshot.genesis.currency_decimals},
                {"symbol", symbol}, {"tick_size_minor", std::to_string(tick)}, {"price_scale", std::to_string(common::PRICE_SCALE)},
                {"virtual_time_offset_ns", "2"}, {"bar_count", exported.value().bar_count},
                {"history_truncated", exported.value().history_truncated}, {"world_durable", sandbox_->durable()},
                {"storage_uncertain", snapshot.storage_uncertain}, {"csv_sha256", csv_sha256},
                {"dataset_csv", std::move(exported.value().csv)}});
            return;
        }
        response.set_header("Content-Disposition", "attachment; filename=\"sandbox-virtual-history.csv\"");
        response.set_header("X-Basalt-Time-Basis", "virtual-nanoseconds");
        response.set_header("X-Basalt-Virtual-Time-Offset-Ns", "2");
        response.set_header("X-Basalt-World-Revision", std::to_string(snapshot.revision));
        response.set_header("X-Basalt-Storage-Uncertain", snapshot.storage_uncertain ? "true" : "false");
        response.set_header("X-Basalt-World-Durability", !sandbox_->durable() ? "volatile" : snapshot.storage_uncertain ? "uncertain" : "checkpoint-backed");
        response.set_header("X-Basalt-Instrument-Id", std::to_string(instrument));
        response.set_header("X-Basalt-Price-Scale", std::to_string(common::PRICE_SCALE));
        response.set_header("X-Basalt-History-Truncated", exported.value().history_truncated ? "true" : "false");
        response.set_content(exported.value().csv, "text/csv; charset=utf-8");
    });
}

void HttpServer::register_sandbox_export_routes() {
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/genesis\.json)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto snapshot = sandbox_->genesis_snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto genesis_json = economy::serialize_genesis_json(snapshot.genesis);
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-sandbox-genesis.json");
        response.set_header("X-Basalt-Genesis-SHA256", persistence::HistoryStore::sha256(genesis_json));
        response.set_content(genesis_json, "application/json; charset=utf-8");
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/archive/checkpoint\.bcp)", [this](const httplib::Request& request, httplib::Response& response) {
        bool expected = false;
        const auto busy = checkpoint_export_busy_;
        if (!busy->compare_exchange_strong(expected, true)) {
            send_v1_error(response, request, 429, "CHECKPOINT_EXPORT_BUSY", "Another checkpoint export is in progress"); return;
        }
        const auto permit = std::shared_ptr<void>(nullptr, [busy](void*) { busy->store(false); });
        const auto id = request.matches[1].str();
        ArchivedWorld entry;
        std::filesystem::path checkpoint;
        {
            std::lock_guard lock(worlds_mutex_);
            if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before exporting archived worlds"); return; }
            const auto archived = archived_worlds_.find(id);
            if (archived == archived_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Archived world was not found"); return; }
            if (pending_world_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World restoration is in progress"); return; }
            entry = archived->second;
            checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
            archive_export_ids_.insert(id);
        }
        const auto release_export = [this, &id](void*) { std::lock_guard lock(worlds_mutex_); archive_export_ids_.erase(id); };
        const std::unique_ptr<void, decltype(release_export)> reservation(this, release_export);
        static_cast<void>(reservation);
        std::optional<economy::CheckpointExport> exported;
        auto world = open_archived_checkpoint(checkpoint, id, entry.revision, entry.checkpoint_sha256, &exported);
        if (!world) { send_v1_error(response, request, 503, "CHECKPOINT_EXPORT_FAILED", world.error().message); return; }
        const auto revision = exported->revision;
        const bool checksummed = !entry.checkpoint_sha256.empty();
        const auto checksum = entry.checkpoint_sha256;
        const auto bytes = std::make_shared<std::string>(std::move(exported->bytes));
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-archived-checkpoint.bcp");
        response.set_header("X-Basalt-World-Revision", std::to_string(revision));
        response.set_header("X-Basalt-Archive-Checksum", checksummed ? "verified" : "legacy-unavailable");
        if (checksummed) response.set_header("X-Basalt-Archive-SHA256", checksum);
        response.set_content_provider(bytes->size(), "application/octet-stream", [bytes, permit](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            static_cast<void>(permit);
            if (offset > bytes->size() || length > bytes->size() - offset) return false;
            return sink.write(bytes->data() + offset, length);
        });
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/checkpoint\.bcp)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        if (!sandbox_->checkpoint_export_supported()) {
            send_v1_error(response, request, 409, "CHECKPOINT_EXPORT_UNAVAILABLE", "This world has no exportable checkpoint"); return;
        }
        bool expected = false;
        const auto busy = checkpoint_export_busy_;
        if (!busy->compare_exchange_strong(expected, true)) {
            send_v1_error(response, request, 429, "CHECKPOINT_EXPORT_BUSY", "Another checkpoint export is in progress"); return;
        }
        const auto permit = std::shared_ptr<void>(nullptr, [busy](void*) { busy->store(false); });
        auto exported = sandbox_->export_checkpoint();
        if (!exported && exported.error().code == "STORAGE_COMMIT_UNCERTAIN") {
            send_v1_error(response, request, 409, "SANDBOX_STORAGE_UNCERTAIN", "Reopen the Sandbox before exporting its checkpoint"); return;
        }
        if (!exported) { send_v1_error(response, request, 503, "CHECKPOINT_EXPORT_FAILED", "Checkpoint could not be exported"); return; }
        auto bytes = std::make_shared<std::string>(std::move(exported.value().bytes));
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-sandbox-checkpoint.bcp");
        response.set_header("X-Basalt-World-Revision", std::to_string(exported.value().revision));
        response.set_header("X-Basalt-Storage-Uncertain", exported.value().storage_uncertain ? "true" : "false");
        response.set_content_provider(bytes->size(), "application/octet-stream", [bytes, permit](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            static_cast<void>(permit);
            if (offset > bytes->size() || length > bytes->size() - offset) return false;
            return sink.write(bytes->data() + offset, length);
        });
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/integrity)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto report = sandbox_->integrity();
        send_json(response, json{{"schema_version", 1}, {"world_id", report.world_id}, {"revision", report.revision},
            {"ledger_ok", report.ledger_ok}, {"exchange_ok", report.exchange_ok}, {"storage_uncertain", report.storage_uncertain}});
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

void HttpServer::register_sandbox_command_routes() {
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/(play|pause))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const bool play = request.matches[2].str() == "play";
        auto validated = detail::validate_mutation_body(request.body, play ? detail::MutationBodySchema::SandboxPlay : detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        std::uint64_t speed = 0;
        if (play) static_cast<void>(json_unsigned_value(validated.body.at("speed"), speed));
        const auto result = play ? sandbox_->play(static_cast<unsigned>(speed)) : sandbox_->pause();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"clock_mode", play ? "RUNNING" : "PAUSED"}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/step)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxStep);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (validated.body.contains("count") && validated.body.at("count") != 1) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Only one step is supported"); return;
        }
        const auto result = validated.body.contains("expected_revision")
            ? sandbox_->step_if_revision(validated.body.at("expected_revision").get<std::uint64_t>()) : sandbox_->step();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"advanced_ns", 1000000000}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/checkpoint/compact)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto result = sandbox_->compact_checkpoint();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"compacted", true}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/orders)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxOrder);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto& body = validated.body;
        std::uint64_t participant = 0, id = 0, quantity = 0;
        std::int64_t price = 0;
        Side side{};
        static_cast<void>(sandbox_identifier_value(body.at("participant_id"), participant));
        static_cast<void>(sandbox_identifier_value(body.at("id"), id));
        static_cast<void>(json_unsigned_value(body.at("quantity"), quantity));
        static_cast<void>(json_signed_range(body.at("price"), 1, MAX_ORDER_PRICE, price));
        static_cast<void>(parse_side(body.at("side").get<std::string>(), side));
        std::uint64_t instrument = 0;
        if (body.contains("instrument_id")) static_cast<void>(sandbox_identifier_value(body.at("instrument_id"), instrument));
        const bool market = body.at("type") == "MARKET";
        const auto result = market ? sandbox_->submit_protected(instrument, participant, id, side, price, quantity)
                                   : sandbox_->submit_instrument(instrument, participant, id, side, price, quantity);
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        const bool stp_cancelled = !result.value().stp_cancellations.empty();
        send_json(response, json{{"schema_version", 1}, {"order_id", sandbox_exact_integer(id)},
            {"instrument_id", sandbox_exact_integer(result.value().instrument_id)}, {"status", std::string(to_string(stp_cancelled ? OrderStatus::Cancelled : result.value().status))},
            {"filled_quantity", result.value().filled_quantity}, {"remaining_quantity", stp_cancelled ? 0 : result.value().remaining_quantity},
            {"cancellation_reason", stp_cancelled ? json("SELF_TRADE_PREVENTION") : market && result.value().status == OrderStatus::Cancelled ? json("UNFILLED_IMMEDIATE") : json(nullptr)}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/orders/([0-9]+)/cancel)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* sandbox_ = selection.runtime;
        [[maybe_unused]] const auto& world_route_id_ = selection.route;
        if (!sandbox_) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), sandbox_->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxCancel);
        std::uint64_t id = 0, participant = 0;
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!parse_unsigned_path(request.matches[2], id) || id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Order ID must be positive"); return;
        }
        static_cast<void>(sandbox_identifier_value(validated.body.at("participant_id"), participant));
        const auto result = sandbox_->cancel(participant, id);
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"order_id", sandbox_exact_integer(id)}, {"status", "CANCELLED"}});
    });
}

void HttpServer::configure_request_guards() {
    server_.new_task_queue = [] { return new httplib::ThreadPool(8, 8, 32); };
#ifdef BASALT_FRONTEND_DIST_DIR
    static_cast<void>(server_.set_mount_point("/assets", BASALT_FRONTEND_DIST_DIR "/assets"));
#endif
    // Transport policy for every request (UI, assets and API): loopback Host only
    // (DNS-rebinding defence), allowlisted Origin when present, and JSON media type
    // for state-changing methods. Read and preflight requests are guarded before
    // routing even if framed with a body, including static-file responses. For
    // mutations with bodies, handlers guard after cpp-httplib reads the bounded
    // body so Winsock does not reset the connection with unread bytes.
    server_.set_pre_routing_handler([this](const httplib::Request& request, httplib::Response& response) {
        const bool has_body = (request.has_header("Content-Length") &&
                               request.get_header_value("Content-Length") != "0") ||
                              request.has_header("Transfer-Encoding");
        const bool read_or_preflight = request.method == "GET" || request.method == "HEAD" || request.method == "OPTIONS";
        if (has_body && !read_or_preflight) return httplib::Server::HandlerResponse::Unhandled;
        return guard_request(request, response) ? httplib::Server::HandlerResponse::Unhandled
                                                : httplib::Server::HandlerResponse::Handled;
    });

    server_.set_error_handler([this](const httplib::Request& request, httplib::Response& response) {
        if (response.status == 403 || response.status == 415 || response.has_header("Vary")) return;
        (void)guard_request(request, response);
    });
}

void HttpServer::register_ui_routes() {
    server_.Get("/", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(ui_html(), "text/html; charset=utf-8");
        response.set_header("Content-Security-Policy",
            "default-src 'self'; base-uri 'self'; object-src 'none'; frame-ancestors 'none'; "
            "form-action 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
            "img-src 'self' data: blob:; font-src 'self' data:; connect-src 'self'");
    });

    server_.Get("/legacy.css", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(embedded::LEGACY_CSS, "text/css; charset=utf-8");
    });

    server_.Get("/legacy.js", [](const httplib::Request&, httplib::Response& response) {
        response.set_content(embedded::LEGACY_JS, "text/javascript; charset=utf-8");
    });

    server_.Options(R"(/api/.*)", [](const httplib::Request& request, httplib::Response& response) {
        response.status = 204;
        if (request.has_header("Origin")) set_preflight_headers(response);
    });
}

void HttpServer::register_platform_routes() {
    server_.Get("/api/v1/health", [this](const httplib::Request&, httplib::Response& response) {
        const auto elapsed = std::chrono::steady_clock::now() - start_time_;
        const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(elapsed).count();
        const bool connected = platform_runner_ != nullptr;
        send_json(response, json{{"schema_version", 1},
                                 {"state", connected ? "OK" : "DEGRADED"},
                                 {"version", "1.0.0"},
                                 {"uptime_seconds", std::max<std::int64_t>(0, uptime)},
                                 {"storage", "in_memory_session"},
                                 {"websocket_available", false},
                                 {"paper_trading_writable", false},
                                 {"message", connected
                                     ? "REST v1 connected; WebSocket streaming is unavailable in this server build"
                                     : "HTTP server is running without a platform read model"}});
    });

    server_.Get("/api/v1/market/watch", [this](const httplib::Request& request,
                                                  httplib::Response& response) {
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE",
                          "Market data read model is not connected");
            return;
        }
        json instruments = json::array();
        for (const auto& item : platform_runner_->market_watch()) instruments.push_back(market_row(item));
        send_json(response, json{{"schema_version", 1}, {"instruments", std::move(instruments)}});
    });

    server_.Get(R"(/api/v1/instruments/([^/]+)/snapshot)",
                [this](const httplib::Request& request, httplib::Response& response) {
        std::size_t depth = 20;
        if (!parse_bounded_depth(request, depth)) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "depth must be an integer from 1 to 200");
            return;
        }
        static_cast<void>(depth);
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE",
                          "Instrument snapshot read model is not connected");
            return;
        }
        common::InstrumentId instrument_id = 0;
        if (!parse_unsigned_path(request.matches[1], instrument_id) || instrument_id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Instrument ID must be a positive integer");
            return;
        }
        const auto snapshot = platform_runner_->market_snapshot(instrument_id);
        if (!snapshot) {
            send_v1_error(response, request, 404, snapshot.error().code, snapshot.error().message);
            return;
        }
        const auto& event = snapshot.value().event;
        const auto row = market_row(snapshot.value());
        json quote{{"instrumentId", std::to_string(instrument_id)},
                   {"lastPrice", row.at("lastPrice")}, {"bidPrice", row.at("bidPrice")},
                   {"askPrice", row.at("askPrice")}, {"spread", row.at("spread")},
                   {"source", row.at("source")}, {"quality", row.at("quality")},
                   {"eventTimeNs", row.at("eventTimeNs")}, {"receiveTimeNs", row.at("receiveTimeNs")},
                   {"eventSeq", event && event->provider_sequence ? json(*event->provider_sequence) : json(0)}};
        const json book{{"instrumentId", std::to_string(instrument_id)}, {"priceUnit", "MICRO_INR"},
                        {"bids", json::array()}, {"asks", json::array()},
                        {"restingOrders", json::array()}, {"bestBid", row.at("bidPrice")},
                        {"bestAsk", row.at("askPrice")}, {"spread", row.at("spread")}};
        json trades = json::array();
        for (const auto& fill : platform_runner_->recent_fills(200)) {
            if (fill.instrument_id == instrument_id) trades.push_back(trade_json(fill));
        }
        const json event_sequence = quote.at("eventSeq");
        send_json(response, json{{"schema_version", 1}, {"quote", std::move(quote)},
                                 {"depth", json{{"bids", json::array()}, {"asks", json::array()}}},
                                 {"book", book}, {"trades", std::move(trades)},
                                 {"activity", json::array()}, {"sequence", event_sequence}});
    });

    server_.Get(R"(/api/v1/instruments/([^/]+))",
                [this](const httplib::Request& request, httplib::Response& response) {
        common::InstrumentId instrument_id = 0;
        if (!parse_unsigned_path(request.matches[1], instrument_id) || instrument_id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Instrument ID must be a positive integer");
            return;
        }
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE",
                          "Instrument catalog is not connected");
            return;
        }
        const auto found = platform_runner_->market_snapshot(instrument_id);
        if (!found) {
            send_v1_error(response, request, 404, found.error().code, found.error().message);
            return;
        }
        const auto& instrument = found.value().instrument;
        json sessions = json::array();
        for (const auto& session : instrument.sessions)
            sessions.push_back({{"openLocal", session.open_local}, {"closeLocal", session.close_local}});
        json mappings = json::array();
        for (const auto& mapping : instrument.provider_mappings)
            mappings.push_back({{"provider", mapping.provider}, {"providerKey", mapping.provider_key},
                                {"validFromNs", mapping.valid_from_ns},
                                {"validToNs", mapping.valid_to_ns ? json(*mapping.valid_to_ns) : json(nullptr)}});
        send_json(response, json{{"schema_version", 1}, {"instrumentId", std::to_string(instrument.id)},
                                 {"exchange", std::string(market_data::to_string(instrument.exchange))},
                                 {"segment", instrument.segment}, {"symbol", instrument.symbol},
                                 {"displaySymbol", instrument.display_symbol}, {"currency", instrument.currency},
                                 {"timezone", instrument.timezone}, {"priceUnit", "MICRO_INR"},
                                 {"tickSizeMicro", instrument.tick_size_micro}, {"lotSize", instrument.lot_size},
                                 {"quantityStep", instrument.quantity_step}, {"active", instrument.active},
                                 {"sessions", std::move(sessions)}, {"providerMappings", std::move(mappings)},
                                 {"mappingStatus", instrument.provider_mappings.empty() ? "UNMAPPED" : "MAPPED"}});
    });

    server_.Get(R"(/api/v1/portfolio/([^/]+))",
                [this](const httplib::Request& request, httplib::Response& response) {
        common::AccountId account_id = 0;
        if (!parse_unsigned_path(request.matches[1], account_id) || account_id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Account ID must be a positive integer");
            return;
        }
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE", "Portfolio read model is not connected");
            return;
        }
        const auto portfolio = platform_runner_->portfolio(account_id);
        if (!portfolio) {
            const int status = portfolio.error().code == "ACCOUNT_NOT_FOUND" ? 404 : 500;
            send_v1_error(response, request, status, portfolio.error().code, portfolio.error().message);
            return;
        }
        std::int64_t market_value = 0;
        bool all_positions_marked = true;
        json positions = json::array();
        for (const auto& [instrument_id, position] : portfolio.value().positions) {
            if (position.mark_micro) {
                const auto value = common::checked_multiply(*position.mark_micro, position.quantity);
                if (value) {
                    const auto total = common::checked_add(market_value, value.value());
                    if (total) market_value = total.value();
                    else all_positions_marked = false;
                } else all_positions_marked = false;
            } else all_positions_marked = false;
            positions.push_back({{"instrumentId", std::to_string(instrument_id)},
                                 {"quantity", position.quantity},
                                 {"averageCostMicro", position.average_cost_micro},
                                 {"markMicro", position.mark_micro ? json(*position.mark_micro) : json(nullptr)},
                                 {"markSource", position.mark_source}});
        }
        json equity = nullptr;
        if (all_positions_marked) {
            const auto calculated = common::checked_add(portfolio.value().cash_balance_micro, market_value);
            if (calculated) equity = calculated.value();
        }
        send_json(response, json{{"schema_version", 1}, {"accountId", std::to_string(account_id)},
                                 {"cashMicro", portfolio.value().cash_balance_micro},
                                 {"equityMicro", std::move(equity)},
                                 {"realizedPnlMicro", portfolio.value().realized_pnl_micro},
                                 {"unrealizedPnlMicro", portfolio.value().unrealized_pnl_micro},
                                 {"feesMicro", portfolio.value().total_fees_micro},
                                 {"positions", std::move(positions)}, {"dataAgeNs", nullptr}});
    });

    server_.Get(R"(/api/v1/risk/([^/]+))",
                [this](const httplib::Request& request, httplib::Response& response) {
        common::AccountId account_id = 0;
        if (!parse_unsigned_path(request.matches[1], account_id) || account_id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Account ID must be a positive integer");
            return;
        }
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE", "Risk read model is not connected");
            return;
        }
        const auto state = platform_runner_->snapshot();
        if (!state) {
            send_v1_error(response, request, 500, state.error().code, state.error().message);
            return;
        }
        if (state.value().portfolio.account_id != account_id) {
            send_v1_error(response, request, 404, "ACCOUNT_NOT_FOUND", "Risk read model is available only for the active paper account");
            return;
        }
        const auto& limits = state.value().risk_limits;
        const json limit_rows = json::array({
            json{{"name", "Max order quantity"}, {"used", nullptr}, {"limit", limits.max_order_quantity}, {"unit", "shares"}},
            json{{"name", "Max position quantity"}, {"used", nullptr}, {"limit", limits.max_position_quantity}, {"unit", "shares"}},
            json{{"name", "Max order notional"}, {"used", nullptr}, {"limit", limits.max_order_notional_micro}, {"unit", "micro-INR"}},
            json{{"name", "Max gross exposure"}, {"used", nullptr}, {"limit", limits.max_gross_exposure_micro}, {"unit", "micro-INR"}},
            json{{"name", "Max open orders"}, {"used", nullptr}, {"limit", limits.max_open_orders}, {"unit", "orders"}}
        });
        json rejections = json::array();
        const auto& recent_rejections = state.value().risk_rejection_events;
        const auto first_rejection = recent_rejections.size() > 100 ? recent_rejections.size() - 100 : 0;
        for (auto index = first_rejection; index < recent_rejections.size(); ++index) {
            const auto& [code, event_sequence] = recent_rejections[index];
            rejections.push_back({{"code", code}, {"message", code}, {"eventSeq", event_sequence}});
        }
        send_json(response, json{{"schema_version", 1}, {"killSwitch", state.value().execution_halted},
                                 {"limits", limit_rows}, {"rejections", std::move(rejections)}});
    });

    server_.Get("/api/v1/trades", [this](const httplib::Request& request, httplib::Response& response) {
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE", "Trade read model is not connected");
            return;
        }
        std::uint64_t limit = 100;
        if (request.params.count("limit") > 1 ||
            (request.has_param("limit") &&
             (!parse_unsigned_path(request.get_param_value("limit"), limit) || limit == 0 || limit > 200))) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "limit must be an integer from 1 to 200");
            return;
        }
        std::optional<common::InstrumentId> instrument_filter;
        if (request.params.count("instrument_id") > 1) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "instrument_id must not be repeated");
            return;
        }
        if (request.has_param("instrument_id")) {
            common::InstrumentId id = 0;
            if (!parse_unsigned_path(request.get_param_value("instrument_id"), id) || id == 0) {
                send_v1_error(response, request, 400, "INVALID_ARGUMENT", "instrument_id must be a positive integer");
                return;
            }
            instrument_filter = id;
        }
        json trades = json::array();
        for (const auto& fill : platform_runner_->recent_fills(200)) {
            if (!instrument_filter || fill.instrument_id == *instrument_filter) {
                trades.push_back(trade_json(fill));
                if (trades.size() >= limit) break;
            }
        }
        send_json(response, json{{"schema_version", 1}, {"trades", std::move(trades)}});
    });

    server_.Get("/api/v1/system/metrics", [this](const httplib::Request& request,
                                                    httplib::Response& response) {
        if (platform_runner_ == nullptr) {
            send_v1_error(response, request, 503, "PLATFORM_UNAVAILABLE", "Runtime metrics are not connected");
            return;
        }
        const auto metrics = platform_runner_->telemetry();
        const auto& pipeline = metrics.pipeline;
        const auto& bus = metrics.event_bus;
        send_json(response, json{{"schema_version", 1}, {"stages", json::array()},
                                 {"eventRate", nullptr},
                                 {"queueDepth", bus.durable_depth + bus.quote_depth},
                                 {"replacements", bus.quote_replacements},
                                 {"dropped", bus.quote_overflows + bus.durable_timeouts},
                                 {"duplicates", pipeline.duplicates}, {"outOfOrder", pipeline.out_of_order},
                                 {"received", pipeline.received}, {"accepted", pipeline.accepted},
                                 {"invalid", pipeline.invalid}});
    });

    server_.Get("/api/v1/stream", [](const httplib::Request& request, httplib::Response& response) {
        send_v1_error(response, request, 501, "STREAM_UNAVAILABLE",
                      "The current cpp-httplib gateway has no WebSocket upgrade support");
    });
}

void HttpServer::register_legacy_routes() {
    server_.Get("/api/state", [this](const httplib::Request& request, httplib::Response& response) {
        std::size_t depth = 20;
        if (request.params.count("depth") > 1) {
            send_json(response, error_json("depth must not be repeated"), 400);
            return;
        }
        if (request.has_param("depth")) {
            std::uint64_t requested = 0;
            if (!parse_unsigned_path(request.get_param_value("depth"), requested)) {
                send_json(response, error_json("depth must be a non-negative integer"), 400);
                return;
            }
            depth = static_cast<std::size_t>(std::min<std::uint64_t>(requested, 100));
        }

        json payload;
        const auto view = simulation_.inspect(depth, 50, 50);
        const auto& snapshot = view.book;
        const auto& stats = view.stats;
        const auto& trades = view.trades;
        const auto& activity = view.activity;
        payload["market"] = {
                {"best_bid", snapshot.best_bid}, {"has_best_bid", snapshot.has_best_bid},
                {"best_bid_volume", snapshot.best_bid_volume},
                {"best_ask", snapshot.best_ask}, {"has_best_ask", snapshot.has_best_ask},
                {"best_ask_volume", snapshot.best_ask_volume},
                {"spread", snapshot.spread}, {"has_spread", snapshot.has_spread},
                {"last_trade_price", stats.last_trade_price},
                {"has_last_trade_price", stats.has_last_trade_price},
                {"last_trade_quantity", stats.last_trade_quantity},
                {"total_volume_traded", stats.total_volume_traded},
                {"total_trades_executed", stats.total_trades_executed},
                {"total_orders_submitted", stats.total_orders_submitted},
                {"total_orders_rejected", stats.total_orders_rejected},
                {"total_orders_cancelled", stats.total_orders_cancelled},
                {"active_order_count", stats.active_order_count},
                {"bid_level_count", stats.bid_level_count}, {"ask_level_count", stats.ask_level_count}
            };
            payload["book"] = {
                {"bids", to_json_array(snapshot.bids, [](const auto& level) { return to_json(level); })},
                {"asks", to_json_array(snapshot.asks, [](const auto& level) { return to_json(level); })},
                {"resting_orders", to_json_array(snapshot.resting_orders,
                                                   [](const auto& order) { return to_json(order); })}
            };
            payload["trades"] = to_json_array(trades, [](const auto& trade) { return to_json(trade); });
        payload["activity"] = to_json_array(activity,
                                            [](const auto& record) { return to_json(record); });
        send_json(response, payload);
    });

    server_.Post("/api/orders", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto validation = detail::validate_mutation_body(request.body, detail::MutationBodySchema::Order);
        if (!validation) {
            send_request_error(response, validation.code, validation.message);
            return;
        }
        json body = std::move(validation.body);

        OrderRequest order{};
        if (body.contains("id") && !json_unsigned_value(body.at("id"), order.id)) {
            send_request_error(response, "INVALID_FIELD", "id must be an unsigned integer");
            return;
        }
        if (!body.at("side").is_string() || body.at("side").get_ref<const std::string&>().size() > 8) {
            send_request_error(response, "INVALID_FIELD", "side must be BUY or SELL");
            return;
        }
        if (!parse_side(body.at("side").get<std::string>(), order.side)) {
            send_request_error(response, "INVALID_FIELD", "side must be BUY or SELL");
            return;
        }
        if (!body.at("type").is_string() || body.at("type").get_ref<const std::string&>().size() > 8) {
            send_request_error(response, "INVALID_FIELD", "type must be LIMIT or MARKET");
            return;
        }
        if (!parse_order_type(body.at("type").get<std::string>(), order.type)) {
            send_request_error(response, "INVALID_FIELD", "type must be LIMIT or MARKET");
            return;
        }
        std::uint64_t quantity = 0;
        if (!json_unsigned_range(body.at("quantity"), 1, MAX_ORDER_QUANTITY, quantity)) {
            send_request_error(response, "INVALID_FIELD", "quantity must be an integer between 1 and 1000000000");
            return;
        }
        order.quantity = quantity;
        if (order.type == OrderType::Limit) {
            if (!body.contains("price")) {
                send_request_error(response, "INVALID_FIELD", "LIMIT orders require an integer price");
                return;
            }
            if (!json_signed_range(body.at("price"), 1, MAX_ORDER_PRICE, order.price)) {
                send_request_error(response, "INVALID_FIELD", "price must be an integer between 1 and 1000000000000");
                return;
            }
        } else if (body.contains("price")) {
            std::int64_t market_price = 0;
            if (!json_signed_range(body.at("price"), 0, 0, market_price)) {
                send_request_error(response, "INVALID_FIELD", "MARKET order price, when present, must be zero");
                return;
            }
        }

        json result_json;
        int status_code = 200;
        {
            const OrderResult result = simulation_.submit_order(order);
            result_json = {
                {"order_id", result.order_id},
                {"status", std::string(basalt::to_string(result.status))},
                {"initial_quantity", result.initial_quantity},
                {"filled_quantity", result.filled_quantity},
                {"remaining_quantity", result.remaining_quantity},
                {"sequence", result.sequence}, {"message", result.message},
                {"trades", to_json_array(result.trades,
                                           [](const auto& trade) { return to_json(trade); })}
            };
            if (result.status == OrderStatus::Rejected) status_code = 400;
        }
        send_json(response, result_json, status_code);
    });

    server_.Delete(R"(/api/orders/(\d+))",
        [this](const httplib::Request& request, httplib::Response& response) {
            if (!guard_request(request, response)) return;
            if (!request.body.empty()) {
                send_request_error(response, "INVALID_SCHEMA", "DELETE order requests do not accept a body");
                return;
            }
            if (request.matches.size() < 2) {
                send_json(response, error_json("Order ID is required"), 400);
                return;
            }
            std::uint64_t id = 0;
            if (!parse_unsigned_path(request.matches[1].str(), id)) {
                send_json(response, error_json("Order ID must be numeric"), 400);
                return;
            }
            CancelResult result;
            result = simulation_.cancel_order(id);
            send_json(response, {
                {"order_id", result.order_id}, {"success", result.success},
                {"status", std::string(basalt::to_string(result.status))},
                {"cancelled_price", result.cancelled_price},
                {"cancelled_quantity", result.cancelled_quantity},
                {"sequence", result.sequence}, {"message", result.message}
            }, result.success ? 200 : 404);
        });

    server_.Post("/api/sim/step", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto validation = detail::validate_mutation_body(request.body, detail::MutationBodySchema::Step);
        if (!validation) {
            send_request_error(response, validation.code, validation.message);
            return;
        }
        json body = std::move(validation.body);
        std::size_t count = 1;
        if (body.contains("count")) {
            std::uint64_t requested = 0;
            if (!json_unsigned_range(body.at("count"), 1, 500, requested)) {
                send_request_error(response, "INVALID_FIELD", "count must be an integer between 1 and 500");
                return;
            }
            count = static_cast<std::size_t>(requested);
        }

        std::size_t trades_generated = 0;
        std::vector<OrderRequest> requests;
        requests.reserve(count);
        {
            std::lock_guard<std::mutex> lock(simulation_rng_mutex_);
            for (std::size_t i = 0; i < count; ++i) {
                const Side side = (simulation_rng_() & 1U) == 0 ? Side::Buy : Side::Sell;
                const bool market = simulation_rng_() % 100 < 8;
                const Quantity quantity = 10 + simulation_rng_() % 91;
                Price price = 0;
                if (!market) {
                    const Price offset = static_cast<Price>(10 + simulation_rng_() % 41);
                    const bool aggressive = simulation_rng_() % 100 < 15;
                    if (side == Side::Buy) price = aggressive ? 10000 + offset : 10000 - offset;
                    else price = aggressive ? 10000 - offset : 10000 + offset;
                }
                requests.push_back(OrderRequest{
                    0, side, market ? OrderType::Market : OrderType::Limit, price, quantity});
            }
        }
        const auto results = simulation_.submit_batch(std::move(requests));
        for (const auto& result : results) trades_generated += result.trades.size();
        const std::size_t active_orders = simulation_.stats().active_order_count;
        send_json(response, {{"executed", count}, {"active_orders", active_orders},
                             {"trades_generated", trades_generated}});
    });

    server_.Post("/api/reset", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto validation = detail::validate_mutation_body(request.body, detail::MutationBodySchema::Reset);
        if (!validation) {
            send_request_error(response, validation.code, validation.message);
            return;
        }
        json body = std::move(validation.body);
        bool seed_demo = false;
        if (body.contains("seed_demo")) {
            if (!body.at("seed_demo").is_boolean()) {
                send_request_error(response, "INVALID_FIELD", "seed_demo must be a boolean");
                return;
            }
            seed_demo = body.at("seed_demo").get<bool>();
        }
        simulation_.reset(seed_demo);
        send_json(response, {{"reset", true}, {"seed_demo", seed_demo}});
    });
}

void HttpServer::register_benchmark_routes() {
    server_.Post("/api/benchmark", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto validation = detail::validate_mutation_body(request.body, detail::MutationBodySchema::Benchmark);
        if (!validation) {
            send_request_error(response, validation.code, validation.message);
            return;
        }
        json body = std::move(validation.body);

        std::string profile_text = "ALL";
        if (body.contains("profile")) {
            if (!body.at("profile").is_string() ||
                body.at("profile").get_ref<const std::string&>().size() > 32) {
                send_request_error(response, "INVALID_FIELD", "profile must name a supported workload");
                return;
            }
            profile_text = uppercase(body.at("profile").get<std::string>());
        }
        const bool all_profiles = profile_text == "ALL";
        bench::WorkloadProfile profile{};
        if (!all_profiles && !bench::parse_profile(profile_text, profile)) {
            send_request_error(response, "INVALID_FIELD", "profile must be ALL or a supported workload");
            return;
        }
        std::uint64_t order_count = MAX_HTTP_BENCHMARK_ORDER_COUNT;
        if (body.contains("order_count") &&
            !json_unsigned_range(body.at("order_count"), 1, MAX_HTTP_BENCHMARK_ORDER_COUNT, order_count)) {
            send_request_error(response, "INVALID_FIELD", "order_count must be an integer between 1 and 10000");
            return;
        }
        bool compare_baseline = true;
        if (body.contains("compare_baseline")) {
            if (!body.at("compare_baseline").is_boolean()) {
                send_request_error(response, "INVALID_FIELD", "compare_baseline must be a boolean");
                return;
            }
            compare_baseline = body.at("compare_baseline").get<bool>();
        }

        if (!admit_benchmark_request()) {
            response.set_header("Retry-After", "60");
            send_json(response, json{{"error", "HTTP benchmark rate limit exceeded"},
                                     {"code", "RATE_LIMITED"},
                                     {"message", "Retry after the one-minute benchmark window."}}, 429);
            return;
        }
        try {
            std::vector<bench::BenchmarkResult> results;
            if (all_profiles) {
                results = benchmark_runner_.run_all(static_cast<std::size_t>(order_count), compare_baseline);
            } else {
                results = benchmark_runner_.run(profile, static_cast<std::size_t>(order_count), compare_baseline);
            }
            json output = json::array();
            for (const auto& result : results) {
                output.push_back({
                    {"profile_name", result.profile_name},
                    {"implementation", result.implementation},
                    {"orders_processed", result.orders_processed},
                    {"trades_executed", result.trades_executed},
                    {"cancellations_executed", result.cancellations_executed},
                    {"total_time_ms", result.total_time_ms},
                    {"throughput_ops_per_sec", result.throughput_ops_per_sec},
                    {"avg_latency_ns", result.avg_latency_ns},
                    {"p50_latency_ns", result.p50_latency_ns},
                    {"p95_latency_ns", result.p95_latency_ns},
                    {"p99_latency_ns", result.p99_latency_ns},
                    {"p999_latency_ns", result.p999_latency_ns}
                });
            }
            send_json(response, {{"results", std::move(output)}});
        } catch (const std::exception& error) {
            constexpr std::size_t MAX_HTTP_EXCEPTION_LOG_LENGTH = 512;
            const std::string_view diagnostic(error.what());
            http_logger().log(common::LogLevel::Error, "http_benchmark_failed", {
                {"diagnostic", diagnostic.substr(0, MAX_HTTP_EXCEPTION_LOG_LENGTH)}});
            response.status = 500;
            response.set_content(detail::benchmark_failure_json(), "application/json; charset=utf-8");
        } catch (...) {
            http_logger().log(common::LogLevel::Error, "http_benchmark_failed", {
                {"diagnostic", "non-standard exception"}});
            response.status = 500;
            response.set_content(detail::benchmark_failure_json(), "application/json; charset=utf-8");
        }
    });
}

void HttpServer::register_unsupported_v1_routes() {
    const auto unsupported_v1 = [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        send_v1_error(response, request, 501, "NOT_IMPLEMENTED",
                      "This schema-versioned route is documented but is not implemented by this server build");
    };
    server_.Get(R"(/api/v1(?:/.*)?)", unsupported_v1);
    server_.Post(R"(/api/v1(?:/.*)?)", unsupported_v1);
    server_.Put(R"(/api/v1(?:/.*)?)", unsupported_v1);
    server_.Patch(R"(/api/v1(?:/.*)?)", unsupported_v1);
    server_.Delete(R"(/api/v1(?:/.*)?)", unsupported_v1);
}

bool HttpServer::admit_benchmark_request() {
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    const auto cutoff = now - 1min;
    std::lock_guard lock(benchmark_rate_mutex_);
    while (!benchmark_request_times_.empty() && benchmark_request_times_.front() <= cutoff) {
        benchmark_request_times_.pop_front();
    }
    if (benchmark_request_times_.size() >= MAX_HTTP_BENCHMARK_REQUESTS_PER_MINUTE) return false;
    benchmark_request_times_.push_back(now);
    return true;
}

bool HttpServer::run() {
    return server_.listen(bind_address_, port_);
}

bool HttpServer::bind_to_any_port() {
    const int bound = server_.bind_to_any_port(bind_address_);
    if (bound <= 0) return false;
    port_ = bound;
    return true;
}

bool HttpServer::run_bound() {
    return server_.listen_after_bind();
}

void HttpServer::wait_until_ready() const {
    server_.wait_until_ready();
}

void HttpServer::stop() noexcept {
    server_.stop();
}

} // namespace basalt::server
