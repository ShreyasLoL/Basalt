#include "basalt/server/http_server.hpp"
#include "basalt/persistence/history.hpp"
#include "../persistence/exclusive_file_lock.hpp"
#include "basalt/common/logger.hpp"
#include "basalt/server/http_errors.hpp"
#include "basalt/server/request_guard.hpp"

#include "basalt_embedded_ui.hpp"
#include "http_validation.hpp"
#include "http_numbers.hpp"
#include "http_wire.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace basalt::server {
namespace {

using json = nlohmann::json;
using http::parse_unsigned_path;
using http::send_json;
using http::send_v1_error;
using detail::json_signed_range;
using detail::json_unsigned_range;
using detail::json_unsigned_value;
using detail::sandbox_exact_integer;
using detail::sandbox_identifier_value;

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

} // namespace

HttpServer::~HttpServer() = default;

std::string HttpServer::make_instance_id() {
    std::random_device entropy;
    std::ostringstream value;
    value << std::hex << std::setfill('0');
    for (int i = 0; i < 4; ++i) value << std::setw(8) << static_cast<std::uint32_t>(entropy());
    return value.str();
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

void HttpServer::register_sandbox_command_routes() {
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/(play|pause))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const bool play = request.matches[2].str() == "play";
        auto validated = detail::validate_mutation_body(request.body, play ? detail::MutationBodySchema::SandboxPlay : detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        std::uint64_t speed = 0;
        if (play) static_cast<void>(json_unsigned_value(validated.body.at("speed"), speed));
        const auto result = play ? runtime->play(static_cast<unsigned>(speed)) : runtime->pause();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"clock_mode", play ? "RUNNING" : "PAUSED"}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/step)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxStep);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (validated.body.contains("count") && validated.body.at("count") != 1) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Only one step is supported"); return;
        }
        const auto result = validated.body.contains("expected_revision")
            ? runtime->step_if_revision(validated.body.at("expected_revision").get<std::uint64_t>()) : runtime->step();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"advanced_ns", 1000000000}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/checkpoint/compact)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto result = runtime->compact_checkpoint();
        if (!result) { send_sandbox_command_error(response, request, result.error()); return; }
        send_json(response, json{{"schema_version", 1}, {"compacted", true}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/orders)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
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
        const auto result = market ? runtime->submit_protected(instrument, participant, id, side, price, quantity)
                                   : runtime->submit_instrument(instrument, participant, id, side, price, quantity);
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
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxCancel);
        std::uint64_t id = 0, participant = 0;
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        if (!parse_unsigned_path(request.matches[2], id) || id == 0) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Order ID must be positive"); return;
        }
        static_cast<void>(sandbox_identifier_value(validated.body.at("participant_id"), participant));
        const auto result = runtime->cancel(participant, id);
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
