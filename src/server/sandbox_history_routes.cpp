#include "basalt/server/http_server.hpp"
#include "basalt/economy/history_export.hpp"
#include "basalt/economy/index_history.hpp"
#include "basalt/persistence/history.hpp"
#include "http_wire.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace basalt::server {
namespace {

using json = nlohmann::json;
using http::parse_unsigned_path;
using http::send_json;
using http::send_v1_error;

} // namespace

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

} // namespace basalt::server
