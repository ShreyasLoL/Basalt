#include "basalt/server/http_server.hpp"
#include "basalt/server/http_errors.hpp"
#include "basalt/server/request_guard.hpp"
#include "basalt/server/simulation_facade.hpp"
#include "basalt/server/research_archive.hpp"
#include "basalt/server/research_import.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/paced_world.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include "../src/persistence/storage_io.hpp"
#include "../src/server/http_validation.hpp"
#include "../src/server/operating_snapshot.hpp"

#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <charconv>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace basalt::server {
struct HttpServerTestAccess {
    static void set_after_world_reservation(
        HttpServer& server, std::function<void(const std::string&)> callback) {
        std::lock_guard lock(server.worlds_mutex_);
        server.after_world_reservation_for_test_ = std::move(callback);
    }
    static std::shared_ptr<economy::SandboxRuntime> lease(HttpServer& server, const std::string& id) {
        return server.select_world(id).owner;
    }
    static bool pending(HttpServer& server, const std::string& id) {
        std::lock_guard lock(server.worlds_mutex_);
        return server.pending_world_ids_.contains(id);
    }
    static bool exporting(HttpServer& server, const std::string& id) {
        std::lock_guard lock(server.worlds_mutex_);
        return server.archive_export_ids_.contains(id);
    }
};
}

namespace {

using basalt::server::validate_request_origin;
using Json = nlohmann::json;

constexpr int kPort = 8080;
constexpr std::optional<std::string_view> kNone = std::nullopt;

int send_raw_http_request(const int port, const std::string& request) {
#ifdef _WIN32
    const SOCKET socket_handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_handle == INVALID_SOCKET) return -1;
    const auto close_socket = [&] { ::closesocket(socket_handle); };
    const DWORD receive_timeout_ms = 2000;
    static_cast<void>(::setsockopt(socket_handle, SOL_SOCKET, SO_RCVTIMEO,
        reinterpret_cast<const char*>(&receive_timeout_ms), sizeof(receive_timeout_ms)));
#else
    const int socket_handle = ::socket(AF_INET, SOCK_STREAM, 0);
    if (socket_handle < 0) return -1;
    const auto close_socket = [&] { ::close(socket_handle); };
    const timeval receive_timeout{2, 0};
    static_cast<void>(::setsockopt(socket_handle, SOL_SOCKET, SO_RCVTIMEO,
        &receive_timeout, sizeof(receive_timeout)));
#endif
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons(static_cast<std::uint16_t>(port));
    if (::inet_pton(AF_INET, "127.0.0.1", &endpoint.sin_addr) != 1 ||
        ::connect(socket_handle, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) != 0) {
        close_socket();
        return -1;
    }

    std::size_t offset = 0;
    while (offset < request.size()) {
#ifdef _WIN32
        const int sent = ::send(socket_handle, request.data() + offset,
            static_cast<int>(request.size() - offset), 0);
#else
        const auto sent = ::send(socket_handle, request.data() + offset, request.size() - offset, 0);
#endif
        if (sent <= 0) {
            close_socket();
            return -1;
        }
        offset += static_cast<std::size_t>(sent);
    }

    std::array<char, 256> response{};
    const auto received = ::recv(socket_handle, response.data(), static_cast<int>(response.size()), 0);
    close_socket();
    if (received <= 0) return -1;
    const std::string_view first_line(response.data(), static_cast<std::size_t>(received));
    if (!first_line.starts_with("HTTP/1.1 ") || first_line.size() < 12) return -1;
    int status = 0;
    const auto [end, error] = std::from_chars(first_line.data() + 9, first_line.data() + 12, status);
    return error == std::errc{} && end == first_line.data() + 12 ? status : -1;
}

// ---------------------------------------------------------------------------
// Pure policy tests
// ---------------------------------------------------------------------------

TEST(RequestGuardTest, AcceptsOnlyLoopbackHostAuthoritiesForTheServerPort) {
    using basalt::server::is_allowed_host;
    EXPECT_TRUE(is_allowed_host("127.0.0.1:8080", kPort));
    EXPECT_TRUE(is_allowed_host("localhost:8080", kPort));
    EXPECT_TRUE(is_allowed_host("LOCALHOST:8080", kPort));
    EXPECT_TRUE(is_allowed_host("[::1]:8080", kPort));
    EXPECT_FALSE(is_allowed_host("127.0.0.1:8081", kPort));
    EXPECT_FALSE(is_allowed_host("localhost", kPort));
    EXPECT_FALSE(is_allowed_host("attacker.example:8080", kPort)); // DNS rebinding
    EXPECT_FALSE(is_allowed_host("127.0.0.1.attacker.example:8080", kPort));
    EXPECT_FALSE(is_allowed_host("", kPort));
    EXPECT_TRUE(is_allowed_host("localhost", 80));
    EXPECT_TRUE(is_allowed_host("localhost:80", 80));
}

TEST(SimulationFacadeTest, SeedAndBatchUseMatchingEnginesSingleAutomaticIdSequence) {
    basalt::server::SimulationFacade facade(true);
    const auto first = facade.submit_order({0, basalt::Side::Buy, basalt::OrderType::Limit, 9000, 1});
    ASSERT_EQ(first.status, basalt::OrderStatus::New);
    EXPECT_EQ(first.order_id, 11U);
    const auto batch = facade.submit_batch({
        {0, basalt::Side::Buy, basalt::OrderType::Limit, 8999, 1},
        {0, basalt::Side::Buy, basalt::OrderType::Limit, 8998, 1}});
    ASSERT_EQ(batch.size(), 2U);
    EXPECT_EQ(batch[0].order_id, 12U);
    EXPECT_EQ(batch[1].order_id, 13U);
    EXPECT_TRUE(facade.verify_invariants());
}

TEST(SimulationFacadeTest, ConcurrentSubmitsCancelsAndSnapshotsPreserveConsistentState) {
    constexpr std::size_t worker_count = 4;
    constexpr std::size_t orders_per_worker = 500;
    basalt::server::SimulationFacade facade(false);
    std::array<std::vector<basalt::OrderId>, worker_count> submitted_ids{};
    std::atomic_size_t finished_workers{0};
    std::atomic_size_t observations{0};
    std::atomic_bool invalid_result{false};
    std::atomic_bool invalid_snapshot{false};

    std::thread observer([&] {
        do {
            const auto view = facade.inspect(orders_per_worker * worker_count, 10, 10);
            if (!facade.verify_invariants() || view.stats.active_order_count != view.book.resting_orders.size() ||
                (view.book.has_best_bid && view.book.has_best_ask &&
                 view.book.best_bid > view.book.best_ask)) {
                invalid_snapshot.store(true, std::memory_order_relaxed);
            }
            observations.fetch_add(1, std::memory_order_relaxed);
        } while (finished_workers.load(std::memory_order_acquire) != worker_count);
    });

    std::array<std::thread, worker_count> workers{};
    for (std::size_t worker = 0; worker < worker_count; ++worker) {
        workers[worker] = std::thread([&, worker] {
            const auto side = worker % 2 == 0 ? basalt::Side::Buy : basalt::Side::Sell;
            const auto base_price = side == basalt::Side::Buy ? 10'000LL : 50'000LL;
            for (std::size_t index = 0; index < orders_per_worker; ++index) {
                const auto price = base_price + static_cast<basalt::Price>(worker * 1'000 + index);
                const auto submitted = facade.submit_order(
                    {0, side, basalt::OrderType::Limit, price, 1});
                if (submitted.status != basalt::OrderStatus::New || submitted.order_id == 0 ||
                    submitted.remaining_quantity != 1) {
                    invalid_result.store(true, std::memory_order_relaxed);
                    continue;
                }
                submitted_ids[worker].push_back(submitted.order_id);
                if (index % 2 == 0) {
                    const auto cancelled = facade.cancel_order(submitted.order_id);
                    if (!cancelled.success || cancelled.status != basalt::OrderStatus::Cancelled) {
                        invalid_result.store(true, std::memory_order_relaxed);
                    }
                }
            }
            finished_workers.fetch_add(1, std::memory_order_release);
        });
    }

    for (auto& worker : workers) worker.join();
    observer.join();

    std::set<basalt::OrderId> unique_ids;
    for (const auto& ids : submitted_ids) unique_ids.insert(ids.begin(), ids.end());
    const auto final_view = facade.inspect(orders_per_worker * worker_count, 10, 10);
    EXPECT_FALSE(invalid_result.load());
    EXPECT_FALSE(invalid_snapshot.load());
    EXPECT_GT(observations.load(), 0U);
    EXPECT_EQ(unique_ids.size(), orders_per_worker * worker_count);
    EXPECT_EQ(final_view.stats.total_orders_submitted, orders_per_worker * worker_count);
    EXPECT_EQ(final_view.stats.total_orders_cancelled,
              worker_count * ((orders_per_worker + 1) / 2));
    EXPECT_EQ(final_view.stats.active_order_count, orders_per_worker * worker_count / 2);
    EXPECT_EQ(final_view.book.resting_orders.size(), final_view.stats.active_order_count);
    EXPECT_TRUE(facade.verify_invariants());
}

TEST(RequestGuardTest, RequestPolicyNeverAcceptsRemoteAuthorities) {
    using basalt::server::is_allowed_host;
    EXPECT_FALSE(is_allowed_host("192.168.1.5:8080", kPort));
    EXPECT_FALSE(is_allowed_host("0.0.0.0:8080", kPort));
    EXPECT_FALSE(is_allowed_host("[fd00::1]:8080", kPort));
}

TEST(RequestGuardTest, OriginMustBeAnAllowlistedHttpLoopbackOrigin) {
    using basalt::server::is_allowed_origin;
    EXPECT_TRUE(is_allowed_origin("http://127.0.0.1:8080", kPort));
    EXPECT_TRUE(is_allowed_origin("http://localhost:8080", kPort));
    EXPECT_FALSE(is_allowed_origin("http://localhost:5173", kPort));
    EXPECT_FALSE(is_allowed_origin("https://localhost:8080", kPort));
    EXPECT_FALSE(is_allowed_origin("http://evil.example", kPort));
    EXPECT_FALSE(is_allowed_origin("http://localhost:8080/path", kPort));
    EXPECT_FALSE(is_allowed_origin("null", kPort));
    EXPECT_FALSE(is_allowed_origin("", kPort));
    EXPECT_FALSE(is_allowed_origin("*", kPort));
}

TEST(RequestGuardTest, ExplicitOriginAllowlistIsExactAndDoesNotChangeHostPolicy) {
    using basalt::server::is_allowed_origin;
    const std::vector<std::string> allowlist{"http://localhost:5173", "https://research.example.com"};
    EXPECT_TRUE(is_allowed_origin("http://localhost:5173", kPort, allowlist));
    EXPECT_TRUE(is_allowed_origin("https://research.example.com", kPort, allowlist));
    EXPECT_FALSE(is_allowed_origin("https://research.example.com/", kPort, allowlist));
    EXPECT_FALSE(is_allowed_origin("http://localhost:5174", kPort, allowlist));
}

TEST(RequestGuardTest, JsonMediaTypeAcceptsOnlyValidUtf8CharsetParameters) {
    using basalt::server::is_json_content_type;
    EXPECT_TRUE(is_json_content_type("application/json"));
    EXPECT_TRUE(is_json_content_type("Application/JSON; charset=utf-8"));
    EXPECT_TRUE(is_json_content_type(" application/json ;charset=utf-8"));
    EXPECT_TRUE(is_json_content_type("application/json; Charset = \"UTF-8\""));
    EXPECT_FALSE(is_json_content_type("text/plain"));
    EXPECT_FALSE(is_json_content_type("application/x-www-form-urlencoded"));
    EXPECT_FALSE(is_json_content_type("multipart/form-data; boundary=x"));
    EXPECT_FALSE(is_json_content_type("application/jsonp"));
    EXPECT_FALSE(is_json_content_type("application/json;"));
    EXPECT_FALSE(is_json_content_type("application/json; charset"));
    EXPECT_FALSE(is_json_content_type("application/json; charset="));
    EXPECT_FALSE(is_json_content_type("application/json; charset=latin1"));
    EXPECT_FALSE(is_json_content_type("application/json; charset=utf-8; charset=utf-8"));
    EXPECT_FALSE(is_json_content_type("application/json; charset=utf-8; boundary=x"));
    EXPECT_FALSE(is_json_content_type("application/json; charset=\"utf-8"));
    EXPECT_FALSE(is_json_content_type(""));
}

TEST(RequestGuardTest, ValidateRequestOriginAppliesHostOriginThenMediaType) {
    const auto ok = validate_request_origin("127.0.0.1:8080", kNone, kNone, "GET", kPort);
    EXPECT_TRUE(ok.allowed());

    const auto missing_host = validate_request_origin(kNone, kNone, kNone, "GET", kPort);
    EXPECT_EQ(missing_host.status, 403);
    EXPECT_EQ(missing_host.code, "FORBIDDEN_HOST");

    // Host is checked first even if the media type is also wrong.
    const auto rebinding = validate_request_origin("evil.example:8080", kNone, "text/plain", "POST", kPort);
    EXPECT_EQ(rebinding.status, 403);
    EXPECT_EQ(rebinding.code, "FORBIDDEN_HOST");

    const auto cross_origin = validate_request_origin("127.0.0.1:8080", "http://evil.example",
                                                      "application/json", "POST", kPort);
    EXPECT_EQ(cross_origin.status, 403);
    EXPECT_EQ(cross_origin.code, "FORBIDDEN_ORIGIN");

    const auto empty_origin = validate_request_origin("127.0.0.1:8080", "", kNone, "GET", kPort);
    EXPECT_EQ(empty_origin.code, "FORBIDDEN_ORIGIN");

    for (const char* method : {"POST", "DELETE", "PUT", "PATCH"}) {
        const auto no_type = validate_request_origin("localhost:8080", kNone, kNone, method, kPort);
        EXPECT_EQ(no_type.status, 415) << method;
        EXPECT_EQ(no_type.code, "UNSUPPORTED_MEDIA_TYPE") << method;
        const auto form = validate_request_origin("localhost:8080", "http://localhost:8080",
                                                  "text/plain", method, kPort);
        EXPECT_EQ(form.status, 415) << method;
        const auto json = validate_request_origin("localhost:8080", "http://localhost:8080",
                                                  "application/json; charset=utf-8", method, kPort);
        EXPECT_TRUE(json.allowed()) << method;
    }

    // GET and OPTIONS do not need a media type.
    EXPECT_TRUE(validate_request_origin("localhost:8080", "http://localhost:8080", kNone, "OPTIONS", kPort).allowed());
    EXPECT_EQ(validate_request_origin("localhost:8080", "http://evil.example", kNone, "OPTIONS", kPort).status, 403);
}

TEST(HttpServerConfigTest, DirectConfigCannotRequestRemoteBinding) {
    basalt::common::AppConfig config;
    config.bind_address = "192.0.2.10";
    EXPECT_THROW((basalt::server::HttpServer(config)), std::invalid_argument);
}

TEST(RequestGuardTest, BenchmarkOrderCountIsCappedAtTenThousand) {
    using basalt::server::valid_benchmark_order_count;
    EXPECT_FALSE(valid_benchmark_order_count(0));
    EXPECT_TRUE(valid_benchmark_order_count(1));
    EXPECT_TRUE(valid_benchmark_order_count(10'000));
    EXPECT_FALSE(valid_benchmark_order_count(10'001));
    EXPECT_FALSE(valid_benchmark_order_count(1'000'000));
    EXPECT_EQ(basalt::server::MAX_HTTP_BENCHMARK_ORDER_COUNT, 10'000U);
    EXPECT_EQ(basalt::server::MAX_HTTP_BENCHMARK_REQUESTS_PER_MINUTE, 5U);
}

TEST(HttpErrorResponseTest, BenchmarkFailurePayloadIsStaticAndClientSafe) {
    const std::string body = basalt::server::detail::benchmark_failure_json();
    const auto error = Json::parse(body);
    EXPECT_EQ(error.at("error"), "internal_error");
    EXPECT_EQ(error.at("code"), "INTERNAL_ERROR");
    EXPECT_EQ(error.at("message"),
              "Benchmark execution failed. See the local server log for details.");
    EXPECT_EQ(body.find("exception"), std::string::npos);
    EXPECT_EQ(body.find("path"), std::string::npos);
}

TEST(HttpServerQueueTest, ThreadPoolRejectsRequestsBeyondItsQueueBound) {
    httplib::ThreadPool pool(1, 1, 1);
    std::mutex mutex;
    std::condition_variable condition;
    bool worker_started = false;
    bool release_worker = false;
    ASSERT_TRUE(pool.enqueue([&] {
        std::unique_lock lock(mutex);
        worker_started = true;
        condition.notify_one();
        condition.wait(lock, [&] { return release_worker; });
    }));
    bool started = false;
    {
        std::unique_lock lock(mutex);
        started = condition.wait_for(lock, std::chrono::seconds(2), [&] { return worker_started; });
    }
    if (!started) {
        {
            std::lock_guard lock(mutex);
            release_worker = true;
        }
        condition.notify_one();
        pool.shutdown();
        FAIL() << "HTTP worker did not start in time";
        return;
    }
    EXPECT_TRUE(pool.enqueue([] {}));
    EXPECT_FALSE(pool.enqueue([] {}));
    {
        std::lock_guard lock(mutex);
        release_worker = true;
    }
    condition.notify_one();
    pool.shutdown();
}

// ---------------------------------------------------------------------------
// HTTP-level tests against a real loopback listener on an ephemeral port
// ---------------------------------------------------------------------------

class LegacyParticipantHistoryWorld : public basalt::economy::WorldRuntime {
public:
    explicit LegacyParticipantHistoryWorld(basalt::economy::World world) : WorldRuntime(std::move(world)) {}
    [[nodiscard]] bool indexed_participant_history_supported() const noexcept override { return false; }
};

class HttpServerTest : public testing::Test {
protected:
    std::unique_ptr<basalt::server::HttpServer> server;
    std::unique_ptr<basalt::platform::PlatformRunner> platform;
    std::unique_ptr<basalt::economy::WorldRuntime> sandbox;
    std::thread worker;
    int port{};

    [[nodiscard]] virtual std::vector<std::string> configured_origins() const { return {}; }
    [[nodiscard]] virtual bool autonomous_demo() const { return false; }
    [[nodiscard]] virtual bool multi_asset() const { return false; }
    [[nodiscard]] virtual bool scenario_event() const { return false; }
    [[nodiscard]] virtual bool inventory_risk_model() const { return false; }
    [[nodiscard]] virtual bool charge_fees() const { return false; }
    [[nodiscard]] virtual bool legacy_participant_history() const { return false; }
    [[nodiscard]] virtual bool large_registry_ids() const { return false; }
    [[nodiscard]] virtual std::uint64_t configured_primary_instrument() const { return 1; }
    [[nodiscard]] virtual std::string configured_world_id() const { return "test-world"; }
    [[nodiscard]] virtual basalt::server::ResearchArchive* configured_archive() const { return nullptr; }

    void SetUp() override {
        platform = std::make_unique<basalt::platform::PlatformRunner>();
        ASSERT_TRUE(platform->run(12));
        basalt::common::AppConfig config;
        config.cors_allowed_origins = configured_origins();
        basalt::economy::GenesisConfig genesis{1, "test-world", 42, 1, "BSC", 2,
            1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
        genesis.instrument_id = configured_primary_instrument();
        genesis.world_id = configured_world_id();
        genesis.autonomous_demo = autonomous_demo();
        if (charge_fees()) {
            genesis.version = 6;
            genesis.allocations.push_back({3, 0, 0});
            genesis.buyer_fee_bps = 100;
            genesis.fee_recipient_participant_id = 3;
        }
        if (multi_asset()) {
            genesis.version = 4;
            genesis.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
            genesis.companies = {{1, "Ore Works", "Materials", 1, 50}, {2, "Copper Labs", "Technology", 2, 25}};
            genesis.indices = {{1, "Broad", 10000, {1, 2}}};
        }
        if (scenario_event()) {
            genesis.version = 5;
            genesis.participant_model_version = 9;
            genesis.participants = {{1, 1, 0, 50, 10, basalt::economy::ParticipantStrategy::MarketMaker}};
            genesis.events = {{1, "Demand shift", 1, 2, 1, 10}};
        }
        if (inventory_risk_model()) {
            genesis.participant_model_version = 10;
            genesis.participants = {{1, 1, 0, 50, 2, basalt::economy::ParticipantStrategy::MarketMaker}};
        }
        if (large_registry_ids()) {
            genesis.companies[1].company_id = UINT64_MAX;
            genesis.indices[0].index_id = UINT64_MAX;
            genesis.indices[0].company_ids[1] = UINT64_MAX;
            genesis.events[0].event_id = UINT64_MAX;
            genesis.events[0].start_step = UINT64_MAX;
            genesis.events[0].duration_steps = UINT64_MAX;
        }
        auto world = basalt::economy::World::create(std::move(genesis));
        ASSERT_TRUE(world);
        if (legacy_participant_history()) sandbox = std::make_unique<LegacyParticipantHistoryWorld>(std::move(world.value()));
        else sandbox = std::make_unique<basalt::economy::WorldRuntime>(std::move(world.value()));
        server = std::make_unique<basalt::server::HttpServer>(config, platform.get(), sandbox.get(), configured_archive());
        ASSERT_TRUE(server->bind_to_any_port());
        port = server->port();
        worker = std::thread([this] { static_cast<void>(server->run_bound()); });
        server->wait_until_ready();
    }

    void TearDown() override {
        if (server) server->stop();
        if (worker.joinable()) worker.join();
    }

    [[nodiscard]] httplib::Client client() const {
        httplib::Client result("127.0.0.1", port);
        result.set_connection_timeout(5);
        result.set_read_timeout(30);
        return result;
    }

    [[nodiscard]] std::string origin() const { return "http://127.0.0.1:" + std::to_string(port); }
};

class LegacyWorldIdHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] std::string configured_world_id() const override { return "legacy/world with spaces"; }
};

TEST_F(LegacyWorldIdHttpTest, SafeRoutePreservesIdentityAndSupportsOrders) {
    auto cli = client();
    const auto active = cli.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(active); ASSERT_EQ(active->status, 200);
    const auto document = Json::parse(active->body);
    EXPECT_EQ(document.at("world_id"), "legacy/world with spaces");
    const auto route = document.at("world_route_id").get<std::string>();
    EXPECT_EQ(route.size(), 66U);
    EXPECT_EQ(route.substr(0, 2), "w-");
    const auto base = "/api/v1/sandbox/worlds/" + route;
    const auto status = cli.Get(base + "/status");
    ASSERT_TRUE(status); ASSERT_EQ(status->status, 200);
    EXPECT_EQ(Json::parse(status->body).at("world_id"), "legacy/world with spaces");
    const auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":40,"quantity":1})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    const auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":40,"quantity":1})", "application/json");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    const auto receipt = cli.Get(base + "/orders/2?participant_id=1");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    EXPECT_EQ(Json::parse(receipt->body).at("world_id"), "legacy/world with spaces");
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).asset_quantity, 1U);
    EXPECT_TRUE(sandbox->integrity().ledger_ok);
    const auto foreign = cli.Get("/api/v1/sandbox/worlds/w-foreign/status");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 404);
}

class FeeSandboxHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] bool charge_fees() const override { return true; }
};

class LegacyParticipantHistoryHttpTest : public FeeSandboxHttpTest {
protected:
    [[nodiscard]] bool legacy_participant_history() const override { return true; }
};

TEST_F(LegacyParticipantHistoryHttpTest, FallsBackToBoundedMarketScan) {
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 50, 1));
    ASSERT_TRUE(sandbox->submit(2, 3, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(sandbox->submit(1, 4, basalt::Side::Buy, 50, 1));
    auto cli = client();
    const auto response = cli.Get("/api/v1/sandbox/worlds/test-world/participants/3/markets/1/executions?limit=1");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto page = Json::parse(response->body);
    EXPECT_EQ(page.at("index_mode"), "MARKET_SCAN");
    EXPECT_EQ(page.at("scanned"), 1);
    EXPECT_TRUE(page.at("executions").empty());
    EXPECT_TRUE(page.at("next_before").is_string());
}

TEST_F(FeeSandboxHttpTest, ParticipantExecutionHistoryPagesBoundedScansWithoutCounterparties) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    for (const auto* body : {
        R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":50,"quantity":1})",
        R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":50,"quantity":1})",
        R"({"participant_id":2,"id":3,"side":"SELL","type":"LIMIT","price":50,"quantity":1})",
        R"({"participant_id":1,"id":4,"side":"BUY","type":"LIMIT","price":50,"quantity":1})"}) {
        const auto result = cli.Post(base + "/orders", body, "application/json");
        ASSERT_TRUE(result); ASSERT_EQ(result->status, 200) << result->body;
    }
    const auto path = base + "/participants/1/markets/1/executions?limit=1";
    const auto first = cli.Get(path); ASSERT_TRUE(first); ASSERT_EQ(first->status, 200);
    const auto page = Json::parse(first->body);
    EXPECT_EQ(page.at("access"), "PRIVILEGED_RESEARCH"); EXPECT_EQ(page.at("scanned"), 1);
    EXPECT_EQ(page.at("index_mode"), "PARTICIPANT");
    ASSERT_EQ(page.at("executions").size(), 1U);
    EXPECT_EQ(page.at("executions").at(0).at("role"), "BUYER");
    EXPECT_EQ(page.at("executions").at(0).at("order_id"), "4");
    EXPECT_FALSE(page.at("executions").at(0).contains("seller_account_id"));
    const auto cursor = page.at("next_before").get<std::string>();
    const auto older = cli.Get(path + "&before=" + cursor); ASSERT_TRUE(older); ASSERT_EQ(older->status, 200);
    EXPECT_EQ(Json::parse(older->body).at("executions").at(0).at("order_id"), "2");
    const auto uninvolved = cli.Get(base + "/participants/3/markets/1/executions?limit=1");
    ASSERT_TRUE(uninvolved); ASSERT_EQ(uninvolved->status, 200);
    EXPECT_TRUE(Json::parse(uninvolved->body).at("executions").empty());
    EXPECT_TRUE(Json::parse(uninvolved->body).at("next_before").is_null());
    const auto missing = cli.Get(base + "/participants/9/markets/1/executions");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
}

TEST_F(HttpServerTest, ParticipantHistoryReachesExecutionsOutsideSnapshotRetention) {
    for (std::uint64_t i = 0; i < 1001; ++i) {
        const auto seller = i % 2 == 0 ? 2U : 1U;
        const auto buyer = i % 2 == 0 ? 1U : 2U;
        ASSERT_TRUE(sandbox->submit(seller, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(sandbox->submit(buyer, 2 * i + 2, basalt::Side::Buy, 50, 1));
    }
    ASSERT_TRUE(sandbox->snapshot().trades_truncated);
    auto cli = client();
    const auto history = cli.Get("/api/v1/sandbox/worlds/test-world/participants/1/markets/1/executions?before=2&limit=50");
    ASSERT_TRUE(history); ASSERT_EQ(history->status, 200);
    const auto page = Json::parse(history->body);
    ASSERT_EQ(page.at("executions").size(), 1U);
    EXPECT_EQ(page.at("executions").at(0).at("trade_id"), "1");
    EXPECT_EQ(page.at("executions").at(0).at("role"), "BUYER");
    EXPECT_TRUE(page.at("next_before").is_null());
}

TEST_F(FeeSandboxHttpTest, ExposesFeePolicyReservationsAndTransferredExecutionFee) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    const auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":1,"side":"BUY","type":"LIMIT","price":50,"quantity":2})", "application/json");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).reserved_cash, 102);
    const auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":2,"side":"SELL","type":"MARKET","price":40,"quantity":1})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    const auto response = cli.Get(base);
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("buyer_fee_bps"), 100);
    EXPECT_EQ(body.at("fee_recipient_participant_id"), "3");
    EXPECT_EQ(body.at("trades").at(0).at("buyer_fee_minor"), "1");
    EXPECT_EQ(body.at("trades").at(0).at("fee_recipient_participant_id"), "3");
    EXPECT_EQ(body.at("market_totals").at("execution_count"), "1");
    EXPECT_EQ(body.at("market_totals").at("volume"), "1");
    EXPECT_EQ(body.at("market_totals").at("notional_minor"), "50");
    EXPECT_EQ(body.at("market_totals").at("buyer_fees_minor"), "1");
    const auto receipt = cli.Get(base + "/orders/1?participant_id=1");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    EXPECT_EQ(Json::parse(receipt->body).at("cumulative_buyer_fee_minor"), "1");
    EXPECT_EQ(sandbox->snapshot().accounts.at(3).cash, 1);
    EXPECT_TRUE(sandbox->integrity().ledger_ok);
}

class ResearchArchiveHttpTest : public HttpServerTest {
protected:
    std::filesystem::path directory;
    std::unique_ptr<basalt::server::ResearchArchive> archive;
    void SetUp() override {
        directory = std::filesystem::temp_directory_path() /
            ("basalt-http-research-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        ASSERT_TRUE(std::filesystem::create_directory(directory));
        archive = std::make_unique<basalt::server::ResearchArchive>(directory);
        HttpServerTest::SetUp();
    }
    void TearDown() override {
        HttpServerTest::TearDown();
        std::filesystem::remove(directory / "research-runs-v1.json");
        std::filesystem::remove(directory / "research-runs-v1.lock");
        std::filesystem::remove(directory);
    }
    [[nodiscard]] basalt::server::ResearchArchive* configured_archive() const override { return archive.get(); }
};

TEST_F(ResearchArchiveHttpTest, RejectsAmbiguousWorldOwnershipWithoutDeletingTheBundle) {
    const std::string bytes = R"({"environment":"SANDBOX","world_id":"foreign","world_id":"test-world","instrument_id":1,"world_revision":1})";
    const auto saved = archive->save(bytes);
    ASSERT_TRUE(saved);
    auto cli = client();
    const std::string runs = "/api/v1/sandbox/worlds/test-world/research/runs";
    const auto path = runs + "/" + saved.value();
    const auto expect_corrupt = [](const auto& response) {
        ASSERT_TRUE(response);
        ASSERT_EQ(response->status, 503);
        EXPECT_EQ(Json::parse(response->body).at("code"), "RESEARCH_ARCHIVE_CORRUPT");
    };
    expect_corrupt(cli.Get(runs));
    expect_corrupt(cli.Get(path));
    expect_corrupt(cli.Post(path + "/replay", "{}", "application/json"));
    expect_corrupt(cli.Delete(path, "{}", "application/json"));
    const auto preserved = archive->load(saved.value());
    ASSERT_TRUE(preserved);
    EXPECT_EQ(preserved.value(), bytes);
}

class LargeInstrumentResearchHttpTest : public ResearchArchiveHttpTest {
protected:
    [[nodiscard]] std::uint64_t configured_primary_instrument() const override { return UINT64_MAX; }
};

TEST_F(LargeInstrumentResearchHttpTest, PreservesExactIdentifierThroughTradingResearchAndArchive) {
    const std::string id = "18446744073709551615";
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    const auto first = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"instrument_id":"18446744073709551615","side":"SELL","type":"LIMIT","price":50,"quantity":1})", "application/json");
    ASSERT_TRUE(first); ASSERT_EQ(first->status, 200);
    EXPECT_EQ(Json::parse(first->body).at("instrument_id"), id);
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 50, 1));
    for (int step = 0; step < 60; ++step) ASSERT_TRUE(sandbox->step());
    for (std::uint64_t i = 1; i < 8; ++i) {
        const auto seller = i % 2 == 0 ? 2 : 1, buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(sandbox->submit(seller, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(sandbox->submit(buyer, 2 * i + 2, basalt::Side::Buy, 50, 1));
        for (int step = 0; step < 60; ++step) ASSERT_TRUE(sandbox->step());
    }
    const auto snapshot = cli.Get(base);
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    EXPECT_EQ(Json::parse(snapshot->body).at("instrument_id"), id);
    const auto receipt = cli.Get(base + "/orders/1?participant_id=2");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    EXPECT_EQ(Json::parse(receipt->body).at("instrument_id"), id);
    const auto run = cli.Post(base + "/markets/" + id + "/research/baseline", R"({"save":true})", "application/json");
    ASSERT_TRUE(run); ASSERT_EQ(run->status, 200) << run->body;
    auto result = Json::parse(run->body);
    EXPECT_EQ(result.at("instrument_id"), id);
    const auto saved_id = result.at("saved_run_id").get<std::string>();
    result.erase("saved_run_id");
    const auto retrieved = cli.Get(base + "/research/runs/" + saved_id);
    ASSERT_TRUE(retrieved); ASSERT_EQ(retrieved->status, 200);
    EXPECT_EQ(Json::parse(retrieved->body), result);
    EXPECT_EQ(basalt::persistence::HistoryStore::sha256(retrieved->body), saved_id);
    const auto listing = cli.Get(base + "/research/runs");
    ASSERT_TRUE(listing); ASSERT_EQ(listing->status, 200);
    EXPECT_EQ(Json::parse(listing->body).at("runs").at(0).at("instrument_id"), id);
    const auto replay = cli.Post(base + "/research/runs/" + saved_id + "/replay", "{}", "application/json");
    ASSERT_TRUE(replay); ASSERT_EQ(replay->status, 200) << replay->body;
    EXPECT_EQ(Json::parse(replay->body).at("instrument_id"), id);
    EXPECT_TRUE(Json::parse(replay->body).at("manifest_match").get<bool>());
    auto legacy = result;
    legacy["instrument_id"] = UINT64_MAX;
    const auto legacy_bytes = legacy.dump();
    auto legacy_id = archive->save(legacy_bytes); ASSERT_TRUE(legacy_id);
    const auto raw = cli.Get(base + "/research/runs/" + legacy_id.value());
    ASSERT_TRUE(raw); ASSERT_EQ(raw->status, 200);
    EXPECT_EQ(raw->body, legacy_bytes);
    EXPECT_EQ(basalt::persistence::HistoryStore::sha256(raw->body), legacy_id.value());
    const auto exact = cli.Get(base + "/research/runs/" + legacy_id.value() + "?view=exact");
    ASSERT_TRUE(exact); ASSERT_EQ(exact->status, 200);
    EXPECT_EQ(Json::parse(exact->body).at("instrument_id"), id);
    EXPECT_TRUE(Json::parse(exact->body).at("archive_view_normalized").get<bool>());
    const auto still_raw = archive->load(legacy_id.value()); ASSERT_TRUE(still_raw);
    EXPECT_EQ(still_raw.value(), legacy_bytes);
    const auto exported = legacy_bytes;
    const auto hash = basalt::persistence::HistoryStore::sha256(exported);
    Json imported;
    for (std::size_t offset = 0; offset < exported.size();) {
        const auto length = std::min<std::size_t>(8192, exported.size() - offset);
        std::string hex; hex.reserve(length * 2);
        constexpr char digits[] = "0123456789abcdef";
        for (std::size_t i = 0; i < length; ++i) {
            const auto byte = static_cast<unsigned char>(exported[offset + i]);
            hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]);
        }
        const auto payload = Json{{"sha256", hash}, {"total", exported.size()}, {"offset", offset}, {"hex", hex}}.dump();
        const auto response = cli.Post(base + "/research/import/chunk", payload, "application/json");
        ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
        imported = Json::parse(response->body);
        offset += length;
    }
    EXPECT_TRUE(imported.at("complete").get<bool>());
    EXPECT_EQ(imported.at("instrument_id"), id);
    EXPECT_TRUE(imported.at("displayed_results_match").get<bool>());
    const auto imported_id = imported.at("saved_run_id").get<std::string>();
    const auto imported_run = cli.Get(base + "/research/runs/" + imported_id);
    ASSERT_TRUE(imported_run); ASSERT_EQ(imported_run->status, 200);
    EXPECT_EQ(basalt::persistence::HistoryStore::sha256(imported_run->body), imported_id);
    const auto imported_replay = cli.Post(base + "/research/runs/" + imported_id + "/replay", "{}", "application/json");
    ASSERT_TRUE(imported_replay); ASSERT_EQ(imported_replay->status, 200) << imported_replay->body;
    EXPECT_EQ(Json::parse(imported_replay->body).at("instrument_id"), id);
}

TEST_F(ResearchArchiveHttpTest, SavesAndRetrievesAnActualRunWithoutChangingWorld) {
    for (std::uint64_t i = 0; i < 20; ++i) {
        const basalt::Price price = i == 17 ? 40 : i == 18 ? 60 : 50;
        const auto seller = i % 2 == 0 ? 2 : 1;
        const auto buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(sandbox->submit(seller, 2 * i + 1, basalt::Side::Sell, price, 1));
        ASSERT_TRUE(sandbox->submit(buyer, 2 * i + 2, basalt::Side::Buy, price, 1));
        for (int step = 0; step < 60; ++step) ASSERT_TRUE(sandbox->step());
    }
    const auto revision = sandbox->snapshot().revision;
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    const auto saved = cli.Post(base + "/markets/1/research/baseline", R"({"save":true,"fee_basis_points":100,"slippage_ticks":2})", "application/json");
    ASSERT_TRUE(saved); ASSERT_EQ(saved->status, 200) << saved->body;
    auto result = Json::parse(saved->body);
    ASSERT_GT(result.at("execution_count").get<std::uint64_t>(), 0U);
    const auto id = result.at("saved_run_id").get<std::string>();
    result.erase("saved_run_id");
    const auto listing = cli.Get(base + "/research/runs");
    ASSERT_TRUE(listing); ASSERT_EQ(listing->status, 200) << listing->body;
    const auto runs = Json::parse(listing->body).at("runs");
    ASSERT_EQ(runs.size(), 1U); EXPECT_EQ(runs[0].at("id"), id);
    const auto retrieved = cli.Get(base + "/research/runs/" + id);
    ASSERT_TRUE(retrieved); ASSERT_EQ(retrieved->status, 200);
    EXPECT_EQ(Json::parse(retrieved->body), result);
    EXPECT_EQ(basalt::persistence::HistoryStore::sha256(retrieved->body), id);
    basalt::server::ResearchArchive reopened(directory);
    ASSERT_TRUE(reopened.load(id)); EXPECT_EQ(reopened.load(id).value(), retrieved->body);
    const auto foreign = reopened.save(R"({"environment":"SANDBOX","world_id":"foreign","instrument_id":1,"world_revision":1})");
    ASSERT_TRUE(foreign);
    const auto denied_foreign = cli.Delete(base + "/research/runs/" + foreign.value(), "{}", "application/json");
    ASSERT_TRUE(denied_foreign); EXPECT_EQ(denied_foreign->status, 404);
    EXPECT_TRUE(reopened.load(foreign.value()));
    EXPECT_EQ(sandbox->snapshot().revision, revision);
    ASSERT_TRUE(sandbox->step());
    const auto replay = cli.Post(base + "/research/runs/" + id + "/replay", "{}", "application/json");
    ASSERT_TRUE(replay); ASSERT_EQ(replay->status, 200) << replay->body;
    const auto replayed = Json::parse(replay->body);
    EXPECT_TRUE(replayed.at("input_events_match").get<bool>());
    EXPECT_TRUE(replayed.at("output_match").get<bool>());
    EXPECT_TRUE(replayed.at("assumptions_match").get<bool>());
    EXPECT_TRUE(replayed.at("displayed_results_match").get<bool>());
    EXPECT_TRUE(replayed.at("manifest_match").get<bool>());
    EXPECT_EQ(sandbox->snapshot().revision, revision + 1);
    auto export_bundle = result;
    export_bundle["saved_run_id"] = "untrusted old id";
    const auto exported = export_bundle.dump(2);
    const auto exported_hash = basalt::persistence::HistoryStore::sha256(exported);
    const auto hex = [](std::string_view bytes) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string out; out.reserve(bytes.size() * 2);
        for (const unsigned char byte : bytes) { out.push_back(digits[byte >> 4]); out.push_back(digits[byte & 15]); }
        return out;
    };
    const auto import_chunk = [&](std::size_t offset, std::string_view bytes) {
        const auto body = Json{{"sha256", exported_hash}, {"total", exported.size()}, {"offset", offset}, {"hex", hex(bytes)}}.dump();
        return cli.Post(base + "/research/import/chunk", body, "application/json");
    };
    const auto split = exported.size() / 2;
    ASSERT_LE(split, basalt::server::ResearchImportBuffer::max_chunk);
    ASSERT_LE(exported.size() - split, basalt::server::ResearchImportBuffer::max_chunk);
    const auto partial = import_chunk(0, std::string_view(exported).substr(0, split));
    ASSERT_TRUE(partial); ASSERT_EQ(partial->status, 200);
    EXPECT_FALSE(Json::parse(partial->body).at("complete").get<bool>());
    const auto retry = import_chunk(0, std::string_view(exported).substr(0, split));
    ASSERT_TRUE(retry); ASSERT_EQ(retry->status, 200);
    const auto imported = import_chunk(split, std::string_view(exported).substr(split));
    ASSERT_TRUE(imported); ASSERT_EQ(imported->status, 200) << imported->body;
    const auto imported_response = Json::parse(imported->body);
    EXPECT_TRUE(imported_response.at("complete").get<bool>());
    EXPECT_TRUE(imported_response.at("output_match").get<bool>());
    EXPECT_TRUE(imported_response.at("displayed_results_match").get<bool>());
    const auto imported_id = imported_response.at("saved_run_id").get<std::string>();
    const auto imported_data = reopened.load(imported_id);
    ASSERT_TRUE(imported_data);
    const auto imported_bundle = Json::parse(imported_data.value());
    EXPECT_TRUE(imported_bundle.at("imported").get<bool>());
    EXPECT_EQ(imported_bundle.at("imported_file_sha256"), exported_hash);
    EXPECT_TRUE(imported_bundle.at("import_check").at("displayed_results_match").get<bool>());
    EXPECT_FALSE(imported_bundle.contains("saved_run_id"));
    const auto imported_replay = cli.Post(base + "/research/runs/" + imported_id + "/replay", "{}", "application/json");
    ASSERT_TRUE(imported_replay); EXPECT_EQ(imported_replay->status, 200);
    auto forged = result;
    forged["final_equity_research_units"] = "1";
    const auto forged_bytes = forged.dump();
    const auto forged_hash = basalt::persistence::HistoryStore::sha256(forged_bytes);
    std::string forged_response_body;
    for (std::size_t offset = 0; offset < forged_bytes.size(); offset += basalt::server::ResearchImportBuffer::max_chunk) {
        const auto chunk = std::string_view(forged_bytes).substr(offset, basalt::server::ResearchImportBuffer::max_chunk);
        const auto body = Json{{"sha256", forged_hash}, {"total", forged_bytes.size()}, {"offset", offset}, {"hex", hex(chunk)}}.dump();
        const auto forged_response = cli.Post(base + "/research/import/chunk", body, "application/json");
        ASSERT_TRUE(forged_response); ASSERT_EQ(forged_response->status, 200) << forged_response->body;
        forged_response_body = forged_response->body;
    }
    const auto forged_result = Json::parse(forged_response_body);
    EXPECT_TRUE(forged_result.at("output_match").get<bool>());
    EXPECT_FALSE(forged_result.at("displayed_results_match").get<bool>());
    const auto forged_stored = reopened.load(forged_result.at("saved_run_id").get<std::string>());
    ASSERT_TRUE(forged_stored);
    EXPECT_FALSE(Json::parse(forged_stored.value()).at("import_check").at("displayed_results_match").get<bool>());
    const std::string duplicated = R"({"world_id":"test-world","world_id":"other"})";
    const auto duplicate_request = Json{{"sha256", basalt::persistence::HistoryStore::sha256(duplicated)}, {"total", duplicated.size()}, {"offset", 0}, {"hex", hex(duplicated)}}.dump();
    const auto rejected_import = cli.Post(base + "/research/import/chunk", duplicate_request, "application/json");
    ASSERT_TRUE(rejected_import); EXPECT_EQ(rejected_import->status, 422);
    const std::string pending = "unfinished";
    const auto pending_hash = basalt::persistence::HistoryStore::sha256(pending);
    const auto pending_request = Json{{"sha256", pending_hash}, {"total", pending.size()}, {"offset", 0}, {"hex", hex("un")}}.dump();
    const auto pending_response = cli.Post(base + "/research/import/chunk", pending_request, "application/json");
    ASSERT_TRUE(pending_response); ASSERT_EQ(pending_response->status, 200);
    const auto cancel_request = Json{{"sha256", pending_hash}}.dump();
    const auto cancelled = cli.Post(base + "/research/import/cancel", cancel_request, "application/json");
    ASSERT_TRUE(cancelled); ASSERT_EQ(cancelled->status, 200);
    EXPECT_TRUE(Json::parse(cancelled->body).at("cancelled").get<bool>());
    const auto repeated_cancel = cli.Post(base + "/research/import/cancel", cancel_request, "application/json");
    ASSERT_TRUE(repeated_cancel); EXPECT_FALSE(Json::parse(repeated_cancel->body).at("cancelled").get<bool>());
    auto altered = result;
    altered["dataset_csv"] = altered.at("dataset_csv").get<std::string>() + "corruption";
    const auto altered_id = reopened.save(altered.dump());
    ASSERT_TRUE(altered_id);
    const auto invalid_replay = cli.Post(base + "/research/runs/" + altered_id.value() + "/replay", "{}", "application/json");
    ASSERT_TRUE(invalid_replay); EXPECT_EQ(invalid_replay->status, 422);
    const auto foreign_replay = cli.Post(base + "/research/runs/" + foreign.value() + "/replay", "{}", "application/json");
    ASSERT_TRUE(foreign_replay); EXPECT_EQ(foreign_replay->status, 404);
    const auto wrong_world = cli.Get("/api/v1/sandbox/worlds/other/research/runs/" + id);
    ASSERT_TRUE(wrong_world); EXPECT_EQ(wrong_world->status, 404);
    const auto bad_save = cli.Post(base + "/markets/1/research/baseline", R"({"save":"yes"})", "application/json");
    ASSERT_TRUE(bad_save); EXPECT_EQ(bad_save->status, 400);
    const auto denied = cli.Delete("/api/v1/sandbox/worlds/other/research/runs/" + id, "{}", "application/json");
    ASSERT_TRUE(denied); EXPECT_EQ(denied->status, 404);
    const auto deleted = cli.Delete(base + "/research/runs/" + id, "{}", "application/json");
    ASSERT_TRUE(deleted); ASSERT_EQ(deleted->status, 200);
    EXPECT_EQ(Json::parse(deleted->body).at("deleted_run_id"), id);
    const auto missing = cli.Get(base + "/research/runs/" + id);
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
    EXPECT_EQ(sandbox->snapshot().revision, revision + 1);
}

class ConfiguredCorsHttpServerTest : public HttpServerTest {
protected:
    [[nodiscard]] std::vector<std::string> configured_origins() const override {
        return {"http://localhost:5173"};
    }
};
TEST_F(HttpServerTest, SandboxInstancePreconditionRejectsStaleRequestsBeforeMutation) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    const auto active = cli.Get("/api/v1/sandbox/active");
    const auto status = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(active); ASSERT_TRUE(status);
    const auto instance = Json::parse(active->body).at("instance_id").get<std::string>();
    EXPECT_EQ(instance.size(), 32U);
    EXPECT_EQ(Json::parse(status->body).at("instance_id"), instance);
    auto stale_id = instance;
    stale_id[0] = stale_id[0] == '0' ? '1' : '0';
    const httplib::Headers stale{{"X-Basalt-Instance", stale_id}};
    const auto read = cli.Get(base + "/integrity", stale);
    ASSERT_TRUE(read); EXPECT_EQ(read->status, 409);
    const auto old_download = cli.Get(base + "/genesis.json?instance_id=" + stale_id);
    ASSERT_TRUE(old_download); EXPECT_EQ(old_download->status, 409);
    const auto old_history = cli.Get(base + "/markets/1/history.csv?instance_id=" + stale_id);
    ASSERT_TRUE(old_history); EXPECT_EQ(old_history->status, 409);
    const auto old_bundle = cli.Get(base + "/markets/1/history.json?instance_id=" + stale_id);
    ASSERT_TRUE(old_bundle); EXPECT_EQ(old_bundle->status, 409);
    const auto fresh_download = cli.Get(base + "/genesis.json?instance_id=" + instance);
    ASSERT_TRUE(fresh_download); EXPECT_EQ(fresh_download->status, 200);
    const auto ambiguous_download = cli.Get(base + "/genesis.json?instance_id=" + instance + "&instance_id=" + stale_id);
    ASSERT_TRUE(ambiguous_download); EXPECT_EQ(ambiguous_download->status, 400);
    const auto order = cli.Post(base + "/orders", stale, R"({"participant_id":1,"id":123,"side":"BUY","type":"LIMIT","price":1,"quantity":1})", "application/json");
    ASSERT_TRUE(order); EXPECT_EQ(order->status, 409);
    EXPECT_EQ(Json::parse(order->body).at("code"), "SANDBOX_INSTANCE_CHANGED");
    EXPECT_EQ(sandbox->status().revision, 0U);
    const auto accepted = cli.Post(base + "/orders", httplib::Headers{{"X-Basalt-Instance", instance}}, R"({"participant_id":1,"id":123,"side":"BUY","type":"LIMIT","price":1,"quantity":1})", "application/json");
    ASSERT_TRUE(accepted); EXPECT_EQ(accepted->status, 200);
    EXPECT_EQ(sandbox->status().revision, 1U);
    const auto duplicate = cli.Get(base + "/integrity", httplib::Headers{{"X-Basalt-Instance", instance}, {"X-Basalt-Instance", instance}});
    ASSERT_TRUE(duplicate); EXPECT_EQ(duplicate->status, 400);
}

TEST_F(HttpServerTest, SandboxExportsImmutableGenesisConfiguration) {
    auto cli = client();
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 50, 1));
    const auto response = cli.Get("/api/v1/sandbox/worlds/test-world/genesis.json");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto config = basalt::economy::parse_genesis_json(response->body);
    ASSERT_TRUE(config) << config.error().message;
    EXPECT_EQ(config.value().world_id, "test-world");
    EXPECT_EQ(config.value().allocations.at(0).cash, 1000);
    EXPECT_EQ(config.value().allocations.at(1).asset_quantity, 10U);
    EXPECT_EQ(response->get_header_value("Cache-Control"), "no-store");
    EXPECT_EQ(response->get_header_value("X-Basalt-Genesis-SHA256"), basalt::persistence::HistoryStore::sha256(response->body));
    const auto missing = cli.Get("/api/v1/sandbox/worlds/other/genesis.json");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
}

TEST_F(HttpServerTest, SandboxResearchUsesFinalizedTradesWithoutMutatingWorld) {
    auto cli = client();
    const std::string endpoint = "/api/v1/sandbox/worlds/test-world/markets/1/research/baseline";
    const auto early = cli.Post(endpoint, "{}", "application/json");
    ASSERT_TRUE(early); EXPECT_EQ(early->status, 422);
    for (std::uint64_t i = 0; i < 5; ++i) {
        ASSERT_TRUE(sandbox->submit(2, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(sandbox->submit(1, 2 * i + 2, basalt::Side::Buy, 50, 1));
        for (int step = 0; step < 60; ++step) ASSERT_TRUE(sandbox->step());
    }
    const auto before = sandbox->snapshot();
    const auto invalid = cli.Post(endpoint, R"({"unsupported":true})", "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    const auto bad_periods = cli.Post(endpoint, R"({"fast_period":5,"slow_period":2})", "application/json");
    ASSERT_TRUE(bad_periods); EXPECT_EQ(bad_periods->status, 400);
    const auto custom = cli.Post(endpoint, R"({"fast_period":2,"slow_period":3,"order_quantity":2})", "application/json");
    ASSERT_TRUE(custom); ASSERT_EQ(custom->status, 200) << custom->body;
    EXPECT_FALSE(Json::parse(custom->body).at("storage_uncertain").get<bool>());
    EXPECT_FALSE(Json::parse(custom->body).at("world_durable").get<bool>());
    EXPECT_EQ(Json::parse(custom->body).at("slow_period"), 3);
    EXPECT_EQ(Json::parse(custom->body).at("order_quantity"), 2);
    const auto custom_manifest = Json::parse(Json::parse(custom->body).at("manifest_json").get<std::string>());
    EXPECT_EQ(custom_manifest.at("strategy").at("config").at("order_quantity"), 2);
    const auto bad_quantity = cli.Post(endpoint, R"({"order_quantity":101})", "application/json");
    ASSERT_TRUE(bad_quantity); EXPECT_EQ(bad_quantity->status, 400);
    const auto wrong_world = cli.Post("/api/v1/sandbox/worlds/other/markets/1/research/baseline", "{}", "application/json");
    ASSERT_TRUE(wrong_world); EXPECT_EQ(wrong_world->status, 404);
    const auto response = cli.Post(endpoint, "{}", "application/json");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
    const auto result = Json::parse(response->body);
    EXPECT_EQ(result.at("source"), "SYNTHETIC_VIRTUAL_TIME");
    EXPECT_EQ(result.at("world_revision"), before.revision);
    EXPECT_EQ(result.at("bar_count"), 5);
    EXPECT_EQ(result.at("test_bar_count"), 3);
    EXPECT_EQ(result.at("empty_intervals_between_bars"), 0);
    EXPECT_EQ(result.at("strategy"), "SMA_CROSSOVER");
    EXPECT_TRUE(result.at("valid").get<bool>());
    ASSERT_EQ(result.at("equity_curve").size(), 4U);
    EXPECT_EQ(result.at("equity_curve").front().at("equity_research_units"), result.at("initial_cash_research_units"));
    EXPECT_EQ(result.at("equity_curve").back().at("equity_research_units"), result.at("final_equity_research_units"));
    EXPECT_EQ(result.at("fills").size(), result.at("execution_count").get<std::size_t>());
    EXPECT_EQ(result.at("dataset_sha256").get<std::string>().size(), 64U);
    EXPECT_EQ(result.at("dataset_sha256"), basalt::persistence::HistoryStore::sha256(result.at("dataset_csv").get<std::string>()));
    EXPECT_EQ(basalt::persistence::HistoryStore::parse_csv(result.at("dataset_csv").get<std::string>()).value().size(), 5U);
    const auto manifest_text = result.at("manifest_json").get<std::string>();
    EXPECT_EQ(result.at("manifest_sha256"), basalt::persistence::HistoryStore::sha256(manifest_text));
    EXPECT_EQ(Json::parse(manifest_text).at("dataset").at("sha256"), result.at("dataset_sha256"));
    const auto history = cli.Get("/api/v1/sandbox/worlds/test-world/markets/1/history.json");
    ASSERT_TRUE(history); ASSERT_EQ(history->status, 200);
    const auto to_hex = [](std::string_view bytes) {
        constexpr char digits[] = "0123456789abcdef";
        std::string hex; hex.reserve(bytes.size() * 2);
        for (const unsigned char byte : bytes) { hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]); }
        return hex;
    };
    const auto submit_history = [&](const std::string& bytes, Json settings = Json::object()) {
        httplib::Result response;
        const auto digest = basalt::persistence::HistoryStore::sha256(bytes);
        for (std::size_t offset = 0; offset < bytes.size(); offset += 16384) {
            const auto part = std::string_view(bytes).substr(offset, 16384);
            auto payload = settings;
            payload.update(Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", offset}, {"hex", to_hex(part)}});
            response = cli.Post("/api/v1/sandbox/worlds/test-world/research/history/chunk", payload.dump(), "application/json");
            if (!response || response->status != 200) break;
        }
        return response;
    };
    const auto imported = submit_history(history->body);
    ASSERT_TRUE(imported); ASSERT_EQ(imported->status, 200) << imported->body;
    const auto imported_result = Json::parse(imported->body).at("result");
    EXPECT_EQ(imported_result.at("history_source"), "IMPORTED_UNAUTHENTICATED_BUNDLE");
    EXPECT_EQ(imported_result.at("dataset_sha256"), result.at("dataset_sha256"));
    EXPECT_EQ(imported_result.at("output_sha256"), result.at("output_sha256"));
    EXPECT_EQ(imported_result.at("world_revision"), std::to_string(before.revision));
    const auto configured = submit_history(history->body, Json{{"fast_period", 2}, {"slow_period", 3}, {"order_quantity", 2}});
    ASSERT_TRUE(configured); ASSERT_EQ(configured->status, 200) << configured->body;
    EXPECT_EQ(Json::parse(configured->body).at("result").at("output_sha256"), Json::parse(custom->body).at("output_sha256"));
    const auto invalid_settings = submit_history(history->body, Json{{"fast_period", 5}, {"slow_period", 2}});
    ASSERT_TRUE(invalid_settings); EXPECT_EQ(invalid_settings->status, 400);
    auto tampered = Json::parse(history->body);
    tampered["dataset_csv"] = tampered["dataset_csv"].get<std::string>() + "bad";
    const auto rejected = submit_history(tampered.dump());
    ASSERT_TRUE(rejected); EXPECT_EQ(rejected->status, 422);
    auto bad_time = Json::parse(history->body);
    bad_time["virtual_time_ns"] = "1";
    const auto time_rejected = submit_history(bad_time.dump());
    ASSERT_TRUE(time_rejected); EXPECT_EQ(time_rejected->status, 422);
    auto bad_tick = Json::parse(history->body);
    bad_tick["tick_size_minor"] = "3";
    const auto tick_rejected = submit_history(bad_tick.dump());
    ASSERT_TRUE(tick_rejected); EXPECT_EQ(tick_rejected->status, 422);
    auto foreign_history = Json::parse(history->body);
    foreign_history["world_id"] = "foreign-source";
    const auto foreign_run = submit_history(foreign_history.dump());
    ASSERT_TRUE(foreign_run); ASSERT_EQ(foreign_run->status, 200);
    EXPECT_EQ(Json::parse(foreign_run->body).at("result").at("world_id"), "foreign-source");
    auto large_history = Json::parse(history->body);
    large_history["instrument_id"] = "9007199254740995";
    auto csv = large_history.at("dataset_csv").get<std::string>();
    csv.resize(csv.find('\n') + 1);
    for (std::uint64_t i = 0; i < 500; ++i)
        csv += std::to_string(i * 60'000'000'000ULL + 2) + ",5000,5000,5000,5000,1\n";
    large_history["dataset_csv"] = csv;
    large_history["csv_sha256"] = basalt::persistence::HistoryStore::sha256(csv);
    large_history["bar_count"] = 500;
    large_history["virtual_time_ns"] = std::to_string(500ULL * 60'000'000'000ULL);
    ASSERT_GT(large_history.dump().size(), 16384U);
    const auto large_run = submit_history(large_history.dump());
    ASSERT_TRUE(large_run); ASSERT_EQ(large_run->status, 200) << large_run->body;
    EXPECT_EQ(Json::parse(large_run->body).at("result").at("instrument_id"), "9007199254740995");
    EXPECT_EQ(Json::parse(large_run->body).at("result").at("bar_count"), 500);
    EXPECT_EQ(sandbox->snapshot().revision, before.revision);
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).cash, before.accounts.at(1).cash);
}

TEST_F(HttpServerTest, SandboxResearchReturnsActualSimulatedFillsAndEquity) {
    auto cli = client();
    for (std::uint64_t i = 0; i < 20; ++i) {
        const basalt::Price price = i == 17 ? 40 : i == 18 ? 60 : 50;
        const auto seller = i % 2 == 0 ? 2 : 1;
        const auto buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(sandbox->submit(seller, 2 * i + 1, basalt::Side::Sell, price, 1));
        ASSERT_TRUE(sandbox->submit(buyer, 2 * i + 2, basalt::Side::Buy, price, 1));
        for (int step = 0; step < 60; ++step) ASSERT_TRUE(sandbox->step());
    }
    const auto before = sandbox->snapshot();
    const auto response = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", "{}", "application/json");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
    const auto result = Json::parse(response->body);
    ASSERT_TRUE(result.at("valid").get<bool>());
    ASSERT_EQ(result.at("fills").size(), 1U);
    const auto history = cli.Get("/api/v1/sandbox/worlds/test-world/markets/1/history.json");
    ASSERT_TRUE(history); ASSERT_EQ(history->status, 200);
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    for (const unsigned char byte : history->body) { hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]); }
    const auto upload = Json{{"sha256", basalt::persistence::HistoryStore::sha256(history->body)},
        {"total", history->body.size()}, {"offset", 0}, {"hex", hex}}.dump();
    const auto imported = cli.Post("/api/v1/sandbox/worlds/test-world/research/history/chunk", upload, "application/json");
    ASSERT_TRUE(imported); ASSERT_EQ(imported->status, 200) << imported->body;
    const auto imported_result = Json::parse(imported->body).at("result");
    EXPECT_EQ(imported_result.at("output_sha256"), result.at("output_sha256"));
    EXPECT_EQ(imported_result.at("fills"), result.at("fills"));
    EXPECT_EQ(result.at("execution_count"), 1);
    ASSERT_FALSE(result.at("signals").empty());
    EXPECT_EQ(result.at("signals").front().at("side"), "BUY");
    EXPECT_TRUE(result.at("signals").front().at("approved").get<bool>());
    EXPECT_EQ(result.at("signals").front().at("risk_code"), "ACCEPTED");
    const auto& fill = result.at("fills").front();
    EXPECT_EQ(fill.at("side"), "BUY");
    EXPECT_EQ(fill.at("price_research_units"), "5000");
    EXPECT_EQ(fill.at("quantity"), "1");
    EXPECT_EQ(fill.at("fee_research_units"), "0");
    const auto larger = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"order_quantity":2})", "application/json");
    ASSERT_TRUE(larger); ASSERT_EQ(larger->status, 200) << larger->body;
    const auto sized = Json::parse(larger->body);
    ASSERT_FALSE(sized.at("signals").empty());
    EXPECT_EQ(sized.at("signals").front().at("quantity"), "2");
    ASSERT_EQ(sized.at("fills").size(), 1U);
    EXPECT_EQ(sized.at("fills").front().at("quantity"), "1"); // bar volume limits the fill
    const auto slipped = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"slippage_ticks":2})", "application/json");
    ASSERT_TRUE(slipped); ASSERT_EQ(slipped->status, 200) << slipped->body;
    const auto with_slippage = Json::parse(slipped->body);
    EXPECT_EQ(with_slippage.at("slippage_ticks"), 2);
    EXPECT_EQ(with_slippage.at("slippage_cost_research_units"), "200");
    EXPECT_EQ(with_slippage.at("total_fees_research_units"), "0");
    ASSERT_EQ(with_slippage.at("fills").size(), 1U);
    EXPECT_EQ(with_slippage.at("fills").front().at("price_research_units"), "5200");
    const auto fee_run = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"fee_basis_points":100})", "application/json");
    ASSERT_TRUE(fee_run); ASSERT_EQ(fee_run->status, 200) << fee_run->body;
    const auto with_fee = Json::parse(fee_run->body);
    ASSERT_EQ(with_fee.at("fills").size(), 1U);
    EXPECT_EQ(with_fee.at("fills").front().at("fee_research_units"), "50");
    EXPECT_EQ(with_fee.at("fee_basis_points"), 100);
    EXPECT_EQ(with_fee.at("total_fees_research_units"), "50");
    EXPECT_EQ(with_fee.at("slippage_cost_research_units"), "0");
    EXPECT_EQ(with_fee.at("final_equity_research_units"), "9999950");
    bool found_fee_impact = false, found_profit_factor = false;
    for (const auto& metric : with_fee.at("metrics")) {
        if (metric.at("name") == "Fee Impact") { found_fee_impact = true; EXPECT_EQ(metric.at("amount_research_units"), "50"); }
        if (metric.at("name") == "Profit Factor") { found_profit_factor = true; EXPECT_TRUE(metric.at("value").is_null()); EXPECT_EQ(metric.at("status"), "NO_GROSS_LOSSES"); }
    }
    EXPECT_TRUE(found_fee_impact); EXPECT_TRUE(found_profit_factor);
    const auto small_cash = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"fee_basis_points":100,"initial_cash_units":1})", "application/json");
    ASSERT_TRUE(small_cash); ASSERT_EQ(small_cash->status, 200) << small_cash->body;
    const auto small_result = Json::parse(small_cash->body);
    EXPECT_EQ(small_result.at("initial_cash_research_units"), "10000");
    EXPECT_EQ(small_result.at("final_equity_research_units"), "9950");
    const auto underfunded = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"order_quantity":100,"initial_cash_units":1})", "application/json");
    ASSERT_TRUE(underfunded); ASSERT_EQ(underfunded->status, 200) << underfunded->body;
    const auto underfunded_result = Json::parse(underfunded->body);
    EXPECT_EQ(underfunded_result.at("execution_count"), 0);
    EXPECT_EQ(underfunded_result.at("final_equity_research_units"), "10000");
    const auto invalid_cash = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"initial_cash_units":0})", "application/json");
    ASSERT_TRUE(invalid_cash); EXPECT_EQ(invalid_cash->status, 400);
    const auto invalid_fee = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"fee_basis_points":1001})", "application/json");
    ASSERT_TRUE(invalid_fee); EXPECT_EQ(invalid_fee->status, 400);
    const auto invalid_slippage = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline", R"({"slippage_ticks":11})", "application/json");
    ASSERT_TRUE(invalid_slippage); EXPECT_EQ(invalid_slippage->status, 400);
    EXPECT_EQ(result.at("equity_curve").back().at("equity_research_units"), result.at("final_equity_research_units"));
    EXPECT_EQ(sandbox->snapshot().revision, before.revision);
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).cash, before.accounts.at(1).cash);
}

TEST_F(HttpServerTest, SandboxRejectsDuplicateMutationFieldsWithoutChangingWorld) {
    auto cli = client();
    const auto before = sandbox->snapshot();
    const auto order = cli.Post("/api/v1/sandbox/worlds/test-world/orders",
        R"({"participant_id":2,"id":1,"side":"BUY","s\u0069de":"SELL","type":"LIMIT","price":50,"quantity":1})", "application/json");
    ASSERT_TRUE(order); EXPECT_EQ(order->status, 400);
    EXPECT_EQ(Json::parse(order->body).at("code"), "DUPLICATE_FIELD");
    const auto research = cli.Post("/api/v1/sandbox/worlds/test-world/markets/1/research/baseline",
        R"({"initial_cash_units":1,"initial_cash_units":1000})", "application/json");
    ASSERT_TRUE(research); EXPECT_EQ(research->status, 400);
    EXPECT_EQ(Json::parse(research->body).at("code"), "DUPLICATE_FIELD");
    EXPECT_EQ(sandbox->snapshot().revision, before.revision);
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).cash, before.accounts.at(1).cash);
}

TEST_F(HttpServerTest, SandboxOrderReceiptReportsSelfTradeCancellation) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 50, 2));
    ASSERT_TRUE(sandbox->submit(1, 3, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(sandbox->submit(2, 5, basalt::Side::Sell, 40, 1));
    const auto response = cli.Post(base + "/orders", R"({"participant_id":1,"id":4,"side":"BUY","type":"LIMIT","price":50,"quantity":2})", "application/json");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
    const auto result = Json::parse(response->body);
    EXPECT_EQ(result.at("status"), "CANCELLED");
    EXPECT_EQ(result.at("cancellation_reason"), "SELF_TRADE_PREVENTION");
    EXPECT_EQ(result.at("filled_quantity"), 1);
    EXPECT_EQ(result.at("remaining_quantity"), 0);
    const auto receipt = cli.Get(base + "/orders/4?participant_id=1");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    EXPECT_EQ(Json::parse(receipt->body).at("current_status"), "CANCELLED");
    EXPECT_EQ(Json::parse(receipt->body).at("cumulative_filled"), 1);
    EXPECT_EQ(Json::parse(receipt->body).at("cancelled_quantity"), 1);
    EXPECT_EQ(Json::parse(receipt->body).at("cancellation_reason"), "SELF_TRADE_PREVENTION");
}

class MultiAssetSandboxHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] bool multi_asset() const override { return true; }
};

TEST_F(HttpServerTest, CreatesIsolatedVolatileWorldAndTradesWithoutChangingDefault) {
    auto cli = client();
    const auto initial = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(initial); ASSERT_EQ(initial->status, 200);
    const auto instance = Json::parse(initial->body).at("instance_id").get<std::string>();
    const auto id = "v-" + instance + "-experiment";
    basalt::economy::GenesisConfig config{1, id, 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    const auto body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(config))}}.dump();
    const auto rejected = cli.Post("/api/v1/sandbox/worlds", httplib::Headers{{"Origin", "http://example.com"}}, body, "application/json");
    ASSERT_TRUE(rejected); EXPECT_EQ(rejected->status, 403);
    const auto stale = cli.Post("/api/v1/sandbox/worlds", httplib::Headers{{"X-Basalt-Instance", std::string(32, '0')}}, body, "application/json");
    ASSERT_TRUE(stale); EXPECT_EQ(stale->status, 409);
    const auto created = cli.Post("/api/v1/sandbox/worlds", httplib::Headers{{"X-Basalt-Instance", instance}}, body, "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201);
    EXPECT_FALSE(Json::parse(created->body).at("durable").get<bool>());
    const auto duplicate = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
    ASSERT_TRUE(duplicate); EXPECT_EQ(duplicate->status, 409);
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing); ASSERT_EQ(listing->status, 200);
    EXPECT_EQ(Json::parse(listing->body).at("worlds").size(), 2U);
    const auto base = "/api/v1/sandbox/worlds/" + id;
    const auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":50,"quantity":4})", "application/json");
    const auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":60,"quantity":4})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200); ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    const auto second = cli.Get(base);
    ASSERT_TRUE(second); ASSERT_EQ(second->status, 200);
    const auto state = Json::parse(second->body);
    EXPECT_EQ(state.at("world_id"), id); EXPECT_EQ(state.at("world_route_id"), id);
    EXPECT_EQ(state.at("revision"), 2); EXPECT_EQ(state.at("accounts").at(0).at("cash"), 800);
    EXPECT_EQ(state.at("accounts").at(1).at("cash"), 200);
    EXPECT_EQ(state.at("trades").size(), 1U);
    const auto history = cli.Get(base + "/markets/1/executions?order=desc");
    ASSERT_TRUE(history); ASSERT_EQ(history->status, 200);
    EXPECT_EQ(Json::parse(history->body).at("executions").size(), 1U);
    const auto primary = cli.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(primary); ASSERT_EQ(primary->status, 200);
    EXPECT_EQ(Json::parse(primary->body).at("world_id"), "test-world");
    EXPECT_EQ(Json::parse(primary->body).at("revision"), 0);
    auto lease = basalt::server::HttpServerTestAccess::lease(*server, id);
    ASSERT_TRUE(lease);
    const auto busy = cli.Delete(base, "{}", "application/json");
    ASSERT_TRUE(busy); EXPECT_EQ(busy->status, 409);
    EXPECT_EQ(Json::parse(busy->body).at("code"), "WORLD_BUSY");
    const auto still_present = cli.Get(base);
    ASSERT_TRUE(still_present); EXPECT_EQ(still_present->status, 200);
    lease.reset();
    const auto removed = cli.Delete(base, "{}", "application/json");
    ASSERT_TRUE(removed); EXPECT_EQ(removed->status, 200);
    const auto absent = cli.Get(base);
    ASSERT_TRUE(absent); EXPECT_EQ(absent->status, 404);
    const auto reuse = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
    ASSERT_TRUE(reuse); EXPECT_EQ(reuse->status, 409);
    const auto default_delete = cli.Delete("/api/v1/sandbox/worlds/test-world", "{}", "application/json");
    ASSERT_TRUE(default_delete); EXPECT_EQ(default_delete->status, 404);
}

TEST_F(HttpServerTest, VolatileWorldCreationValidatesIdentityGenesisAndCapacity) {
    auto cli = client();
    const auto status = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(status); ASSERT_EQ(status->status, 200);
    const auto instance = Json::parse(status->body).at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig config{1, "wrong-prefix", 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    const auto request = [&] { return Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(config))}}.dump(); };
    const auto wrong_id = cli.Post("/api/v1/sandbox/worlds", request(), "application/json");
    ASSERT_TRUE(wrong_id); EXPECT_EQ(wrong_id->status, 400);
    config.world_id = "v-" + instance + "-invalid";
    config.issued_cash = 999;
    const auto invalid = cli.Post("/api/v1/sandbox/worlds", request(), "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    config.issued_cash = 1000;
    for (int i = 0; i < 8; ++i) {
        config.world_id = "v-" + instance + "-world" + std::to_string(i);
        const auto created = cli.Post("/api/v1/sandbox/worlds", request(), "application/json");
        ASSERT_TRUE(created); ASSERT_EQ(created->status, 201);
    }
    config.world_id = "v-" + instance + "-overflow";
    const auto full = cli.Post("/api/v1/sandbox/worlds", request(), "application/json");
    ASSERT_TRUE(full); EXPECT_EQ(full->status, 409);
    EXPECT_EQ(Json::parse(full->body).at("code"), "WORLD_CAPACITY");
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing); EXPECT_EQ(Json::parse(listing->body).at("worlds").size(), 9U);
}

TEST_F(HttpServerTest, ImportsVersionedGenesisWithoutRoundingFullWidthSeed) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing); ASSERT_EQ(listing->status, 200);
    const auto registry = Json::parse(listing->body);
    ASSERT_TRUE(registry.at("genesis_import_supported").get<bool>());
    const auto instance = registry.at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig genesis{1, "original-world", UINT64_MAX, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    genesis.version = 4;
    genesis.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    const auto original = Json::parse(basalt::economy::serialize_genesis_json(genesis));
    const auto body = Json{{"storage", "VOLATILE"}, {"name", "imported"}, {"genesis", original}}.dump();
    const auto invalid = cli.Post("/api/v1/sandbox/worlds", Json{{"storage", "VOLATILE"}, {"name", "../unsafe"}, {"genesis", original}}.dump(), "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    const auto duplicate = cli.Post("/api/v1/sandbox/worlds", R"({"storage":"VOLATILE","name":"one","name":"two","genesis":{}})", "application/json");
    ASSERT_TRUE(duplicate); EXPECT_EQ(duplicate->status, 400);
    const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    const auto id = "v-" + instance + "-imported";
    EXPECT_EQ(Json::parse(created->body).at("world_id"), id);
    const auto exported = cli.Get("/api/v1/sandbox/worlds/" + id + "/genesis.json");
    ASSERT_TRUE(exported); ASSERT_EQ(exported->status, 200);
    auto expected = original; expected["world_id"] = id;
    EXPECT_EQ(Json::parse(exported->body), expected);
    EXPECT_EQ(Json::parse(exported->body).at("seed").get<std::uint64_t>(), UINT64_MAX);
    const auto base = "/api/v1/sandbox/worlds/" + id;
    const auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"instrument_id":2,"side":"SELL","type":"LIMIT","price":40,"quantity":2})", "application/json");
    const auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":2,"instrument_id":2,"side":"BUY","type":"LIMIT","price":40,"quantity":2})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(Json::parse(buy->body).at("filled_quantity"), 2);
}

TEST_F(HttpServerTest, KeepsLegacyGenesisUploadsSeparateFromExplicitInstanceId) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id");
    const std::string base = "/api/v1/sandbox/worlds/genesis-import/";
    const auto digest = basalt::persistence::HistoryStore::sha256("ab");
    Json body{{"sha256", digest}, {"total", 2}, {"offset", 0}, {"hex", "61"}};
    const auto started = cli.Post(base + "chunk", body.dump(), "application/json");
    ASSERT_TRUE(started);
    ASSERT_EQ(started->status, 200);
    const auto cancel = cli.Post(base + "cancel", Json{{"sha256", digest}, {"transfer_id", instance}}.dump(), "application/json");
    ASSERT_TRUE(cancel);
    ASSERT_EQ(cancel->status, 200);
    EXPECT_FALSE(Json::parse(cancel->body).at("discarded").get<bool>());
    body["offset"] = 1;
    body["hex"] = "62";
    const auto finished = cli.Post(base + "chunk", body.dump(), "application/json");
    ASSERT_TRUE(finished);
    ASSERT_EQ(finished->status, 200);
    EXPECT_TRUE(Json::parse(finished->body).at("complete").get<bool>());
}

TEST_F(HttpServerTest, DoesNotRevokeAnActiveGenesisTransferOnDigestMismatch) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/genesis-import/";
    const std::string transfer(32, 'a');
    const auto digest = basalt::persistence::HistoryStore::sha256("ab");
    Json body{{"sha256", digest}, {"total", 2}, {"offset", 0}, {"hex", "61"}, {"transfer_id", transfer}};
    const auto started = cli.Post(base + "chunk", body.dump(), "application/json");
    ASSERT_TRUE(started);
    ASSERT_EQ(started->status, 200);
    const auto cancel = cli.Post(base + "cancel", Json{{"sha256", std::string(64, '0')}, {"transfer_id", transfer}}.dump(), "application/json");
    ASSERT_TRUE(cancel);
    ASSERT_EQ(cancel->status, 200);
    EXPECT_FALSE(Json::parse(cancel->body).at("discarded").get<bool>());
    body["offset"] = 1;
    body["hex"] = "62";
    const auto finished = cli.Post(base + "chunk", body.dump(), "application/json");
    ASSERT_TRUE(finished);
    ASSERT_EQ(finished->status, 200);
    EXPECT_TRUE(Json::parse(finished->body).at("complete").get<bool>());
}

TEST_F(HttpServerTest, ImportsLargeGenesisInCheckedChunksWithoutRounding) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto registry = Json::parse(listing->body);
    ASSERT_TRUE(registry.at("genesis_chunk_import_supported").get<bool>());
    ASSERT_TRUE(registry.at("genesis_transfer_id_supported").get<bool>());
    const auto instance = registry.at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig genesis{1, "original", UINT64_MAX, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    const auto bytes = std::string(70000, ' ') + basalt::economy::serialize_genesis_json(genesis);
    const auto digest = basalt::persistence::HistoryStore::sha256(bytes);
    const auto hex = [](std::string_view data) {
        constexpr char digits[] = "0123456789abcdef";
        std::string result; result.reserve(data.size() * 2);
        for (unsigned char value : data) { result.push_back(digits[value >> 4]); result.push_back(digits[value & 15]); }
        return result;
    };
    const auto chunk_path = "/api/v1/sandbox/worlds/genesis-import/chunk";
    const auto initial_chunk = Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", 0}, {"hex", hex(" ")}}.dump();
    const auto stale = cli.Post(chunk_path, httplib::Headers{{"X-Basalt-Instance", std::string(32, '0')}}, initial_chunk, "application/json");
    ASSERT_TRUE(stale); EXPECT_EQ(stale->status, 409);
    const auto out_of_order = Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", 1}, {"hex", hex(" ")}}.dump();
    const auto rejected = cli.Post(chunk_path, out_of_order, "application/json"); ASSERT_TRUE(rejected); EXPECT_EQ(rejected->status, 400);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 16384) {
        const auto size = std::min<std::size_t>(16384, bytes.size() - offset);
        const auto body = Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", offset}, {"hex", hex(std::string_view(bytes).substr(offset, size))}}.dump();
        const auto response = cli.Post(chunk_path, httplib::Headers{{"X-Basalt-Instance", instance}}, body, "application/json");
        ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
        const auto progress = Json::parse(response->body);
        EXPECT_EQ(progress.at("received"), offset + size);
        EXPECT_EQ(progress.at("complete"), offset + size == bytes.size());
    }
    const auto create = Json{{"storage", "VOLATILE"}, {"name", "large-import"}, {"genesis_upload_sha256", digest}}.dump();
    const auto created = cli.Post("/api/v1/sandbox/worlds", create, "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    const auto exported = cli.Get("/api/v1/sandbox/worlds/v-" + instance + "-large-import/genesis.json");
    ASSERT_TRUE(exported); ASSERT_EQ(exported->status, 200);
    EXPECT_EQ(Json::parse(exported->body).at("seed").get<std::uint64_t>(), UINT64_MAX);
    const auto consumed = cli.Post("/api/v1/sandbox/worlds", create, "application/json");
    ASSERT_TRUE(consumed); EXPECT_EQ(consumed->status, 409);
    const auto partial = cli.Post(chunk_path, initial_chunk, "application/json"); ASSERT_TRUE(partial); ASSERT_EQ(partial->status, 200);
    const auto cancelled = cli.Post("/api/v1/sandbox/worlds/genesis-import/cancel", Json{{"sha256", digest}}.dump(), "application/json");
    ASSERT_TRUE(cancelled); ASSERT_EQ(cancelled->status, 200); EXPECT_TRUE(Json::parse(cancelled->body).at("discarded").get<bool>());
    const auto missing = cli.Post("/api/v1/sandbox/worlds", create, "application/json"); ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 409);
    const std::string closed_id(32, 'a'), active_id(32, 'b');
    const auto cancel_first = cli.Post("/api/v1/sandbox/worlds/genesis-import/cancel", Json{{"sha256", digest}, {"transfer_id", closed_id}}.dump(), "application/json");
    ASSERT_TRUE(cancel_first); ASSERT_EQ(cancel_first->status, 200);
    const auto late_body = Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", 0}, {"hex", hex(" ")}, {"transfer_id", closed_id}}.dump();
    const auto late = cli.Post(chunk_path, late_body, "application/json"); ASSERT_TRUE(late); EXPECT_EQ(late->status, 409);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 16384) {
        const auto size = std::min<std::size_t>(16384, bytes.size() - offset);
        const auto body = Json{{"sha256", digest}, {"total", bytes.size()}, {"offset", offset}, {"hex", hex(std::string_view(bytes).substr(offset, size))}, {"transfer_id", active_id}}.dump();
        const auto response = cli.Post(chunk_path, body, "application/json"); ASSERT_TRUE(response); ASSERT_EQ(response->status, 200) << response->body;
    }
    const auto identified_create = Json{{"storage", "VOLATILE"}, {"name", "identified-import"}, {"genesis_upload_sha256", digest}, {"genesis_transfer_id", active_id}}.dump();
    const auto identified = cli.Post("/api/v1/sandbox/worlds", identified_create, "application/json"); ASSERT_TRUE(identified); ASSERT_EQ(identified->status, 201) << identified->body;
    auto after_body = Json::parse(late_body); after_body["transfer_id"] = active_id;
    const auto after = cli.Post(chunk_path, after_body.dump(), "application/json"); ASSERT_TRUE(after); EXPECT_EQ(after->status, 409);
}

TEST_F(HttpServerTest, WorldCreationRejectsUntradeableTickSizes) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig genesis{1, "v-" + instance + "-tick", 42, 1, "BSC", 2,
        2'000'000'000'000LL, 1, "ORE", basalt::MAX_ORDER_PRICE + 1, 1, {{1, 2'000'000'000'000LL, 0}, {2, 0, 1}}};
    const auto create = [&] { return cli.Post("/api/v1/sandbox/worlds", Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(genesis))}}.dump(), "application/json"); };
    auto rejected = create(); ASSERT_TRUE(rejected); EXPECT_EQ(rejected->status, 400);
    EXPECT_EQ(Json::parse(rejected->body).at("code"), "INVALID_TICK_SIZE");
    genesis.tick_size = basalt::MAX_ORDER_PRICE; genesis.version = 2;
    genesis.additional_instruments = {{2, "COPPER", basalt::MAX_ORDER_PRICE + 1, 1, {{2, 1}}}};
    rejected = create(); ASSERT_TRUE(rejected); EXPECT_EQ(rejected->status, 400);
    genesis.additional_instruments[0].tick_size = basalt::MAX_ORDER_PRICE;
    const auto created = create(); ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    const auto base = "/api/v1/sandbox/worlds/" + genesis.world_id + "/orders";
    const auto sell = cli.Post(base, R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":1000000000000,"quantity":1})", "application/json");
    const auto buy = cli.Post(base, R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":1000000000000,"quantity":1})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200); ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(Json::parse(buy->body).at("filled_quantity"), 1);
}

TEST_F(HttpServerTest, CreatesWorldWithFullWidthIssuance) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig genesis{1, "v-" + instance + "-wide", 42, 1, "BSC", 2,
        INT64_MAX, 1, "ORE", 1, UINT64_MAX, {{1, INT64_MAX, 0}, {2, 0, UINT64_MAX}}};
    const auto body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(genesis))}}.dump();
    const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json"); ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/v-" + instance + "-wide"); ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    const auto state = Json::parse(snapshot->body);
    EXPECT_EQ(state.at("issued_cash"), "9223372036854775807");
    EXPECT_EQ(state.at("issued_assets"), "18446744073709551615");
    EXPECT_EQ(state.at("accounts").at(0).at("cash"), "9223372036854775807");
    EXPECT_EQ(state.at("accounts").at(1).at("assets"), "18446744073709551615");
}

TEST_F(HttpServerTest, OperatingSnapshotDistinguishesResearcherAndPublishedEarnings) {
    auto cli = client();
    const auto result = cli.Post("/api/v1/sandbox/worlds",
        R"({"storage":"VOLATILE","name":"operations","scenario":"equilibrium","warmup_steps":30})", "application/json");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->status, 201) << result->body;
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    const auto reply = cli.Get("/api/v1/sandbox/worlds/v-" + instance + "-operations");
    ASSERT_TRUE(reply);
    ASSERT_EQ(reply->status, 200);
    const auto state = Json::parse(reply->body);
    const auto& o = state.at("operations");
    EXPECT_EQ(o.at("step"), 30);
    EXPECT_EQ(o.at("history").at(0).at("publish_step"), 32);
    EXPECT_EQ(o.at("history").at(0).at("statements").size(), 12U);
    EXPECT_EQ(o.at("markets").size(), 12U);
    for (const auto& p : state.at("participants"))
        EXPECT_TRUE(p.at("mandate").at("eligible_period").is_null());
}

TEST_F(HttpServerTest, CreatesAnIndependentScenarioWorldFromPreset) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing); ASSERT_EQ(listing->status, 200);
    const auto registry = Json::parse(listing->body);
    ASSERT_EQ(registry.at("scenario_presets").size(), 7U);
    EXPECT_EQ(registry.at("scenario_presets").at(5), "equilibrium");
    EXPECT_EQ(registry.at("scenario_presets").at(6), "steady");
    const auto instance = registry.at("instance_id").get<std::string>();
    const auto bad = cli.Post("/api/v1/sandbox/worlds", R"({"storage":"VOLATILE","name":"experiment","scenario":"unknown"})", "application/json");
    ASSERT_TRUE(bad); EXPECT_EQ(bad->status, 400);
    const auto bad_seed = cli.Post("/api/v1/sandbox/worlds", R"({"storage":"VOLATILE","name":"experiment","scenario":"sector-shock","seed":"18446744073709551616"})", "application/json");
    ASSERT_TRUE(bad_seed); EXPECT_EQ(bad_seed->status, 400);
    const auto created = cli.Post("/api/v1/sandbox/worlds", R"({"storage":"VOLATILE","name":"experiment","scenario":"sector-shock","seed":"18446744073709551615"})", "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    const auto id = "v-" + instance + "-experiment";
    const auto world = cli.Get("/api/v1/sandbox/worlds/" + id);
    ASSERT_TRUE(world); ASSERT_EQ(world->status, 200);
    const auto state = Json::parse(world->body);
    EXPECT_EQ(state.at("scenario_name"), "sector-shock");
    const auto genesis = cli.Get("/api/v1/sandbox/worlds/" + id + "/genesis.json");
    ASSERT_TRUE(genesis); EXPECT_EQ(Json::parse(genesis->body).at("seed").get<std::uint64_t>(), UINT64_MAX);
    EXPECT_EQ(state.at("revision"), 0);
    EXPECT_TRUE(state.at("trades").empty());
    EXPECT_FALSE(state.at("events").empty());
    const auto step = cli.Post("/api/v1/sandbox/worlds/" + id + "/step", "{}", "application/json");
    ASSERT_TRUE(step); ASSERT_EQ(step->status, 200);
    const auto advanced = cli.Get("/api/v1/sandbox/worlds/" + id);
    ASSERT_TRUE(advanced); EXPECT_EQ(Json::parse(advanced->body).at("revision"), 1);
    const auto primary = cli.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(primary); EXPECT_EQ(Json::parse(primary->body).at("revision"), 0);
}

TEST_F(HttpServerTest, SameScenarioSeedReplaysAcrossIndependentWorlds) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    const auto base = "/api/v1/sandbox/worlds/v-" + instance + "-";
    for (const auto* name : {"replica1", "replica2"}) {
        const auto body = Json{{"storage", "VOLATILE"}, {"name", name}, {"scenario", "high-volatility"}, {"seed", "9007199254740993"}}.dump();
        const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    }
    for (int i = 0; i < 5; ++i) {
        for (const auto* name : {"replica1", "replica2"}) {
            const auto step = cli.Post(base + name + "/step", "{}", "application/json");
            ASSERT_TRUE(step); ASSERT_EQ(step->status, 200) << step->body;
        }
    }
    const auto first = cli.Get(base + "replica1");
    const auto second = cli.Get(base + "replica2");
    ASSERT_TRUE(first); ASSERT_EQ(first->status, 200);
    ASSERT_TRUE(second); ASSERT_EQ(second->status, 200);
    const auto left = Json::parse(first->body), right = Json::parse(second->body);
    for (const auto* key : {"revision", "virtual_time_ns", "accounts", "bids", "asks", "working_orders", "trades", "events"})
        EXPECT_EQ(left.at(key), right.at(key)) << key;
}

TEST_F(HttpServerTest, ScenarioWarmupPublishesRealBoundedActivity) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto registry = Json::parse(listing->body);
    EXPECT_TRUE(registry.at("scenario_warmup_supported").get<bool>());
    const auto instance = registry.at("instance_id").get<std::string>();
    for (const auto* invalid : {"-1", "201", "1.5", "\"20\""}) {
        const auto body = std::string(R"({"storage":"VOLATILE","name":"warm","scenario":"normal","warmup_steps":)") + invalid + "}";
        const auto response = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(response); EXPECT_EQ(response->status, 400);
    }
    const auto created = cli.Post("/api/v1/sandbox/worlds", R"({"storage":"VOLATILE","name":"warm","scenario":"normal","seed":"42","warmup_steps":20})", "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    EXPECT_EQ(Json::parse(created->body).at("revision"), 20);
    EXPECT_EQ(Json::parse(created->body).at("warmup_steps"), 20);
    const auto world = cli.Get("/api/v1/sandbox/worlds/v-" + instance + "-warm");
    ASSERT_TRUE(world); ASSERT_EQ(world->status, 200);
    const auto state = Json::parse(world->body);
    EXPECT_EQ(state.at("revision"), 20);
    EXPECT_GT(state.at("accepted_order_count").get<std::size_t>(), 0U);
    const auto primary = cli.Get("/api/v1/sandbox/active"); ASSERT_TRUE(primary);
    EXPECT_EQ(Json::parse(primary->body).at("revision"), 0);
}

// Block only the first reservation for one ID. Release before joining the
// worker, including when a fatal assertion aborts a concurrency test.
struct ReservationGate {
    std::mutex mutex;
    std::condition_variable cv;
    bool entered{};
    bool released{};

    void arrive() {
        std::unique_lock lock(mutex);
        if (entered) return;
        entered = true;
        cv.notify_all();
        cv.wait(lock, [&] { return released; });
    }
    bool wait_for_entry() {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, std::chrono::seconds(10), [&] { return entered; });
    }
    struct ReleaseOnExit {
        ReservationGate& gate;
        ~ReleaseOnExit() {
            std::lock_guard lock(gate.mutex);
            gate.released = true;
            gate.cv.notify_all();
        }
    };
};

std::shared_ptr<ReservationGate> hold_reservation(basalt::server::HttpServer& server, const std::string& target) {
    auto gate = std::make_shared<ReservationGate>();
    basalt::server::HttpServerTestAccess::set_after_world_reservation(
        server, [gate, target](const std::string& id) {
            if (id == target) gate->arrive();
        });
    return gate;
}

TEST_F(HttpServerTest, WarmupReservesCapacityWithoutBlockingOtherWorlds) {
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    basalt::economy::GenesisConfig genesis{1, "unused", 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    for (int i = 0; i < 7; ++i) {
        genesis.world_id = "v-" + instance + "-fill" + std::to_string(i);
        const auto body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(genesis))}}.dump();
        const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(created); ASSERT_EQ(created->status, 201);
    }
    const auto warming_id = "v-" + instance + "-warming";
    const auto body = std::string(R"({"storage":"VOLATILE","name":"warming","scenario":"normal","warmup_steps":1})");
    const auto gate = hold_reservation(*server, warming_id);
    int result_status = 0;
    std::jthread creator([&] {
        auto other = client();
        const auto result = other.Post("/api/v1/sandbox/worlds", body, "application/json");
        result_status = result ? result->status : -1;
    });
    {
        ReservationGate::ReleaseOnExit release_on_exit{*gate};
        ASSERT_TRUE(gate->wait_for_entry());

        cli.set_read_timeout(5);
        const auto duplicate = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(duplicate);
        ASSERT_EQ(duplicate->status, 409) << duplicate->body;
        EXPECT_EQ(Json::parse(duplicate->body).at("code"), "WORLD_EXISTS");
        genesis.world_id = "v-" + instance + "-overflow";
        const auto overflow_body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(genesis))}}.dump();
        const auto overflow = cli.Post("/api/v1/sandbox/worlds", overflow_body, "application/json");
        ASSERT_TRUE(overflow);
        ASSERT_EQ(overflow->status, 409) << overflow->body;
        EXPECT_EQ(Json::parse(overflow->body).at("code"), "WORLD_CAPACITY");
        const auto status = cli.Get("/api/v1/sandbox/active/status");
        ASSERT_TRUE(status);
        EXPECT_EQ(status->status, 200);
    }
    creator.join();
    EXPECT_FALSE(basalt::server::HttpServerTestAccess::pending(*server, warming_id));
    EXPECT_EQ(result_status, 201);
}

TEST_F(HttpServerTest, ArchiveKeepsOtherWorldsAvailableAndRejectsNewLeases) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-archive-busy-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    ASSERT_TRUE(server->enable_durable_worlds(dir));
    auto cli = client();
    const std::string registry = "/api/v1/sandbox/worlds";
    const auto created = cli.Post(registry, R"({"storage":"DURABLE","name":"archiving","scenario":"normal"})", "application/json");
    ASSERT_TRUE(created);
    ASSERT_EQ(created->status, 201) << created->body;
    const auto id = Json::parse(created->body).at("world_id").get<std::string>();
    const auto base = registry + "/" + id;
    const auto gate = hold_reservation(*server, id);
    int status = 0;
    std::jthread archiver([&] {
        auto other = client();
        const auto result = other.Delete(base, "{}", "application/json");
        status = result ? result->status : -1;
    });
    {
        ReservationGate::ReleaseOnExit release{*gate};
        ASSERT_TRUE(gate->wait_for_entry());
        cli.set_read_timeout(5);
        const auto active = cli.Get("/api/v1/sandbox/active/status");
        ASSERT_TRUE(active);
        EXPECT_EQ(active->status, 200);
        const auto listing = cli.Get(registry);
        ASSERT_TRUE(listing);
        EXPECT_EQ(Json::parse(listing->body).at("worlds").size(), 2U);
        const auto duplicate = cli.Delete(base, "{}", "application/json");
        ASSERT_TRUE(duplicate);
        EXPECT_EQ(duplicate->status, 409);
        EXPECT_EQ(Json::parse(duplicate->body).at("code"), "WORLD_BUSY");
        const auto step = cli.Post(base + "/step", "{}", "application/json");
        ASSERT_TRUE(step);
        EXPECT_EQ(step->status, 503);
    }
    archiver.join();
    ASSERT_EQ(status, 200);
    const auto restored = cli.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(restored);
    ASSERT_EQ(restored->status, 200);
    const auto reopened = cli.Get(base + "/status");
    ASSERT_TRUE(reopened);
    EXPECT_EQ(Json::parse(reopened->body).at("revision"), 0);
    server->stop();
    worker.join();
    server.reset();
    EXPECT_TRUE(std::filesystem::remove(dir / ("basalt-world-" + id + ".bcp")));
    EXPECT_TRUE(std::filesystem::remove(dir / ("basalt-world-" + id + ".bcp.lock")));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST_F(HttpServerTest, DurableWorldSurvivesServerRestartWithTradeAndReservations) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-world-registry-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    ASSERT_TRUE(server->enable_durable_worlds(dir));
    {
        basalt::common::AppConfig competing_config;
        basalt::server::HttpServer competing(competing_config, platform.get(), sandbox.get());
        const auto blocked = competing.enable_durable_worlds(dir);
        ASSERT_FALSE(blocked); EXPECT_EQ(blocked.error().code, "WORLD_REGISTRY_LOCKED");
    }
    auto cli = client();
    const auto initial = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(initial); ASSERT_EQ(initial->status, 200);
    const auto instance = Json::parse(initial->body).at("instance_id").get<std::string>();
    const auto id = "d-" + instance + "-experiment";
    basalt::economy::GenesisConfig genesis{1, id, 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    const auto body = Json{{"storage", "DURABLE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(genesis))}}.dump();
    const auto orphan_marker = dir / ("basalt-world-" + id + ".bcp.archived");
    { std::ofstream output(orphan_marker, std::ios::binary); output << "preserve orphan marker"; }
    const auto orphan_conflict = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
    ASSERT_TRUE(orphan_conflict); EXPECT_EQ(orphan_conflict->status, 409);
    { std::ifstream input(orphan_marker, std::ios::binary); std::string preserved((std::istreambuf_iterator<char>(input)), {}); EXPECT_EQ(preserved, "preserve orphan marker"); }
    ASSERT_TRUE(std::filesystem::remove(orphan_marker));
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::Rename);
        const auto failed = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(failed); EXPECT_EQ(failed->status, 503);
    }
    EXPECT_FALSE(basalt::server::HttpServerTestAccess::pending(*server, id));
    const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
    ASSERT_TRUE(created); ASSERT_EQ(created->status, 201) << created->body;
    EXPECT_TRUE(Json::parse(created->body).at("durable").get<bool>());
    const auto base = "/api/v1/sandbox/worlds/" + id;
    const auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":50,"quantity":4})", "application/json");
    const auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":50,"quantity":2})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200); ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    auto lease = basalt::server::HttpServerTestAccess::lease(*server, id);
    ASSERT_TRUE(lease);
    const auto busy = cli.Delete(base, "{}", "application/json");
    ASSERT_TRUE(busy); EXPECT_EQ(busy->status, 409);
    lease.reset();
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::Rename);
        const auto failed = cli.Delete(base, "{}", "application/json");
        ASSERT_TRUE(failed); EXPECT_EQ(failed->status, 503);
        const auto present = cli.Get(base); ASSERT_TRUE(present); EXPECT_EQ(present->status, 200);
    }
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
        const auto archive = cli.Delete(base, "{}", "application/json");
        ASSERT_TRUE(archive); EXPECT_EQ(archive->status, 503);
        EXPECT_EQ(Json::parse(archive->body).at("code"), "WORLD_ARCHIVE_UNCERTAIN");
    }
    const auto locked = cli.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(locked); EXPECT_EQ(locked->status, 409);
    EXPECT_EQ(Json::parse(locked->body).at("code"), "WORLD_REGISTRY_UNCERTAIN");
    const auto absent = cli.Get(base);
    ASSERT_TRUE(absent); EXPECT_EQ(absent->status, 404);
    server->stop(); worker.join(); server.reset();
    basalt::common::AppConfig config;
    server = std::make_unique<basalt::server::HttpServer>(config, platform.get(), sandbox.get());
    ASSERT_TRUE(server->enable_durable_worlds(dir));
    ASSERT_TRUE(server->bind_to_any_port()); port = server->port();
    worker = std::thread([this] { static_cast<void>(server->run_bound()); });
    server->wait_until_ready();
    auto reopened = client();
    const auto list = reopened.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(list); ASSERT_EQ(list->status, 200);
    ASSERT_EQ(Json::parse(list->body).at("worlds").size(), 1U);
    ASSERT_EQ(Json::parse(list->body).at("archived_worlds").size(), 1U);
    EXPECT_EQ(Json::parse(list->body).at("archived_worlds").at(0), id);
    const auto metadata = Json::parse(list->body).at("archived_world_metadata").at(0);
    EXPECT_EQ(metadata.at("world_id"), id); EXPECT_EQ(metadata.at("revision"), "2");
    const auto archive_instance = Json::parse(list->body).at("instance_id").get<std::string>();
    const auto download_path = base + "/archive/checkpoint.bcp?instance_id=" + archive_instance;
    const auto downloaded = reopened.Get(download_path);
    ASSERT_TRUE(downloaded); ASSERT_EQ(downloaded->status, 200);
    EXPECT_EQ(downloaded->get_header_value("X-Basalt-Archive-Checksum"), "verified");
    EXPECT_EQ(downloaded->get_header_value("X-Basalt-World-Revision"), "2");
    EXPECT_EQ(downloaded->get_header_value("X-Basalt-Archive-SHA256"), metadata.at("checkpoint_sha256").get<std::string>());
    EXPECT_EQ(downloaded->get_header_value("X-Basalt-Archive-SHA256"), basalt::persistence::HistoryStore::sha256(downloaded->body));
    { std::ifstream input(dir / ("basalt-world-" + id + ".bcp"), std::ios::binary); std::string bytes((std::istreambuf_iterator<char>(input)), {}); EXPECT_EQ(downloaded->body, bytes); }
    const auto stale_download = reopened.Get(base + "/archive/checkpoint.bcp?instance_id=" + std::string(32, '0'));
    ASSERT_TRUE(stale_download); EXPECT_EQ(stale_download->status, 409);
    const auto marker = dir / ("basalt-world-" + id + ".bcp.archived");
    std::string marker_bytes;
    { std::ifstream input(marker, std::ios::binary); marker_bytes.assign(std::istreambuf_iterator<char>(input), {}); }
    { std::ofstream output(marker, std::ios::binary | std::ios::trunc); output << "corrupt marker"; }
    const auto invalid_restore = reopened.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(invalid_restore); EXPECT_EQ(invalid_restore->status, 503);
    { std::ifstream input(marker, std::ios::binary); std::string preserved((std::istreambuf_iterator<char>(input)), {}); EXPECT_EQ(preserved, "corrupt marker"); }
    { std::ofstream output(marker, std::ios::binary | std::ios::trunc); output << marker_bytes; }
    const auto checkpoint = dir / ("basalt-world-" + id + ".bcp");
    const auto backup = dir / "original.bcp", alternate = dir / "alternate.bcp";
    ASSERT_TRUE(std::filesystem::copy_file(checkpoint, backup));
    auto other_genesis = genesis; other_genesis.seed = 8;
    {
        auto other = basalt::economy::DurableWorld::create_new(alternate, other_genesis);
        ASSERT_TRUE(other);
        ASSERT_TRUE(other.value()->submit(2, 1, basalt::Side::Sell, 50, 4));
        ASSERT_TRUE(other.value()->submit(1, 2, basalt::Side::Buy, 50, 2));
    }
    ASSERT_TRUE(std::filesystem::copy_file(alternate, checkpoint, std::filesystem::copy_options::overwrite_existing));
    const auto substituted_download = reopened.Get(download_path);
    ASSERT_TRUE(substituted_download); EXPECT_EQ(substituted_download->status, 503);
    const auto substituted = reopened.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(substituted); EXPECT_EQ(substituted->status, 503);
    EXPECT_NE(substituted->body.find("differs from the saved archive checksum"), std::string::npos);
    ASSERT_TRUE(std::filesystem::copy_file(backup, checkpoint, std::filesystem::copy_options::overwrite_existing));
    const auto restore = reopened.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(restore); ASSERT_EQ(restore->status, 200) << restore->body;
    EXPECT_TRUE(Json::parse(restore->body).at("restored").get<bool>());
    const auto snapshot = reopened.Get(base);
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200) << snapshot->body;
    const auto state = Json::parse(snapshot->body);
    EXPECT_EQ(state.at("revision"), 2); EXPECT_EQ(state.at("accounts").at(0).at("cash"), 900);
    EXPECT_EQ(state.at("accounts").at(1).at("cash"), 100);
    EXPECT_EQ(state.at("accounts").at(1).at("reserved_assets"), 2);
    const auto successful_archive = reopened.Delete(base, "{}", "application/json");
    ASSERT_TRUE(successful_archive); ASSERT_EQ(successful_archive->status, 200);
    EXPECT_TRUE(Json::parse(successful_archive->body).at("archived").get<bool>());
    const auto successful_restore = reopened.Post(base + "/restore", "{}", "application/json");
    ASSERT_TRUE(successful_restore); EXPECT_EQ(successful_restore->status, 200);
    server->stop(); worker.join(); server.reset();
    EXPECT_TRUE(std::filesystem::remove(dir / ("basalt-world-" + id + ".bcp")));
    EXPECT_TRUE(std::filesystem::remove(dir / ("basalt-world-" + id + ".bcp.lock")));
    EXPECT_TRUE(std::filesystem::remove(backup));
    EXPECT_TRUE(std::filesystem::remove(alternate));
    EXPECT_TRUE(std::filesystem::remove(dir / "alternate.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST_F(HttpServerTest, DurableWorldDiscoveryFailsClosedOnCorruptCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-world-corrupt-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / ("basalt-world-d-" + std::string(32, 'a') + "-test.bcp");
    { std::ofstream output(path, std::ios::binary); output << "preserve corrupt bytes"; }
    const auto result = server->enable_durable_worlds(dir);
    ASSERT_FALSE(result);
    std::ifstream input(path, std::ios::binary);
    std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    EXPECT_EQ(contents, "preserve corrupt bytes");
    input.close();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(path.string() + ".lock"));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST_F(HttpServerTest, DurableWorldDiscoveryRejectsCorruptArchiveMarker) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-world-marker-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto id = "d-" + std::string(32, 'a') + "-test";
    const auto path = dir / ("basalt-world-" + id + ".bcp");
    basalt::economy::GenesisConfig genesis{1, id, 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    { auto world = basalt::economy::DurableWorld::create_new(path, genesis); ASSERT_TRUE(world); }
    auto marker = path; marker += ".archived";
    { std::ofstream output(marker, std::ios::binary); output << "corrupt marker"; }
    const auto result = server->enable_durable_worlds(dir);
    ASSERT_FALSE(result); EXPECT_EQ(result.error().code, "WORLD_ARCHIVE_INVALID");
    std::ifstream input(marker, std::ios::binary);
    std::string contents((std::istreambuf_iterator<char>(input)), {});
    EXPECT_EQ(contents, "corrupt marker"); input.close();
    EXPECT_TRUE(std::filesystem::remove(marker));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(path.string() + ".lock"));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST_F(HttpServerTest, LegacyArchiveMarkerRemainsRestorableAndIsIdentified) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-world-legacy-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto id = "d-" + std::string(32, 'b') + "-legacy";
    const auto path = dir / ("basalt-world-" + id + ".bcp");
    basalt::economy::GenesisConfig genesis{1, id, 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    { auto world = basalt::economy::DurableWorld::create_new(path, genesis); ASSERT_TRUE(world); }
    auto marker = path; marker += ".archived";
    ASSERT_TRUE(basalt::persistence::CheckpointStore(marker).save({0, "basalt-world-archive-v1", id}));
    ASSERT_TRUE(server->enable_durable_worlds(dir));
    auto cli = client();
    const auto list = cli.Get("/api/v1/sandbox/worlds");
    ASSERT_TRUE(list); ASSERT_EQ(list->status, 200);
    EXPECT_EQ(Json::parse(list->body).at("legacy_archived_worlds").at(0), id);
    EXPECT_TRUE(Json::parse(list->body).at("archived_world_metadata").at(0).at("checkpoint_sha256").is_null());
    const auto download = cli.Get("/api/v1/sandbox/worlds/" + id + "/archive/checkpoint.bcp");
    ASSERT_TRUE(download); ASSERT_EQ(download->status, 200);
    EXPECT_EQ(download->get_header_value("X-Basalt-Archive-Checksum"), "legacy-unavailable");
    const auto restored = cli.Post("/api/v1/sandbox/worlds/" + id + "/restore", "{}", "application/json");
    ASSERT_TRUE(restored); ASSERT_EQ(restored->status, 200);
    server->stop(); worker.join(); server.reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(path.string() + ".lock"));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST_F(HttpServerTest, RestoreReservesCapacityWithoutBlockingOtherWorlds) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-world-restore-busy-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    auto cli = client();
    const auto listing = cli.Get("/api/v1/sandbox/worlds"); ASSERT_TRUE(listing);
    const auto instance = Json::parse(listing->body).at("instance_id").get<std::string>();
    const auto id = "d-" + instance + "-restoring";
    basalt::economy::GenesisConfig genesis{1, id, 7, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto initial = basalt::economy::World::create(genesis); ASSERT_TRUE(initial);
    basalt::economy::WorldRuntime source(std::move(initial.value()));
    constexpr std::uint64_t matched_pairs = 2500;
    constexpr int replay_read_timeout_seconds = 120;
    for (std::uint64_t i = 0; i < matched_pairs; ++i) {
        ASSERT_TRUE(source.submit(i % 2 == 0 ? 2 : 1, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(source.submit(i % 2 == 0 ? 1 : 2, 2 * i + 2, basalt::Side::Buy, 50, 1));
    }
    const auto path = dir / ("basalt-world-" + id + ".bcp");
    ASSERT_TRUE(basalt::economy::save_checkpoint(source, path));
    std::string bytes;
    { std::ifstream input(path, std::ios::binary); bytes.assign(std::istreambuf_iterator<char>(input), {}); }
    auto marker = path; marker += ".archived";
    ASSERT_TRUE(basalt::persistence::CheckpointStore(marker).save({source.status().revision, "basalt-world-archive-v2", id + "\n" + basalt::persistence::HistoryStore::sha256(bytes)}));
    ASSERT_TRUE(server->enable_durable_worlds(dir));
    for (int i = 0; i < 7; ++i) {
        auto fill = genesis; fill.world_id = "v-" + instance + "-restore-fill" + std::to_string(i);
        const auto body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(fill))}}.dump();
        const auto created = cli.Post("/api/v1/sandbox/worlds", body, "application/json");
        ASSERT_TRUE(created); ASSERT_EQ(created->status, 201);
    }
    std::atomic_bool export_finished{false}; std::atomic_int export_status{0}; std::atomic_size_t exported_size{0};
    std::jthread exporter([&] {
        auto other = client();
        other.set_read_timeout(replay_read_timeout_seconds);
        const auto response = other.Get("/api/v1/sandbox/worlds/" + id + "/archive/checkpoint.bcp");
        export_status.store(response ? response->status : -1);
        if (response) exported_size.store(response->body.size());
        export_finished.store(true);
    });
    const auto export_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!basalt::server::HttpServerTestAccess::exporting(*server, id) && !export_finished.load() && std::chrono::steady_clock::now() < export_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ASSERT_TRUE(basalt::server::HttpServerTestAccess::exporting(*server, id));
    const auto blocked_restore = cli.Post("/api/v1/sandbox/worlds/" + id + "/restore", "{}", "application/json");
    ASSERT_TRUE(blocked_restore); EXPECT_EQ(blocked_restore->status, 409);
    const auto during_export = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(during_export); EXPECT_EQ(during_export->status, 200);
    EXPECT_FALSE(export_finished.load());
    exporter.join(); EXPECT_EQ(export_status.load(), 200); EXPECT_EQ(exported_size.load(), bytes.size());
    std::atomic_bool finished{false}; std::atomic_int result_status{0};
    std::jthread restorer([&] {
        auto other = client();
        other.set_read_timeout(replay_read_timeout_seconds);
        const auto response = other.Post("/api/v1/sandbox/worlds/" + id + "/restore", "{}", "application/json");
        result_status.store(response ? response->status : -1); finished.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!basalt::server::HttpServerTestAccess::pending(*server, id) && !finished.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ASSERT_TRUE(basalt::server::HttpServerTestAccess::pending(*server, id));
    const auto duplicate = cli.Post("/api/v1/sandbox/worlds/" + id + "/restore", "{}", "application/json");
    ASSERT_TRUE(duplicate); EXPECT_EQ(duplicate->status, 409);
    const auto download = cli.Get("/api/v1/sandbox/worlds/" + id + "/archive/checkpoint.bcp");
    ASSERT_TRUE(download); EXPECT_EQ(download->status, 409);
    auto extra = genesis; extra.world_id = "v-" + instance + "-restore-overflow";
    const auto extra_body = Json{{"storage", "VOLATILE"}, {"genesis", Json::parse(basalt::economy::serialize_genesis_json(extra))}}.dump();
    const auto overflow = cli.Post("/api/v1/sandbox/worlds", extra_body, "application/json");
    ASSERT_TRUE(overflow); EXPECT_EQ(overflow->status, 409);
    const auto status = cli.Get("/api/v1/sandbox/active/status"); ASSERT_TRUE(status); EXPECT_EQ(status->status, 200);
    EXPECT_FALSE(finished.load());
    restorer.join(); EXPECT_EQ(result_status.load(), 200);
    server->stop(); worker.join(); server.reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(path.string() + ".lock"));
    EXPECT_TRUE(std::filesystem::remove(dir / "basalt-world-registry.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

class LargeRegistryIdHttpTest : public MultiAssetSandboxHttpTest {
protected:
    [[nodiscard]] bool scenario_event() const override { return true; }
    [[nodiscard]] bool large_registry_ids() const override { return true; }
};

TEST_F(LargeRegistryIdHttpTest, SnapshotPreservesCompanyIndexAndEventIdentifiers) {
    auto cli = client();
    const auto response = cli.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    const std::string id = "18446744073709551615";
    EXPECT_EQ(body.at("companies").at(1).at("company_id"), id);
    EXPECT_EQ(body.at("indices").at(0).at("index_id"), id);
    EXPECT_EQ(body.at("indices").at(0).at("company_ids").at(0), 1);
    EXPECT_EQ(body.at("indices").at(0).at("company_ids").at(1), id);
    EXPECT_EQ(body.at("events").at(0).at("event_id"), id);
    EXPECT_EQ(body.at("events").at(0).at("start_step"), id);
    EXPECT_EQ(body.at("events").at(0).at("duration_steps"), id);
    EXPECT_EQ(body.at("events").at(0).at("status"), "SCHEDULED");
    const auto company = cli.Get("/api/v1/sandbox/worlds/test-world/companies/" + id);
    ASSERT_TRUE(company); ASSERT_EQ(company->status, 200);
    EXPECT_EQ(Json::parse(company->body).at("company_id"), id);
}

TEST_F(MultiAssetSandboxHttpTest, IndexHistoryUsesFinalizedTradesAndWorldScope) {
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 60, 1));
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 60, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 3, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 4, basalt::Side::Buy, 40, 1));
    auto cli = client();
    const auto path = "/api/v1/sandbox/worlds/test-world/indices/1/history";
    auto current = cli.Get(path); ASSERT_TRUE(current); ASSERT_EQ(current->status, 200);
    EXPECT_TRUE(Json::parse(current->body).at("points").empty());
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(sandbox->step());
    const auto response = cli.Get(path); ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    ASSERT_EQ(body.at("points").size(), 1U);
    EXPECT_EQ(body.at("index_id"), "1"); EXPECT_EQ(body.at("points").at(0).at("value"), "9333");
    EXPECT_EQ(body.at("points").at(0).at("start_ns"), "0"); EXPECT_FALSE(body.at("source_history_truncated").get<bool>());
    const auto sector = cli.Get("/api/v1/sandbox/worlds/test-world/sectors/history?sector=Materials"); ASSERT_TRUE(sector); ASSERT_EQ(sector->status, 200);
    const auto sector_body = Json::parse(sector->body);
    EXPECT_EQ(sector_body.at("sector"), "Materials"); EXPECT_EQ(sector_body.at("currency"), "BSC");
    ASSERT_EQ(sector_body.at("points").size(), 1U);
    EXPECT_EQ(sector_body.at("points").at(0).at("market_cap_minor"), "600");
    const auto absent_sector = cli.Get("/api/v1/sandbox/worlds/test-world/sectors/history?sector=Other"); ASSERT_TRUE(absent_sector); EXPECT_EQ(absent_sector->status, 404);
    const auto duplicate_sector = cli.Get("/api/v1/sandbox/worlds/test-world/sectors/history?sector=Materials&sector=Technology"); ASSERT_TRUE(duplicate_sector); EXPECT_EQ(duplicate_sector->status, 400);
    const auto missing = cli.Get("/api/v1/sandbox/worlds/test-world/indices/99/history"); ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
}

TEST_F(MultiAssetSandboxHttpTest, CompanyInspectionUsesActualInstrumentExecutions) {
    auto cli = client();
    const auto catalog = cli.Get("/api/v1/sandbox/worlds/test-world/catalog");
    ASSERT_TRUE(catalog); ASSERT_EQ(catalog->status, 200);
    const auto catalog_body = Json::parse(catalog->body);
    const auto active_catalog = cli.Get("/api/v1/sandbox/active/catalog");
    ASSERT_TRUE(active_catalog); ASSERT_EQ(active_catalog->status, 200);
    EXPECT_EQ(Json::parse(active_catalog->body), catalog_body);
    EXPECT_FALSE(catalog_body.contains("accounts"));
    ASSERT_EQ(catalog_body.at("instruments").size(), 2U);
    EXPECT_EQ(catalog_body.at("instruments").at(1).at("instrument_id"), "2");
    EXPECT_EQ(catalog_body.at("instruments").at(1).at("symbol"), "COPPER");
    ASSERT_EQ(catalog_body.at("companies").size(), 2U);
    EXPECT_EQ(catalog_body.at("companies").at(1).at("company_id"), "2");
    const std::string path = "/api/v1/sandbox/worlds/test-world/companies/2";
    const auto initial = cli.Get(path);
    ASSERT_TRUE(initial); ASSERT_EQ(initial->status, 200);
    const auto empty = Json::parse(initial->body);
    EXPECT_EQ(empty.at("price_freshness"), "NO_TRADE");
    EXPECT_TRUE(empty.at("market_cap_minor").is_null());
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 3, basalt::Side::Sell, 42, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 4, basalt::Side::Buy, 42, 1));
    const auto observed = cli.Get(path);
    ASSERT_TRUE(observed); ASSERT_EQ(observed->status, 200);
    EXPECT_EQ(observed->get_header_value("Cache-Control"), "no-store");
    const auto body = Json::parse(observed->body);
    EXPECT_EQ(body.at("revision"), "4");
    EXPECT_EQ(body.at("instrument_id"), "2");
    EXPECT_EQ(body.at("last_trade_price_minor"), "42");
    EXPECT_EQ(body.at("previous_trade_price_minor"), "40");
    EXPECT_EQ(body.at("last_trade_change_minor"), "2");
    EXPECT_EQ(body.at("market_cap_minor"), "840");
    EXPECT_EQ(body.at("price_freshness"), "FRESH");
    const auto missing = cli.Get("/api/v1/sandbox/worlds/test-world/companies/99");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
    const auto foreign = cli.Get("/api/v1/sandbox/worlds/other/companies/2");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 404);
    const auto foreign_catalog = cli.Get("/api/v1/sandbox/worlds/other/catalog");
    ASSERT_TRUE(foreign_catalog); EXPECT_EQ(foreign_catalog->status, 404);
}

TEST_F(MultiAssetSandboxHttpTest, ParticipantDirectoryPagesStableAccountIdentities) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world/participants";
    const auto first = cli.Get(path + "?limit=1");
    ASSERT_TRUE(first); ASSERT_EQ(first->status, 200);
    EXPECT_EQ(first->get_header_value("Cache-Control"), "no-store");
    const auto page = Json::parse(first->body);
    ASSERT_EQ(page.at("participants").size(), 1U);
    EXPECT_EQ(page.at("participants").at(0).at("participant_id"), "1");
    EXPECT_TRUE(page.at("participants").at(0).at("strategy").is_null());
    EXPECT_EQ(page.at("next_after"), "1");
    const auto second = cli.Get(path + "?after=1&limit=1");
    ASSERT_TRUE(second); ASSERT_EQ(second->status, 200);
    const auto next = Json::parse(second->body);
    ASSERT_EQ(next.at("participants").size(), 1U);
    EXPECT_EQ(next.at("participants").at(0).at("participant_id"), "2");
    EXPECT_TRUE(next.at("next_after").is_null());
    const auto empty = cli.Get(path + "?after=18446744073709551615");
    ASSERT_TRUE(empty); EXPECT_TRUE(Json::parse(empty->body).at("participants").empty());
    for (const auto& query : {"?limit=0", "?limit=101", "?after=-1", "?after=1&after=2"}) {
        const auto invalid = cli.Get(path + query);
        ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    }
    const auto foreign = cli.Get("/api/v1/sandbox/worlds/other/participants");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 404);
}

TEST_F(MultiAssetSandboxHttpTest, ParticipantAccountReportsOwnSettledAndReservedResources) {
    auto cli = client();
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 3));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 3, basalt::Side::Buy, 38, 1));
    const auto seller = cli.Get("/api/v1/sandbox/worlds/test-world/participants/2/account");
    ASSERT_TRUE(seller); ASSERT_EQ(seller->status, 200);
    EXPECT_EQ(seller->get_header_value("Cache-Control"), "no-store");
    const auto body = Json::parse(seller->body);
    EXPECT_EQ(body.at("revision"), "3");
    EXPECT_EQ(body.at("participant_id"), "2");
    EXPECT_EQ(body.at("cash_minor"), "80");
    EXPECT_EQ(body.at("available_cash_minor"), "80");
    ASSERT_EQ(body.at("positions").size(), 2U);
    EXPECT_EQ(body.at("positions").at(1).at("instrument_id"), "2");
    EXPECT_EQ(body.at("positions").at(1).at("quantity"), "13");
    EXPECT_EQ(body.at("positions").at(1).at("reserved"), "1");
    EXPECT_EQ(body.at("positions").at(1).at("available"), "12");
    EXPECT_FALSE(body.contains("accounts"));
    ASSERT_EQ(body.at("working_orders").size(), 1U);
    EXPECT_EQ(body.at("working_orders").at(0).at("order_id"), "1");
    EXPECT_EQ(body.at("working_orders").at(0).at("remaining_quantity"), "1");
    EXPECT_EQ(body.at("working_orders").at(0).at("reserved_assets"), "1");
    const auto buyer = cli.Get("/api/v1/sandbox/worlds/test-world/participants/1/account");
    ASSERT_TRUE(buyer); ASSERT_EQ(buyer->status, 200);
    const auto buyer_body = Json::parse(buyer->body);
    EXPECT_EQ(buyer_body.at("cash_minor"), "920");
    EXPECT_EQ(buyer_body.at("reserved_cash_minor"), "38");
    EXPECT_EQ(buyer_body.at("available_cash_minor"), "882");
    EXPECT_EQ(buyer_body.at("positions").at(1).at("quantity"), "7");
    ASSERT_EQ(buyer_body.at("working_orders").size(), 1U);
    EXPECT_EQ(buyer_body.at("working_orders").at(0).at("order_id"), "3");
    EXPECT_EQ(buyer_body.at("working_orders").at(0).at("reserved_cash_minor"), "38");
    ASSERT_TRUE(sandbox->cancel(1, 3));
    const auto after_cancel = cli.Get("/api/v1/sandbox/worlds/test-world/participants/1/account");
    ASSERT_TRUE(after_cancel); ASSERT_EQ(after_cancel->status, 200);
    const auto released = Json::parse(after_cancel->body);
    EXPECT_TRUE(released.at("working_orders").empty());
    EXPECT_EQ(released.at("reserved_cash_minor"), "0");
    EXPECT_EQ(released.at("available_cash_minor"), "920");
    const auto missing = cli.Get("/api/v1/sandbox/worlds/test-world/participants/99/account");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
    const auto foreign = cli.Get("/api/v1/sandbox/worlds/other/participants/2/account");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 404);
    const auto invalid = cli.Get("/api/v1/sandbox/worlds/test-world/participants/0/account");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
}

TEST_F(MultiAssetSandboxHttpTest, PublicMarketViewUsesCommittedTradesWithoutPrivateOwnership) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world/markets/2/public";
    const auto empty = cli.Get(base);
    ASSERT_TRUE(empty); ASSERT_EQ(empty->status, 200);
    const auto initial = Json::parse(empty->body);
    EXPECT_TRUE(initial.at("bids").empty());
    EXPECT_TRUE(initial.at("asks").empty());
    EXPECT_TRUE(initial.at("executions").empty());
    EXPECT_TRUE(initial.at("last_trade_price_minor").is_null());
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 3));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 2));
    const auto response = cli.Get(base);
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    EXPECT_EQ(response->get_header_value("Cache-Control"), "no-store");
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("environment"), "SANDBOX");
    EXPECT_EQ(body.at("world_id"), "test-world");
    EXPECT_EQ(body.at("instrument_id"), "2");
    EXPECT_EQ(body.at("revision"), "2");
    EXPECT_EQ(body.at("symbol"), "COPPER");
    EXPECT_EQ(body.at("tick_size_minor"), "2");
    EXPECT_EQ(body.at("last_trade_price_minor"), "40");
    ASSERT_EQ(body.at("asks").size(), 1U);
    EXPECT_EQ(body.at("asks").at(0).at("price_minor"), "40");
    EXPECT_EQ(body.at("asks").at(0).at("quantity"), "1");
    ASSERT_EQ(body.at("executions").size(), 1U);
    const auto& execution = body.at("executions").at(0);
    EXPECT_EQ(execution.at("price_minor"), "40");
    EXPECT_EQ(execution.at("quantity"), "2");
    EXPECT_FALSE(execution.contains("buyer_account_id"));
    EXPECT_FALSE(execution.contains("seller_account_id"));
    EXPECT_FALSE(execution.contains("buy_order_id"));
    EXPECT_FALSE(execution.contains("sell_order_id"));
    EXPECT_FALSE(body.contains("accounts"));
    EXPECT_FALSE(body.contains("working_orders"));
    ASSERT_EQ(body.at("candles").size(), 1U);
    EXPECT_EQ(body.at("candles").at(0).at("volume"), "2");
    EXPECT_FALSE(body.at("candles").at(0).at("finalized").get<bool>());
    const auto primary = cli.Get("/api/v1/sandbox/worlds/test-world/markets/1/public");
    ASSERT_TRUE(primary); EXPECT_TRUE(Json::parse(primary->body).at("executions").empty());
    const auto missing = cli.Get("/api/v1/sandbox/worlds/test-world/markets/99/public");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
    const auto foreign = cli.Get("/api/v1/sandbox/worlds/other/markets/2/public");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 404);
    const auto invalid = cli.Get("/api/v1/sandbox/worlds/test-world/markets/0/public");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
}

TEST_F(MultiAssetSandboxHttpTest, PublicMarketAggregatesCommittedCandlesAtRequestedInterval) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world/markets/2/public";
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(sandbox->step());
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 3, basalt::Side::Sell, 42, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 4, basalt::Side::Buy, 42, 1));
    const auto response = cli.Get(path + "?interval=5m");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("candle_interval_ns"), "300000000000");
    ASSERT_EQ(body.at("candles").size(), 1U);
    const auto& candle = body.at("candles").at(0);
    EXPECT_EQ(candle.at("open_minor"), "40"); EXPECT_EQ(candle.at("close_minor"), "42");
    EXPECT_EQ(candle.at("high_minor"), "42"); EXPECT_EQ(candle.at("low_minor"), "40");
    EXPECT_EQ(candle.at("volume"), "2"); EXPECT_EQ(candle.at("trade_count"), "2");
    EXPECT_FALSE(candle.at("finalized").get<bool>());
    EXPECT_FALSE(candle.at("partial_history").get<bool>());
    for (int i = 0; i < 240; ++i) ASSERT_TRUE(sandbox->step());
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 5, basalt::Side::Sell, 44, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 6, basalt::Side::Buy, 44, 1));
    const auto later = cli.Get(path + "?interval=5m");
    ASSERT_TRUE(later); ASSERT_EQ(later->status, 200);
    const auto later_body = Json::parse(later->body);
    ASSERT_EQ(later_body.at("candles").size(), 2U);
    EXPECT_TRUE(later_body.at("candles").at(0).at("finalized").get<bool>());
    EXPECT_FALSE(later_body.at("candles").at(1).at("finalized").get<bool>());
    EXPECT_EQ(later_body.at("candles").at(1).at("start_ns"), "300000000000");
    for (const auto* query : {"?interval=2m", "?interval=", "?interval=1m&interval=5m"}) {
        const auto invalid = cli.Get(path + query);
        ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    }
}

TEST_F(MultiAssetSandboxHttpTest, PublicMarketStatisticsUseVisibleDepthAndLifetimeExecutions) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world/markets/2/public";
    auto empty = cli.Get(path);
    ASSERT_TRUE(empty); ASSERT_EQ(empty->status, 200);
    auto statistics = Json::parse(empty->body).at("statistics");
    EXPECT_TRUE(statistics.at("spread_minor").is_null());
    EXPECT_EQ(statistics.at("visible_bid_quantity"), "0");
    EXPECT_EQ(statistics.at("execution_count"), "0");
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 3));
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 2, basalt::Side::Sell, 42, 2));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 3, basalt::Side::Buy, 36, 4));
    auto quoted = cli.Get(path);
    ASSERT_TRUE(quoted); ASSERT_EQ(quoted->status, 200);
    statistics = Json::parse(quoted->body).at("statistics");
    EXPECT_EQ(statistics.at("best_bid_minor"), "36");
    EXPECT_EQ(statistics.at("best_ask_minor"), "40");
    EXPECT_EQ(statistics.at("spread_minor"), "4");
    EXPECT_EQ(statistics.at("visible_bid_quantity"), "4");
    EXPECT_EQ(statistics.at("visible_ask_quantity"), "5");
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 4, basalt::Side::Buy, 40, 2));
    auto traded = cli.Get(path);
    ASSERT_TRUE(traded); ASSERT_EQ(traded->status, 200);
    statistics = Json::parse(traded->body).at("statistics");
    EXPECT_EQ(statistics.at("visible_ask_quantity"), "3");
    EXPECT_EQ(statistics.at("execution_count"), "1");
    EXPECT_EQ(statistics.at("executed_quantity"), "2");
    EXPECT_EQ(statistics.at("executed_notional_minor"), "80");
    EXPECT_EQ(statistics.at("buyer_fees_minor"), "0");
    auto primary = cli.Get("/api/v1/sandbox/worlds/test-world/markets/1/public");
    ASSERT_TRUE(primary); ASSERT_EQ(primary->status, 200);
    EXPECT_EQ(Json::parse(primary->body).at("statistics").at("execution_count"), "0");
}

TEST_F(MultiAssetSandboxHttpTest, ExecutionHistoryPaginatesCommittedTradesByInstrument) {
    auto cli = client();
    ASSERT_TRUE(sandbox->submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 3));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(sandbox->submit_instrument(1, 2, 3, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(sandbox->submit_instrument(1, 1, 4, basalt::Side::Buy, 50, 1));
    ASSERT_TRUE(sandbox->submit_instrument(2, 1, 5, basalt::Side::Buy, 40, 1));
    const std::string path = "/api/v1/sandbox/worlds/test-world/markets/2/executions";
    const auto first = cli.Get(path + "?limit=1");
    ASSERT_TRUE(first); ASSERT_EQ(first->status, 200);
    EXPECT_EQ(first->get_header_value("Cache-Control"), "no-store");
    const auto page = Json::parse(first->body);
    EXPECT_EQ(page.at("revision"), "5"); EXPECT_EQ(page.at("instrument_id"), "2");
    ASSERT_EQ(page.at("executions").size(), 1U);
    EXPECT_EQ(page.at("executions").at(0).at("trade_id"), "1");
    EXPECT_FALSE(page.at("executions").at(0).contains("buyer_account_id"));
    EXPECT_EQ(page.at("next_after"), "1");
    const auto second = cli.Get(path + "?after=1&limit=1");
    ASSERT_TRUE(second); ASSERT_EQ(second->status, 200);
    const auto next = Json::parse(second->body);
    ASSERT_EQ(next.at("executions").size(), 1U);
    EXPECT_EQ(next.at("executions").at(0).at("trade_id"), "3");
    EXPECT_TRUE(next.at("next_after").is_null());
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    EXPECT_TRUE(Json::parse(snapshot->body).at("reverse_execution_history_supported").get<bool>());
    const auto newest = cli.Get(path + "?order=desc&limit=1");
    ASSERT_TRUE(newest); ASSERT_EQ(newest->status, 200);
    const auto reverse = Json::parse(newest->body);
    ASSERT_EQ(reverse.at("executions").size(), 1U);
    EXPECT_EQ(reverse.at("executions").at(0).at("trade_id"), "3");
    EXPECT_EQ(reverse.at("next_before"), "3");
    const auto older = cli.Get(path + "?order=desc&before=3&limit=1");
    ASSERT_TRUE(older); ASSERT_EQ(older->status, 200);
    const auto old_page = Json::parse(older->body);
    ASSERT_EQ(old_page.at("executions").size(), 1U);
    EXPECT_EQ(old_page.at("executions").at(0).at("trade_id"), "1");
    EXPECT_TRUE(old_page.at("next_before").is_null());
    for (const auto* query : {"?limit=0", "?limit=101", "?after=-1", "?after=1&after=2", "?order=desc&after=1", "?before=3", "?order=desc&before=-1", "?order=random"}) {
        const auto invalid = cli.Get(path + query);
        ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    }
    const auto missing = cli.Get("/api/v1/sandbox/worlds/test-world/markets/99/executions");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
}

TEST_F(MultiAssetSandboxHttpTest, BreadthReflectsTwoRealSecondaryMarketExecutions) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    for (const auto* body : {
        R"({"participant_id":2,"id":1,"instrument_id":2,"side":"SELL","type":"LIMIT","price":40,"quantity":1})",
        R"({"participant_id":1,"id":2,"instrument_id":2,"side":"BUY","type":"LIMIT","price":40,"quantity":1})",
        R"({"participant_id":2,"id":3,"instrument_id":2,"side":"SELL","type":"LIMIT","price":42,"quantity":1})",
        R"({"participant_id":1,"id":4,"instrument_id":2,"side":"BUY","type":"LIMIT","price":42,"quantity":1})"}) {
        const auto response = cli.Post(base + "/orders", body, "application/json");
        ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    }
    const auto response = cli.Get(base);
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto breadth = Json::parse(response->body).at("market_breadth");
    EXPECT_EQ(breadth.at("rising"), 1);
    EXPECT_EQ(breadth.at("falling"), 0);
    EXPECT_EQ(breadth.at("unavailable"), 1);
    EXPECT_EQ(breadth.at("stale"), 0);
    const auto company = Json::parse(response->body).at("companies").at(1);
    EXPECT_EQ(company.at("previous_trade_price"), 40);
    EXPECT_EQ(company.at("last_trade_price"), 42);
    EXPECT_EQ(company.at("last_trade_change_minor"), 2);
}

TEST_F(MultiAssetSandboxHttpTest, ScopedOrdersExposeIndependentBooksAndHoldings) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world";
    auto before = cli.Get(base);
    ASSERT_TRUE(before); ASSERT_EQ(before->status, 200);
    EXPECT_EQ(Json::parse(before->body).at("companies").at(1).at("market_cap_status"), "NO_TRADE");
    EXPECT_EQ(Json::parse(before->body).at("market_breadth").at("unavailable"), 2);
    EXPECT_EQ(Json::parse(before->body).at("market_breadth").at("method"), "LAST_TWO_EXECUTIONS");
    EXPECT_EQ(Json::parse(before->body).at("indices").at(0).at("status"), "MISSING_PRICES");
    EXPECT_EQ(Json::parse(before->body).at("sectors").at(1).at("market_cap_status"), "MISSING_PRICES");
    auto sell = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"instrument_id":2,"side":"SELL","type":"LIMIT","price":40,"quantity":4})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    auto buy = cli.Post(base + "/orders", R"({"participant_id":1,"id":2,"instrument_id":2,"side":"BUY","type":"LIMIT","price":42,"quantity":2})", "application/json");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(Json::parse(buy->body).at("instrument_id"), 2);
    auto state = cli.Get(base);
    ASSERT_TRUE(state); ASSERT_EQ(state->status, 200);
    const auto body = Json::parse(state->body);
    EXPECT_TRUE(body.at("trades").empty());
    ASSERT_EQ(body.at("additional_markets").size(), 1U);
    const auto& market = body.at("additional_markets").at(0);
    EXPECT_EQ(market.at("asset_symbol"), "COPPER");
    EXPECT_EQ(market.at("trades").at(0).at("price"), 40);
    const auto early_csv = cli.Get(base + "/markets/2/history.csv");
    ASSERT_TRUE(early_csv); EXPECT_EQ(early_csv->status, 422);
    EXPECT_EQ(market.at("bars").at(0).at("trade_count"), 1);
    EXPECT_FALSE(market.at("bars").at(0).at("finalized").get<bool>());
    auto integrity = cli.Get(base + "/integrity");
    ASSERT_TRUE(integrity); ASSERT_EQ(integrity->status, 200);
    const auto report = Json::parse(integrity->body);
    EXPECT_EQ(report.at("revision"), body.at("revision"));
    EXPECT_TRUE(report.at("ledger_ok").get<bool>());
    EXPECT_TRUE(report.at("exchange_ok").get<bool>());
    EXPECT_EQ(body.at("book_depth_limit"), 20);
    EXPECT_EQ(body.at("max_order_price"), basalt::MAX_ORDER_PRICE);
    EXPECT_EQ(body.at("max_order_quantity"), basalt::MAX_ORDER_QUANTITY);
    EXPECT_EQ(body.at("companies").at(1).at("market_cap_minor"), "800");
    EXPECT_EQ(body.at("market_breadth").at("unavailable"), 2);
    EXPECT_EQ(body.at("companies").at(1).at("fundamental_reference"), 50);
    EXPECT_EQ(body.at("companies").at(1).at("price_freshness"), "FRESH");
    EXPECT_EQ(body.at("companies").at(1).at("price_age_ns"), "0");
    EXPECT_TRUE(body.at("accounts").at(0).at("stale_instruments").empty());
    EXPECT_EQ(body.at("sectors").at(1).at("market_cap_minor"), "800");
    EXPECT_EQ(body.at("indices").at(0).at("priced_companies"), 1);
    EXPECT_EQ(body.at("indices").at(0).at("status"), "MISSING_PRICES");
    EXPECT_EQ(market.at("working_orders").at(0).at("remaining_quantity"), 2);
    EXPECT_EQ(body.at("accounts").at(0).at("additional_assets").at(0).at("assets"), 7);
    EXPECT_EQ(body.at("accounts").at(0).at("valuation_status"), "COMPLETE");
    EXPECT_EQ(body.at("accounts").at(0).at("total_value_minor"), "1200");
    EXPECT_EQ(body.at("accounts").at(0).at("largest_position_instrument_id"), 2);
    EXPECT_EQ(body.at("accounts").at(0).at("largest_position_value_minor"), "280");
    EXPECT_EQ(body.at("accounts").at(1).at("valuation_status"), "UNPRICED");
    EXPECT_TRUE(body.at("accounts").at(1).at("largest_position_value_minor").is_null());
    EXPECT_TRUE(body.at("accounts").at(1).at("total_value_minor").is_null());
    auto lookup = cli.Get(base + "/orders/2?participant_id=1");
    ASSERT_TRUE(lookup); ASSERT_EQ(lookup->status, 200);
    EXPECT_EQ(Json::parse(lookup->body).at("instrument_id"), 2);
    EXPECT_EQ(Json::parse(lookup->body).at("current_status"), "FILLED");
    EXPECT_EQ(Json::parse(lookup->body).at("cumulative_filled"), 2);
    EXPECT_EQ(Json::parse(lookup->body).at("observed_revision"), 2);
    const auto seller_lookup = cli.Get(base + "/orders/1?participant_id=2");
    ASSERT_TRUE(seller_lookup); ASSERT_EQ(seller_lookup->status, 200);
    EXPECT_EQ(Json::parse(seller_lookup->body).at("current_status"), "PARTIALLY_FILLED");
    EXPECT_EQ(Json::parse(seller_lookup->body).at("cumulative_filled"), 2);
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(sandbox->step());
    const auto after_minute = cli.Get(base);
    ASSERT_TRUE(after_minute); ASSERT_EQ(after_minute->status, 200);
    EXPECT_TRUE(Json::parse(after_minute->body).at("additional_markets").at(0).at("bars").at(0).at("finalized").get<bool>());
    const auto csv = cli.Get(base + "/markets/2/history.csv");
    ASSERT_TRUE(csv); ASSERT_EQ(csv->status, 200);
    EXPECT_EQ(csv->get_header_value("X-Basalt-Time-Basis"), "virtual-nanoseconds");
    EXPECT_EQ(csv->get_header_value("X-Basalt-Price-Scale"), "10000");
    EXPECT_EQ(csv->get_header_value("X-Basalt-Storage-Uncertain"), "false");
    EXPECT_EQ(csv->get_header_value("X-Basalt-World-Durability"), "volatile");
    EXPECT_EQ(csv->get_header_value("X-Basalt-Virtual-Time-Offset-Ns"), "2");
    EXPECT_EQ(csv->body, "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n2,4000,4000,4000,4000,2\n");
    const auto bundle = cli.Get(base + "/markets/2/history.json");
    ASSERT_TRUE(bundle); ASSERT_EQ(bundle->status, 200);
    const auto manifest = Json::parse(bundle->body);
    EXPECT_EQ(manifest.at("dataset_csv"), csv->body);
    EXPECT_EQ(manifest.at("csv_sha256"), basalt::persistence::HistoryStore::sha256(csv->body));
    EXPECT_EQ(manifest.at("instrument_id"), "2");
    EXPECT_EQ(manifest.at("symbol"), "COPPER");
    EXPECT_EQ(manifest.at("tick_size_minor"), "2");
    EXPECT_EQ(manifest.at("currency_decimals"), 2);
    EXPECT_EQ(manifest.at("world_durable"), false);
    EXPECT_EQ(manifest.at("storage_uncertain"), false);
    EXPECT_EQ(manifest.at("bar_count"), 1);
    const auto wrong_world = cli.Get("/api/v1/sandbox/worlds/other/markets/2/history.csv");
    ASSERT_TRUE(wrong_world); EXPECT_EQ(wrong_world->status, 404);
    const auto missing = cli.Get(base + "/markets/999/history.csv");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
    auto invalid = cli.Post(base + "/orders", R"({"participant_id":1,"id":3,"instrument_id":0,"side":"BUY","type":"LIMIT","price":40,"quantity":1})", "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
}

class ScenarioSandboxHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] bool autonomous_demo() const override { return true; }
    [[nodiscard]] bool scenario_event() const override { return true; }
};

TEST_F(ScenarioSandboxHttpTest, EventStatusFollowsWorldTime) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world";
    auto before = cli.Get(path);
    ASSERT_TRUE(before); ASSERT_EQ(before->status, 200);
    EXPECT_EQ(Json::parse(before->body).at("events").at(0).at("status"), "SCHEDULED");
    const auto initial_events = cli.Get(path + "/events");
    ASSERT_TRUE(initial_events); ASSERT_EQ(initial_events->status, 200);
    EXPECT_EQ(Json::parse(initial_events->body).at("events").at(0).at("status"), "SCHEDULED");
    for (int i = 0; i < 2; ++i) {
        auto step = cli.Post(path + "/step", "{}", "application/json");
        ASSERT_TRUE(step); ASSERT_EQ(step->status, 200);
    }
    auto active = cli.Get(path);
    ASSERT_TRUE(active); ASSERT_EQ(active->status, 200);
    EXPECT_EQ(Json::parse(active->body).at("events").at(0).at("status"), "ACTIVE");
    const auto active_events = cli.Get(path + "/events");
    ASSERT_TRUE(active_events); ASSERT_EQ(active_events->status, 200);
    EXPECT_EQ(Json::parse(active_events->body).at("events").at(0).at("status"), "ACTIVE");
    auto step = cli.Post(path + "/step", "{}", "application/json");
    ASSERT_TRUE(step); ASSERT_EQ(step->status, 200);
    auto after = cli.Get(path);
    ASSERT_TRUE(after); ASSERT_EQ(after->status, 200);
    EXPECT_EQ(Json::parse(after->body).at("events").at(0).at("status"), "COMPLETED");
    const auto finished_events = cli.Get(path + "/events");
    ASSERT_TRUE(finished_events); ASSERT_EQ(finished_events->status, 200);
    EXPECT_EQ(Json::parse(finished_events->body).at("events").at(0).at("status"), "COMPLETED");
    const auto foreign_events = cli.Get("/api/v1/sandbox/worlds/other/events");
    ASSERT_TRUE(foreign_events); EXPECT_EQ(foreign_events->status, 404);
}

class AutonomousSandboxHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] bool autonomous_demo() const override { return true; }
};

class ParticipantRiskHttpTest : public HttpServerTest {
protected:
    [[nodiscard]] bool autonomous_demo() const override { return true; }
    [[nodiscard]] bool inventory_risk_model() const override { return true; }
};

TEST_F(ParticipantRiskHttpTest, ReportsManualCapacityAndIgnoresReplaceableSchedulerQuotes) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world/participants/1/account";
    ASSERT_TRUE(sandbox->submit(1, 1, basalt::Side::Buy, 40, 2));
    auto response = cli.Get(path);
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("inventory_risk").at("buy_capacity"), "0");
    EXPECT_EQ(body.at("inventory_risk").at("pending_buys_counted"), "2");
    EXPECT_FALSE(body.at("working_orders").at(0).at("autonomous").get<bool>());
    ASSERT_TRUE(sandbox->cancel(1, 1));
    ASSERT_TRUE(sandbox->step());
    response = cli.Get(path);
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    body = Json::parse(response->body);
    EXPECT_EQ(body.at("inventory_risk").at("buy_capacity"), "2");
    EXPECT_EQ(body.at("inventory_risk").at("pending_buys_counted"), "0");
    ASSERT_EQ(body.at("working_orders").size(), 1U);
    EXPECT_TRUE(body.at("working_orders").at(0).at("autonomous").get<bool>());
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    EXPECT_TRUE(Json::parse(snapshot->body).at("working_orders").at(0).at("autonomous").get<bool>());
}

TEST_F(AutonomousSandboxHttpTest, ParticipantOrderLookupIncludesOriginAndRevision) {
    auto cli = client();
    const auto step = cli.Post("/api/v1/sandbox/worlds/test-world/step", "{}", "application/json");
    ASSERT_TRUE(step); ASSERT_EQ(step->status, 200);
    const auto snapshot = sandbox->snapshot();
    ASSERT_EQ(snapshot.trades.size(), 1U);
    const auto id = snapshot.trades[0].trade.buy_order_id;
    const auto lookup = cli.Get("/api/v1/sandbox/worlds/test-world/orders/" + std::to_string(id) + "?participant_id=1");
    ASSERT_TRUE(lookup); ASSERT_EQ(lookup->status, 200);
    const auto body = Json::parse(lookup->body);
    EXPECT_EQ(body.at("origin"), "PARTICIPANT");
    EXPECT_EQ(body.at("accepted_revision"), 1);
}

TEST_F(HttpServerTest, SameOriginGetSucceedsWithoutWildcardCors) {
    auto cli = client();
    const auto response = cli.Get("/api/state");
    ASSERT_TRUE(response);
    EXPECT_EQ(response->status, 200);
    EXPECT_FALSE(response->has_header("Access-Control-Allow-Origin"));

    const auto with_origin = cli.Get("/api/state", httplib::Headers{{"Origin", origin()}});
    ASSERT_TRUE(with_origin);
    EXPECT_EQ(with_origin->status, 200);
    EXPECT_EQ(with_origin->get_header_value("Access-Control-Allow-Origin"), origin());
    EXPECT_NE(with_origin->get_header_value("Access-Control-Allow-Origin"), "*");
}

TEST_F(HttpServerTest, LightweightStatusMatchesCommittedWorldAndRejectsOtherWorlds) {
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(sandbox->step());
    auto cli = client();
    const auto response = cli.Get("/api/v1/sandbox/worlds/test-world/status");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    const auto active = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(active); ASSERT_EQ(active->status, 200);
    EXPECT_EQ(Json::parse(active->body).at("world_id"), "test-world");
    const auto state = sandbox->snapshot();
    EXPECT_EQ(body.at("environment"), "SANDBOX");
    EXPECT_EQ(body.at("world_id"), "test-world");
    EXPECT_EQ(body.at("seed"), "42");
    EXPECT_EQ(body.at("revision"), state.revision);
    EXPECT_EQ(body.at("virtual_time_ns"), state.virtual_time_ns);
    EXPECT_EQ(body.at("accepted_order_count"), state.accepted_order_count);
    EXPECT_EQ(body.at("participant_count"), 2);
    EXPECT_EQ(body.at("instrument_count"), 1);
    EXPECT_EQ(body.at("durable"), false);
    EXPECT_EQ(body.at("clock_mode"), "PAUSED");
    EXPECT_TRUE(body.at("observed_speed_milli").is_null());
    ASSERT_EQ(body.at("controls").size(), 1U);
    EXPECT_EQ(body.at("controls").at(0), "STEP");
    const auto missing = cli.Get("/api/v1/sandbox/worlds/other/status");
    ASSERT_TRUE(missing); EXPECT_EQ(missing->status, 404);
}

TEST_F(HttpServerTest, SandboxSnapshotUsesItsOwnWorldAndCommittedState) {
    ASSERT_TRUE(sandbox->submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(sandbox->submit(1, 2, basalt::Side::Buy, 60, 4));
    auto cli = client();
    const auto active = cli.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(active); ASSERT_EQ(active->status, 200);
    EXPECT_EQ(Json::parse(active->body).at("world_id"), "test-world");
    const auto response = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(response);
    ASSERT_EQ(response->status, 200);
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("environment"), "SANDBOX");
    EXPECT_EQ(body.at("revision"), 2);
    EXPECT_EQ(body.at("accounts").at(0).at("cash"), 800);
    EXPECT_EQ(body.at("trades").size(), 1U);
    EXPECT_EQ(body.at("trades").at(0).at("buy_order_id"), 2);
    EXPECT_EQ(body.at("trades").at(0).at("sell_order_id"), 1);
    EXPECT_EQ(body.at("trades").at(0).at("buyer_account_id"), "1");
    EXPECT_EQ(body.at("trades").at(0).at("seller_account_id"), "2");
    EXPECT_EQ(body.at("trades").at(0).at("aggressor_side"), "BUY");
    EXPECT_EQ(body.at("trades_truncated"), false);
    ASSERT_EQ(body.at("bars").size(), 1U);
    EXPECT_EQ(body.at("bars").at(0).at("close"), 50);
    EXPECT_EQ(body.at("bars").at(0).at("volume"), 4);
    EXPECT_EQ(body.at("durable"), false);
    const auto missing = cli.Get("/api/v1/sandbox/worlds/other");
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);
}

TEST_F(HttpServerTest, SandboxOrdersSettleThroughGuardedWorldCommands) {
    auto cli = client();
    const std::string path = "/api/v1/sandbox/worlds/test-world/orders";
    const auto post = [&](const std::string& body) { return cli.Post(path, body, "application/json"); };
    auto sell = post(R"({"participant_id":2,"id":10,"side":"SELL","type":"LIMIT","price":50,"quantity":4})");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    auto buy = post(R"({"participant_id":1,"id":11,"side":"BUY","type":"LIMIT","price":60,"quantity":4})");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(Json::parse(buy->body).at("filled_quantity"), 4);
    auto retry = post(R"({"participant_id":1,"id":11,"side":"BUY","type":"LIMIT","price":60,"quantity":4})");
    ASSERT_TRUE(retry); EXPECT_EQ(retry->status, 200);
    EXPECT_EQ(Json::parse(retry->body), Json::parse(buy->body));
    const auto lookup = cli.Get(path + "/11?participant_id=1");
    ASSERT_TRUE(lookup); ASSERT_EQ(lookup->status, 200);
    EXPECT_EQ(Json::parse(lookup->body).at("accepted_revision"), 2);
    EXPECT_EQ(Json::parse(lookup->body).at("origin"), "MANUAL");
    const auto wrong_owner = cli.Get(path + "/11?participant_id=2");
    ASSERT_TRUE(wrong_owner); EXPECT_EQ(wrong_owner->status, 404);
    auto invalid = post(R"({"participant_id":1,"id":12,"side":"BUY","type":"MARKET","quantity":1})");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    auto unknown = cli.Post("/api/v1/sandbox/worlds/other/orders", R"({"participant_id":1,"id":12,"side":"BUY","type":"LIMIT","price":1,"quantity":1})", "application/json");
    ASSERT_TRUE(unknown); EXPECT_EQ(unknown->status, 404);
    auto extra = post(R"({"participant_id":1,"id":12,"side":"BUY","type":"LIMIT","price":1,"quantity":1,"unexpected":true})");
    ASSERT_TRUE(extra); EXPECT_EQ(extra->status, 400);
    auto foreign = cli.Post(path, httplib::Headers{{"Origin", "http://evil.example"}}, R"({"participant_id":1,"id":12,"side":"BUY","type":"LIMIT","price":1,"quantity":1})", "application/json");
    ASSERT_TRUE(foreign); EXPECT_EQ(foreign->status, 403);
    auto state = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(state);
    const auto body = Json::parse(state->body);
    EXPECT_EQ(body.at("revision"), 2);
    EXPECT_EQ(body.at("accounts").at(0).at("cash"), 800);
    EXPECT_EQ(body.at("accounts").at(1).at("cash"), 200);
    EXPECT_EQ(body.at("trades").size(), 1U);
    auto pending = post(R"({"participant_id":2,"id":13,"side":"SELL","type":"LIMIT","price":90,"quantity":2})");
    ASSERT_TRUE(pending); ASSERT_EQ(pending->status, 200);
    const auto working = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(working);
    const auto orders = Json::parse(working->body).at("working_orders");
    ASSERT_EQ(orders.size(), 1U);
    EXPECT_EQ(orders[0].at("participant_id"), 2);
    EXPECT_EQ(orders[0].at("reserved_assets"), 2);
    auto cancel = cli.Post(path + "/13/cancel", R"({"participant_id":2})", "application/json");
    ASSERT_TRUE(cancel); EXPECT_EQ(cancel->status, 200);
    EXPECT_EQ(sandbox->snapshot().accounts.at(2).reserved_assets, 0U);
    const auto revision = sandbox->snapshot().revision;
    const auto cancel_retry = cli.Post(path + "/13/cancel", R"({"participant_id":2})", "application/json");
    ASSERT_TRUE(cancel_retry); EXPECT_EQ(cancel_retry->status, 200);
    EXPECT_EQ(sandbox->snapshot().revision, revision);
    const auto other = cli.Post(path + "/13/cancel", R"({"participant_id":1})", "application/json");
    ASSERT_TRUE(other); EXPECT_EQ(other->status, 400);
}

TEST_F(HttpServerTest, ProtectedMarketOrdersCancelRemainderAndExposeReceipt) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world/orders";
    const auto sell = cli.Post(base, R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":40,"quantity":2})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    const std::string command = R"({"participant_id":1,"id":2,"side":"BUY","type":"MARKET","price":50,"quantity":4})";
    const auto buy = cli.Post(base, command, "application/json");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200) << buy->body;
    const auto result = Json::parse(buy->body);
    EXPECT_EQ(result.at("status"), "CANCELLED");
    EXPECT_EQ(result.at("filled_quantity"), 2);
    EXPECT_EQ(result.at("remaining_quantity"), 0);
    EXPECT_EQ(result.at("cancellation_reason"), "UNFILLED_IMMEDIATE");
    const auto retry = cli.Post(base, command, "application/json");
    ASSERT_TRUE(retry); EXPECT_EQ(Json::parse(retry->body), result);
    const auto conflict = cli.Post(base, R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":50,"quantity":4})", "application/json");
    ASSERT_TRUE(conflict); EXPECT_EQ(conflict->status, 400);
    const auto receipt = cli.Get(base + "/2?participant_id=1");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    const auto detail = Json::parse(receipt->body);
    EXPECT_EQ(detail.at("type"), "MARKET");
    EXPECT_EQ(detail.at("price"), 50);
    EXPECT_EQ(detail.at("cancelled_quantity"), 2);
    EXPECT_EQ(detail.at("cancellation_reason"), "UNFILLED_IMMEDIATE");
    const auto snapshot = sandbox->snapshot();
    EXPECT_EQ(snapshot.accounts.at(1).cash, 920);
    EXPECT_EQ(snapshot.accounts.at(1).reserved_cash, 0);
    EXPECT_EQ(snapshot.accounts.at(2).cash, 80);
    EXPECT_TRUE(sandbox->integrity().ledger_ok);
    EXPECT_TRUE(sandbox->integrity().exchange_ok);
    const auto own_sell = cli.Post(base, R"({"participant_id":1,"id":3,"side":"SELL","type":"LIMIT","price":45,"quantity":1})", "application/json");
    ASSERT_TRUE(own_sell); ASSERT_EQ(own_sell->status, 200);
    const auto self = cli.Post(base, R"({"participant_id":1,"id":4,"side":"BUY","type":"MARKET","price":50,"quantity":1})", "application/json");
    ASSERT_TRUE(self); ASSERT_EQ(self->status, 200);
    EXPECT_EQ(Json::parse(self->body).at("cancellation_reason"), "SELF_TRADE_PREVENTION");
    const auto self_receipt = cli.Get(base + "/4?participant_id=1");
    ASSERT_TRUE(self_receipt); ASSERT_EQ(self_receipt->status, 200);
    EXPECT_EQ(Json::parse(self_receipt->body).at("cancellation_reason"), "SELF_TRADE_PREVENTION");
    EXPECT_EQ(sandbox->snapshot().accounts.at(1).reserved_cash, 0);
}

TEST_F(HttpServerTest, SandboxManualStepAdvancesVirtualTime) {
    auto cli = client();
    const auto step = cli.Post("/api/v1/sandbox/worlds/test-world/step", "{}", "application/json");
    ASSERT_TRUE(step); EXPECT_EQ(step->status, 200);
    const auto invalid = cli.Post("/api/v1/sandbox/worlds/test-world/step", R"({"count":2})", "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    const auto state = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(state);
    const auto body = Json::parse(state->body);
    EXPECT_EQ(body.at("virtual_time_ns"), 1000000001);
    EXPECT_EQ(body.at("revision"), 1);
    EXPECT_EQ(body.at("clock_mode"), "PAUSED");
}

TEST_F(HttpServerTest, VolatileWorldExportsCommittedCheckpoint) {
    auto cli = client();
    const auto status = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(status); ASSERT_EQ(status->status, 200);
    EXPECT_TRUE(Json::parse(status->body).at("checkpoint_export_supported").get<bool>());
    const auto response = cli.Get("/api/v1/sandbox/worlds/test-world/checkpoint.bcp");
    ASSERT_TRUE(response); ASSERT_EQ(response->status, 200);
    EXPECT_EQ(response->body.substr(0, 4), "BCP1");
    EXPECT_EQ(response->get_header_value("X-Basalt-World-Revision"), "0");
}

TEST_F(HttpServerTest, ConditionalStepAllowsOnlyOneConcurrentAdvance) {
    const std::string path = "/api/v1/sandbox/worlds/test-world/step";
    auto discovery = client();
    const auto status = discovery.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(status); ASSERT_EQ(status->status, 200);
    EXPECT_TRUE(Json::parse(status->body).at("conditional_step_supported").get<bool>());
    const auto snapshot = discovery.Get("/api/v1/sandbox/active");
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    EXPECT_TRUE(Json::parse(snapshot->body).at("conditional_step_supported").get<bool>());
    int statuses[2]{};
    std::thread a([&] { auto cli = client(); const auto r = cli.Post(path, R"({"expected_revision":0})", "application/json"); statuses[0] = r ? r->status : 0; });
    std::thread b([&] { auto cli = client(); const auto r = cli.Post(path, R"({"expected_revision":0})", "application/json"); statuses[1] = r ? r->status : 0; });
    a.join(); b.join();
    EXPECT_TRUE((statuses[0] == 200 && statuses[1] == 409) || (statuses[0] == 409 && statuses[1] == 200));
    auto cli = client();
    const auto retry = cli.Post(path, R"({"expected_revision":0})", "application/json");
    ASSERT_TRUE(retry); EXPECT_EQ(retry->status, 409);
    EXPECT_EQ(Json::parse(retry->body).at("code"), "REVISION_MISMATCH");
    const auto invalid = cli.Post(path, R"({"expected_revision":-1})", "application/json");
    ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    EXPECT_EQ(sandbox->snapshot().revision, 1U);
    EXPECT_EQ(sandbox->snapshot().virtual_time_ns, 1'000'000'001LL);
    const auto next = cli.Post(path, R"({"expected_revision":1})", "application/json");
    ASSERT_TRUE(next); EXPECT_EQ(next->status, 200);
    EXPECT_EQ(sandbox->snapshot().revision, 2U);
}

TEST_F(HttpServerTest, SandboxFullWidthOrderIdsSurviveSubmitLookupAndSnapshot) {
    auto cli = client();
    const std::string base = "/api/v1/sandbox/worlds/test-world/orders";
    const auto sell = cli.Post(base, R"({"participant_id":2,"id":"18446744073709551615","side":"SELL","type":"LIMIT","price":50,"quantity":2})", "application/json");
    ASSERT_TRUE(sell); ASSERT_EQ(sell->status, 200);
    EXPECT_EQ(Json::parse(sell->body).at("order_id"), "18446744073709551615");
    const auto buy = cli.Post(base, R"({"participant_id":1,"id":"18446744073709551614","side":"BUY","type":"LIMIT","price":50,"quantity":1})", "application/json");
    ASSERT_TRUE(buy); ASSERT_EQ(buy->status, 200);
    EXPECT_EQ(Json::parse(buy->body).at("order_id"), "18446744073709551614");
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/test-world");
    ASSERT_TRUE(snapshot); ASSERT_EQ(snapshot->status, 200);
    const auto state = Json::parse(snapshot->body);
    EXPECT_EQ(state.at("working_orders").at(0).at("order_id"), "18446744073709551615");
    EXPECT_EQ(state.at("trades").at(0).at("buy_order_id"), "18446744073709551614");
    EXPECT_EQ(state.at("trades").at(0).at("sell_order_id"), "18446744073709551615");
    const auto receipt = cli.Get(base + "/18446744073709551615?participant_id=2");
    ASSERT_TRUE(receipt); ASSERT_EQ(receipt->status, 200);
    EXPECT_EQ(Json::parse(receipt->body).at("order_id"), "18446744073709551615");
    const auto cancelled = cli.Post(base + "/18446744073709551615/cancel", R"({"participant_id":2})", "application/json");
    ASSERT_TRUE(cancelled); ASSERT_EQ(cancelled->status, 200);
    EXPECT_EQ(Json::parse(cancelled->body).at("order_id"), "18446744073709551615");
    for (const auto& id : {"01", "18446744073709551616", "+1", "0"}) {
        const auto invalid = cli.Post(base, std::string("{\"participant_id\":1,\"id\":\"") + id + "\",\"side\":\"BUY\",\"type\":\"LIMIT\",\"price\":50,\"quantity\":1}", "application/json");
        ASSERT_TRUE(invalid); EXPECT_EQ(invalid->status, 400);
    }
}

TEST(SandboxHttpPrecision, EncodesLargeVirtualTimesWithoutRounding) {
    const basalt::economy::GenesisConfig genesis{1, "large-time", 42, 9'007'200'000'000'001LL, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto world = basalt::economy::World::create(genesis); ASSERT_TRUE(world);
    basalt::economy::WorldRuntime runtime(std::move(world.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 1));
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, &runtime);
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/large-time");
    EXPECT_TRUE(snapshot);
    if (snapshot && snapshot->status == 200) {
        const auto body = Json::parse(snapshot->body);
        EXPECT_EQ(body.at("virtual_time_ns"), "9007200000000001");
        EXPECT_EQ(body.at("trades").at(0).at("virtual_time_ns"), "9007200000000001");
        EXPECT_EQ(body.at("bars").at(0).at("start_ns"), "9007200000000000");
    } else if (snapshot) { EXPECT_EQ(snapshot->status, 200); }
    const auto status = cli.Get("/api/v1/sandbox/worlds/large-time/status");
    EXPECT_TRUE(status);
    if (status && status->status == 200) EXPECT_EQ(Json::parse(status->body).at("virtual_time_ns"), "9007200000000001");
    else if (status) { EXPECT_EQ(status->status, 200); }
    server.stop(); worker.join();
}

TEST(SandboxHttpPrecision, EncodesLargeOwnershipAndReservationsWithoutRounding) {
    constexpr std::int64_t cash = 1'000'000'000'000'000'001LL;
    constexpr std::uint64_t assets = std::numeric_limits<std::uint64_t>::max();
    basalt::economy::GenesisConfig genesis{2, "large-ownership", 42, 1, "BSC", 2,
        cash, 1, "ORE", 1, assets, {{1, cash, 0}, {2, 0, assets}}};
    genesis.additional_instruments = {{2, "COPPER", 1, assets, {{2, assets}}}};
    genesis.participant_model_version = 3;
    genesis.participants = {{1, 1, 0, 50, assets}};
    auto world = basalt::economy::World::create(genesis); ASSERT_TRUE(world);
    basalt::economy::WorldRuntime runtime(std::move(world.value()));
    ASSERT_TRUE(runtime.submit(1, 1, basalt::Side::Buy, 1'000'000'000'000LL, 1'000'000));
    auto image = basalt::economy::WorldRuntime::restore_state_image(runtime.capture_state_image()); ASSERT_TRUE(image);
    const auto directory = std::filesystem::temp_directory_path() /
        ("basalt-http-large-ownership-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto path = directory / "world.bcp";
    ASSERT_TRUE(basalt::economy::save_checkpoint(*image.value(), path));
    auto recovered = basalt::economy::load_checkpoint(path); ASSERT_TRUE(recovered);
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, recovered.value().get());
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/large-ownership");
    EXPECT_TRUE(snapshot);
    if (snapshot && snapshot->status == 200) {
        const auto body = Json::parse(snapshot->body);
        EXPECT_EQ(body.at("issued_cash"), "1000000000000000001");
        EXPECT_EQ(body.at("issued_assets"), "18446744073709551615");
        EXPECT_EQ(body.at("accounts").at(0).at("cash"), "1000000000000000001");
        EXPECT_EQ(body.at("accounts").at(0).at("reserved_cash"), "1000000000000000000");
        EXPECT_EQ(body.at("accounts").at(0).at("available_cash"), 1);
        EXPECT_EQ(body.at("accounts").at(1).at("assets"), "18446744073709551615");
        EXPECT_EQ(body.at("accounts").at(1).at("additional_assets").at(0).at("assets"), "18446744073709551615");
        EXPECT_EQ(body.at("additional_markets").at(0).at("issued_assets"), "18446744073709551615");
        EXPECT_EQ(body.at("participants").at(0).at("inventory_limit"), "18446744073709551615");
        EXPECT_EQ(body.at("working_orders").at(0).at("reserved_cash"), "1000000000000000000");
    } else if (snapshot) { EXPECT_EQ(snapshot->status, 200); }
    server.stop(); worker.join();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(directory));
}

TEST(SandboxHttpEpoch, ReportsAndAdvancesRenewedTransitionWindow) {
    const basalt::economy::GenesisConfig genesis{1, "epoch-world", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto world = basalt::economy::World::create(genesis); ASSERT_TRUE(world);
    basalt::economy::WorldRuntime original(std::move(world.value()));
    for (std::uint64_t i = 0; i < basalt::economy::WorldRuntime::max_commands; ++i) ASSERT_TRUE(original.step());
    auto resumed = basalt::economy::WorldRuntime::restore_state_image(original.capture_state_image()); ASSERT_TRUE(resumed);
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, resumed.value().get());
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const auto step = cli.Post("/api/v1/sandbox/worlds/epoch-world/step", "{}", "application/json");
    EXPECT_TRUE(step);
    if (step) { EXPECT_EQ(step->status, 200); }
    for (const auto& path : {"/api/v1/sandbox/worlds/epoch-world", "/api/v1/sandbox/worlds/epoch-world/status"}) {
        const auto response = cli.Get(path);
        EXPECT_TRUE(response);
        if (response && response->status == 200) {
            const auto body = Json::parse(response->body);
            EXPECT_EQ(body.at("revision"), 100001);
            EXPECT_EQ(body.at("command_capacity"), 200000);
            EXPECT_EQ(body.at("command_window"), 100000);
            EXPECT_FALSE(body.at("automatic_checkpoint_rollover_supported").get<bool>());
        } else if (response) { EXPECT_EQ(response->status, 200); }
    }
    server.stop(); worker.join();
}

TEST(SandboxHttpEpoch, DurableOrderRollsOverAndRecoversThroughHttp) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("basalt-http-rollover-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto path = directory / "world.bcp";
    const basalt::economy::GenesisConfig genesis{1, "epoch-world", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto initial = basalt::economy::World::create(genesis); ASSERT_TRUE(initial);
    basalt::economy::WorldRuntime original(std::move(initial.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 2));
    for (std::uint64_t i = 1; i < basalt::economy::WorldRuntime::max_commands; ++i) ASSERT_TRUE(original.step());
    ASSERT_TRUE(basalt::economy::save_checkpoint(original, path));
    {
        auto opened = basalt::economy::DurableWorld::open(path, genesis); ASSERT_TRUE(opened);
        basalt::common::AppConfig config;
        basalt::server::HttpServer server(config, nullptr, opened.value().get());
        ASSERT_TRUE(server.bind_to_any_port());
        std::thread worker([&] { static_cast<void>(server.run_bound()); });
        server.wait_until_ready();
        httplib::Client cli("127.0.0.1", server.port());
        const auto order = cli.Post("/api/v1/sandbox/worlds/epoch-world/orders",
            R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":50,"quantity":1})", "application/json");
        EXPECT_TRUE(order);
        if (order) { EXPECT_EQ(order->status, 200); }
        const auto snapshot = cli.Get("/api/v1/sandbox/worlds/epoch-world");
        EXPECT_TRUE(snapshot);
        if (snapshot) { EXPECT_EQ(snapshot->status, 200); }
        if (snapshot && snapshot->status == 200) {
            const auto body = Json::parse(snapshot->body);
            EXPECT_EQ(body.at("revision"), 100001);
            EXPECT_EQ(body.at("command_capacity"), 200000);
            EXPECT_TRUE(body.at("automatic_checkpoint_rollover_supported").get<bool>());
            EXPECT_EQ(body.at("accounts").at(0).at("cash"), 950);
            EXPECT_EQ(body.at("accounts").at(1).at("reserved_assets"), 1);
        }
        server.stop(); worker.join();
    }
    auto recovered = basalt::economy::DurableWorld::open(path, genesis); ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->status().revision, 100001U);
    EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).asset_quantity, 1U);
    EXPECT_TRUE(recovered.value()->accepted_order(2, 1));
    EXPECT_TRUE(recovered.value()->accepted_order(1, 2));
    EXPECT_TRUE(recovered.value()->integrity().ledger_ok);
    recovered.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(directory / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(directory));
}

TEST(SandboxHttpPrecision, FullWidthParticipantsTradeAndRemainIdentifiable) {
    constexpr std::uint64_t buyer = UINT64_MAX - 1, seller = UINT64_MAX;
    const basalt::economy::GenesisConfig genesis{1, "large-participants", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{buyer, 1000, 0}, {seller, 0, 10}}};
    auto world = basalt::economy::World::create(genesis); ASSERT_TRUE(world);
    basalt::economy::WorldRuntime runtime(std::move(world.value()));
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, &runtime);
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const std::string base = "/api/v1/sandbox/worlds/large-participants/orders";
    const auto sell = cli.Post(base, R"({"participant_id":"18446744073709551615","id":1,"side":"SELL","type":"LIMIT","price":50,"quantity":2})", "application/json");
    const auto buy = cli.Post(base, R"({"participant_id":"18446744073709551614","id":2,"side":"BUY","type":"LIMIT","price":50,"quantity":1})", "application/json");
    EXPECT_TRUE(sell);
    if (sell) { EXPECT_EQ(sell->status, 200); }
    EXPECT_TRUE(buy);
    if (buy) { EXPECT_EQ(buy->status, 200); }
    const auto snapshot = cli.Get("/api/v1/sandbox/worlds/large-participants");
    EXPECT_TRUE(snapshot);
    if (snapshot && snapshot->status == 200) {
        const auto body = Json::parse(snapshot->body);
        EXPECT_EQ(body.at("accounts").at(0).at("participant_id"), "18446744073709551614");
        EXPECT_EQ(body.at("accounts").at(1).at("participant_id"), "18446744073709551615");
        EXPECT_EQ(body.at("working_orders").at(0).at("participant_id"), "18446744073709551615");
        EXPECT_EQ(body.at("trades").at(0).at("buyer_account_id"), "18446744073709551614");
    } else if (snapshot) { EXPECT_EQ(snapshot->status, 200); }
    const auto receipt = cli.Get(base + "/1?participant_id=18446744073709551615");
    EXPECT_TRUE(receipt);
    if (receipt && receipt->status == 200) EXPECT_EQ(Json::parse(receipt->body).at("participant_id"), "18446744073709551615");
    else if (receipt) { EXPECT_EQ(receipt->status, 200); }
    for (const auto& [participant, role, order] : std::array<std::array<const char*, 3>, 2>{{
             {{"18446744073709551614", "BUYER", "2"}}, {{"18446744073709551615", "SELLER", "1"}}}}) {
        const auto history = cli.Get("/api/v1/sandbox/worlds/large-participants/participants/" + std::string(participant) + "/markets/1/executions");
        EXPECT_TRUE(history);
        if (history && history->status == 200) {
            const auto body = Json::parse(history->body);
            EXPECT_EQ(body.at("index_mode"), "PARTICIPANT");
            EXPECT_EQ(body.at("participant_id"), participant);
            EXPECT_EQ(body.at("executions").size(), 1U);
            if (!body.at("executions").empty()) {
                EXPECT_EQ(body.at("executions").at(0).at("role"), role);
                EXPECT_EQ(body.at("executions").at(0).at("order_id"), order);
            }
        } else if (history) { EXPECT_EQ(history->status, 200); }
    }
    const auto cancelled = cli.Post(base + "/1/cancel", R"({"participant_id":"18446744073709551615"})", "application/json");
    EXPECT_TRUE(cancelled);
    if (cancelled) { EXPECT_EQ(cancelled->status, 200); }
    const auto invalid = cli.Post(base, R"({"participant_id":"018446744073709551615","id":3,"side":"BUY","type":"LIMIT","price":50,"quantity":1})", "application/json");
    EXPECT_TRUE(invalid);
    if (invalid) { EXPECT_EQ(invalid->status, 400); }
    EXPECT_TRUE(runtime.integrity().ledger_ok);
    EXPECT_TRUE(runtime.integrity().exchange_ok);
    server.stop(); worker.join();
}

TEST(DurableSandboxHttp, TradeSurvivesServerAndWorldReopen) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-http-world-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    const basalt::economy::GenesisConfig genesis{1, "durable-test", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    {
        auto world = basalt::economy::DurableWorld::open(path, genesis);
        ASSERT_TRUE(world);
        basalt::common::AppConfig config;
        basalt::server::HttpServer server(config, nullptr, world.value().get());
        ASSERT_TRUE(server.bind_to_any_port());
        std::thread worker([&] { static_cast<void>(server.run_bound()); });
        server.wait_until_ready();
        httplib::Client cli("127.0.0.1", server.port());
        const std::string base = "/api/v1/sandbox/worlds/durable-test/orders";
        const auto sell = cli.Post(base, R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":50,"quantity":4})", "application/json");
        const auto buy = cli.Post(base, R"({"participant_id":1,"id":2,"side":"BUY","type":"LIMIT","price":60,"quantity":4})", "application/json");
        EXPECT_TRUE(sell); EXPECT_TRUE(buy);
        if (sell) { EXPECT_EQ(sell->status, 200); }
        if (buy) { EXPECT_EQ(buy->status, 200); }
        const auto export_path = "/api/v1/sandbox/worlds/durable-test/checkpoint.bcp";
        const auto active = cli.Get("/api/v1/sandbox/active/status");
        EXPECT_TRUE(active);
        if (active && active->status == 200) {
            const auto status = Json::parse(active->body);
            EXPECT_TRUE(status.at("checkpoint_export_supported").get<bool>());
            const auto instance = status.at("instance_id").get<std::string>();
            const auto stale = cli.Get(std::string(export_path) + "?instance_id=" + std::string(32, '0'));
            EXPECT_TRUE(stale);
            if (stale) { EXPECT_EQ(stale->status, 409); }
            const auto stale_head = cli.Head(std::string(export_path) + "?instance_id=" + std::string(32, '0'));
            EXPECT_TRUE(stale_head);
            if (stale_head) { EXPECT_EQ(stale_head->status, 409); }
            const auto duplicate = cli.Get(std::string(export_path) + "?instance_id=" + instance + "&instance_id=" + instance);
            EXPECT_TRUE(duplicate);
            if (duplicate) { EXPECT_EQ(duplicate->status, 400); }
            const auto encoded_duplicate = cli.Get(std::string(export_path) + "?instance_id=" + instance + "&instance%5fid=" + instance);
            EXPECT_TRUE(encoded_duplicate);
            if (encoded_duplicate) { EXPECT_EQ(encoded_duplicate->status, 400); }
            const auto exported = cli.Get(std::string(export_path) + "?instance_id=" + instance);
            EXPECT_TRUE(exported);
            if (exported && exported->status == 200) {
                EXPECT_EQ(exported->get_header_value("X-Basalt-World-Revision"), "2");
                EXPECT_EQ(exported->get_header_value("X-Basalt-Storage-Uncertain"), "false");
                const auto copy = dir / "download.bcp";
                { std::ofstream output(copy, std::ios::binary); output.write(exported->body.data(), static_cast<std::streamsize>(exported->body.size())); }
                auto downloaded = basalt::economy::load_checkpoint(copy);
                EXPECT_TRUE(downloaded);
                if (downloaded) {
                    EXPECT_EQ(downloaded.value()->status().revision, 2U);
                    EXPECT_EQ(downloaded.value()->snapshot().accounts.at(1).cash, 800);
                    EXPECT_EQ(downloaded.value()->snapshot().accounts.at(2).asset_quantity, 6U);
                    EXPECT_TRUE(downloaded.value()->integrity().ledger_ok);
                }
                EXPECT_TRUE(std::filesystem::remove(copy));
            } else if (exported) { EXPECT_EQ(exported->status, 200); }
        }
        auto temp_path = path; temp_path += ".tmp";
        EXPECT_TRUE(std::filesystem::create_directory(temp_path));
        const auto failed = cli.Post(base, R"({"participant_id":2,"id":3,"side":"SELL","type":"LIMIT","price":70,"quantity":1})", "application/json");
        EXPECT_TRUE(failed);
        if (failed) {
            EXPECT_EQ(failed->status, 503);
            EXPECT_EQ(Json::parse(failed->body).at("code"), "SANDBOX_COMMAND_UNAVAILABLE");
            EXPECT_EQ(failed->body.find(path.string()), std::string::npos);
        }
        EXPECT_TRUE(std::filesystem::remove(temp_path));
        const std::string compact_path = "/api/v1/sandbox/worlds/durable-test/checkpoint/compact";
        const auto invalid = cli.Post(compact_path, R"({"extra":true})", "application/json");
        EXPECT_TRUE(invalid);
        if (invalid) { EXPECT_EQ(invalid->status, 400); }
        const httplib::Headers origin{{"Origin", "http://example.com"}};
        const auto forbidden = cli.Post(compact_path, origin, "{}", "application/json");
        EXPECT_TRUE(forbidden);
        if (forbidden) { EXPECT_EQ(forbidden->status, 403); }
        const auto compacted = cli.Post(compact_path, "{}", "application/json");
        EXPECT_TRUE(compacted);
        if (compacted) {
            EXPECT_EQ(compacted->status, 200);
            if (compacted->status == 200) { EXPECT_TRUE(Json::parse(compacted->body).at("compacted").get<bool>()); }
        }
        auto checkpoint = basalt::economy::load_checkpoint(path);
        EXPECT_TRUE(checkpoint);
        if (checkpoint) { EXPECT_TRUE(checkpoint.value()->journal().base); EXPECT_EQ(checkpoint.value()->snapshot().revision, 2U); }
        server.stop(); worker.join();
    }
    {
        auto reopened = basalt::economy::DurableWorld::open(path, genesis);
        ASSERT_TRUE(reopened);
        const auto snapshot = reopened.value()->snapshot();
        EXPECT_EQ(snapshot.revision, 2U);
        EXPECT_EQ(snapshot.accounts.at(1).cash, 800);
        EXPECT_EQ(snapshot.accounts.at(2).cash, 200);
        EXPECT_EQ(snapshot.trades.size(), 1U);
        EXPECT_TRUE(reopened.value()->durable());
        const auto accepted = reopened.value()->accepted_order(1, 2);
        ASSERT_TRUE(accepted);
        EXPECT_EQ(accepted->accepted_revision, 2U);
        EXPECT_EQ(accepted->command.price, 60);
        EXPECT_FALSE(reopened.value()->accepted_order(2, 2));
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(DurableSandboxHttp, UncertainReplacementBlocksFurtherCommandsAndReportsStatus) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-http-uncertain-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    basalt::economy::GenesisConfig genesis{1, "uncertain", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    genesis.version = 3;
    genesis.companies = {{1, "Ore Works", "Materials", 1, 50}};
    {
        auto durable = basalt::economy::DurableWorld::open(path, genesis);
        ASSERT_TRUE(durable);
        basalt::economy::PacedWorld world(std::move(durable.value()));
        basalt::common::AppConfig config;
        basalt::server::HttpServer server(config, nullptr, &world);
        ASSERT_TRUE(server.bind_to_any_port());
        std::thread worker([&] { static_cast<void>(server.run_bound()); });
        server.wait_until_ready();
        httplib::Client cli("127.0.0.1", server.port());
        const std::string base = "/api/v1/sandbox/worlds/uncertain";
        const auto started = cli.Post(base + "/play", R"({"speed":1})", "application/json");
        EXPECT_TRUE(started);
        if (started) { EXPECT_EQ(started->status, 200); }
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
            const auto response = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":40,"quantity":2})", "application/json");
            EXPECT_TRUE(response);
            if (response) { EXPECT_EQ(response->status, 503); EXPECT_EQ(Json::parse(response->body).at("code"), "SANDBOX_STORAGE_UNCERTAIN"); }
        }
        const auto status = cli.Get(base + "/status");
        EXPECT_TRUE(status);
        if (status) {
            EXPECT_TRUE(Json::parse(status->body).at("storage_uncertain").get<bool>());
            EXPECT_EQ(Json::parse(status->body).at("revision"), 1);
            EXPECT_EQ(Json::parse(status->body).at("clock_mode"), "PAUSED");
            EXPECT_EQ(Json::parse(status->body).at("lifecycle_state"), "RECOVERY_REQUIRED");
            EXPECT_EQ(Json::parse(status->body).at("pacing_error"), "STORAGE_COMMIT_UNCERTAIN");
        }
        const auto snapshot = cli.Get(base);
        EXPECT_TRUE(snapshot);
        if (snapshot) { EXPECT_TRUE(Json::parse(snapshot->body).at("storage_uncertain").get<bool>()); EXPECT_EQ(Json::parse(snapshot->body).at("lifecycle_state"), "RECOVERY_REQUIRED"); }
        const auto receipt = cli.Get(base + "/orders/1?participant_id=2");
        EXPECT_TRUE(receipt);
        if (receipt) { EXPECT_TRUE(Json::parse(receipt->body).at("storage_uncertain").get<bool>()); }
        const auto export_attempt = cli.Get(base + "/checkpoint.bcp");
        EXPECT_TRUE(export_attempt);
        if (export_attempt) { EXPECT_EQ(export_attempt->status, 409); EXPECT_EQ(Json::parse(export_attempt->body).at("code"), "SANDBOX_STORAGE_UNCERTAIN"); }
        for (const auto* suffix : {"/events", "/participants", "/catalog", "/companies/1", "/participants/2/account", "/markets/1/public", "/markets/1/executions", "/integrity"}) {
            const auto observation = cli.Get(base + suffix);
            EXPECT_TRUE(observation);
            if (observation) { EXPECT_EQ(observation->status, 200); EXPECT_TRUE(Json::parse(observation->body).at("storage_uncertain").get<bool>()); }
        }
        const auto play = cli.Post(base + "/play", R"({"speed":1})", "application/json");
        EXPECT_TRUE(play);
        if (play) { EXPECT_EQ(play->status, 503); EXPECT_EQ(Json::parse(play->body).at("code"), "SANDBOX_STORAGE_UNCERTAIN"); }
        const auto retry = cli.Post(base + "/orders", R"({"participant_id":2,"id":1,"side":"SELL","type":"LIMIT","price":40,"quantity":2})", "application/json");
        EXPECT_TRUE(retry);
        if (retry) { EXPECT_EQ(retry->status, 503); }
        server.stop(); worker.join();
    }
    auto reopened = basalt::economy::DurableWorld::open(path, genesis);
    ASSERT_TRUE(reopened);
    EXPECT_FALSE(reopened.value()->status().storage_uncertain);
    EXPECT_EQ(reopened.value()->snapshot().revision, 1U);
    EXPECT_TRUE(reopened.value()->accepted_order(2, 1));
    reopened.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(DurableSandboxHttp, UncertainResearchAndHistoryCarrySourceDurability) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-http-uncertain-research-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    const basalt::economy::GenesisConfig genesis{1, "uncertain-research", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto initial = basalt::economy::World::create(genesis);
    ASSERT_TRUE(initial);
    basalt::economy::WorldRuntime seeded(std::move(initial.value()));
    for (std::uint64_t i = 0; i < 5; ++i) {
        ASSERT_TRUE(seeded.submit(2, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(seeded.submit(1, 2 * i + 2, basalt::Side::Buy, 50, 1));
        for (int step = 0; step < 60; ++step) ASSERT_TRUE(seeded.step());
    }
    ASSERT_TRUE(basalt::economy::save_checkpoint(seeded, path));
    {
        auto world = basalt::economy::DurableWorld::open(path, genesis);
        ASSERT_TRUE(world);
        basalt::common::AppConfig config;
        basalt::server::ResearchArchive archive(dir);
        basalt::server::HttpServer server(config, nullptr, world.value().get(), &archive);
        ASSERT_TRUE(server.bind_to_any_port());
        std::thread worker([&] { static_cast<void>(server.run_bound()); });
        server.wait_until_ready();
        httplib::Client cli("127.0.0.1", server.port());
        const std::string base = "/api/v1/sandbox/worlds/uncertain-research";
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
            const auto order = cli.Post(base + "/orders", R"({"participant_id":2,"id":11,"side":"SELL","type":"LIMIT","price":50,"quantity":1})", "application/json");
            EXPECT_TRUE(order);
            if (order) { EXPECT_EQ(order->status, 503); }
        }
        const auto csv = cli.Get(base + "/markets/1/history.csv");
        EXPECT_TRUE(csv);
        if (csv) { EXPECT_EQ(csv->status, 200); EXPECT_EQ(csv->get_header_value("X-Basalt-Storage-Uncertain"), "true"); EXPECT_EQ(csv->get_header_value("X-Basalt-World-Durability"), "uncertain"); }
        const auto bundle = cli.Get(base + "/markets/1/history.json");
        EXPECT_TRUE(bundle);
        if (bundle) {
            EXPECT_EQ(bundle->status, 200);
            if (bundle->status == 200) {
                const auto manifest = Json::parse(bundle->body);
                EXPECT_TRUE(manifest.at("world_durable").get<bool>());
                EXPECT_TRUE(manifest.at("storage_uncertain").get<bool>());
                EXPECT_EQ(manifest.at("csv_sha256"), basalt::persistence::HistoryStore::sha256(manifest.at("dataset_csv").get<std::string>()));
            }
        }
        const auto research = cli.Post(base + "/markets/1/research/baseline", R"({"save":true})", "application/json");
        EXPECT_TRUE(research);
        if (research) {
            EXPECT_EQ(research->status, 200);
            if (research->status == 200) {
                const auto result = Json::parse(research->body);
                EXPECT_TRUE(result.at("storage_uncertain").get<bool>()); EXPECT_TRUE(result.at("world_durable").get<bool>());
                const auto saved = cli.Get(base + "/research/runs/" + result.at("saved_run_id").get<std::string>());
                EXPECT_TRUE(saved);
                if (saved) {
                    EXPECT_EQ(saved->status, 200);
                    if (saved->status == 200) { EXPECT_TRUE(Json::parse(saved->body).at("storage_uncertain").get<bool>()); }
                }
                const auto replay = cli.Post(base + "/research/runs/" + result.at("saved_run_id").get<std::string>() + "/replay", "{}", "application/json");
                EXPECT_TRUE(replay);
                if (replay) {
                    EXPECT_EQ(replay->status, 200);
                    if (replay->status == 200) { EXPECT_TRUE(Json::parse(replay->body).at("displayed_results_match").get<bool>()); }
                }
            }
        }
        server.stop(); worker.join();
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir / "research-runs-v1.json"));
    EXPECT_TRUE(std::filesystem::remove(dir / "research-runs-v1.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(PacedSandboxHttp, PlayAndPauseControlActualWorldTime) {
    basalt::economy::GenesisConfig genesis{1, "paced", 42, 1, "BSC", 2,
        1000, 1, "ORE", 1, 10, {{1, 1000, 0}, {2, 0, 10}}};
    auto initial = basalt::economy::World::create(genesis);
    ASSERT_TRUE(initial);
    basalt::economy::PacedWorld world(std::make_unique<basalt::economy::WorldRuntime>(std::move(initial.value())));
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, &world);
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const auto base = std::string("/api/v1/sandbox/worlds/paced/");
    auto play = cli.Post(base + "play", R"({"speed":100})", "application/json");
    EXPECT_TRUE(play);
    if (play) { EXPECT_EQ(play->status, 200); }
    auto running_status = cli.Get(base + "status");
    EXPECT_TRUE(running_status);
    if (running_status) {
        EXPECT_EQ(Json::parse(running_status->body).at("clock_mode"), "RUNNING");
        EXPECT_EQ(Json::parse(running_status->body).at("lifecycle_state"), "RUNNING");
        EXPECT_EQ(Json::parse(running_status->body).at("pacing_generation"), "1");
        EXPECT_EQ(Json::parse(running_status->body).at("speed"), 100);
        EXPECT_EQ(Json::parse(running_status->body).at("controls").size(), 3U);
    }
    for (int i = 0; i < 200 && world.snapshot().revision == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_GT(world.snapshot().revision, 0U);
    auto pause = cli.Post(base + "pause", "{}", "application/json");
    EXPECT_TRUE(pause);
    if (pause) { EXPECT_EQ(pause->status, 200); }
    const auto revision = world.snapshot().revision;
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    EXPECT_EQ(world.snapshot().revision, revision);
    auto paused_status = cli.Get(base + "status");
    EXPECT_TRUE(paused_status);
    if (paused_status) { EXPECT_EQ(Json::parse(paused_status->body).at("clock_mode"), "PAUSED"); EXPECT_EQ(Json::parse(paused_status->body).at("lifecycle_state"), "PAUSED"); EXPECT_EQ(Json::parse(paused_status->body).at("pacing_generation"), "2"); }
    auto snapshot = cli.Get("/api/v1/sandbox/worlds/paced");
    EXPECT_TRUE(snapshot); if (snapshot) { EXPECT_EQ(Json::parse(snapshot->body).at("clock_mode"), "PAUSED"); EXPECT_EQ(Json::parse(snapshot->body).at("pacing_generation"), "2"); }
    server.stop(); worker.join();
}

TEST(PacedSandboxHttp, FailedPlaybackIsDistinctFromAnOrdinaryPause) {
    basalt::economy::GenesisConfig genesis{1, "failed-paced", 42, 1, "BSC", 2,
        1000, 1, "ORE", basalt::MAX_ORDER_PRICE, 10, {{1, 1000, 0}, {2, 0, 10}}};
    genesis.autonomous_demo = true;
    auto initial = basalt::economy::World::create(genesis);
    ASSERT_TRUE(initial);
    basalt::economy::PacedWorld world(std::make_unique<basalt::economy::WorldRuntime>(std::move(initial.value())));
    ASSERT_TRUE(world.play(100));
    for (int i = 0; i < 200 && world.status().running; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_EQ(world.status().pacing_error, "PARTICIPANT_CONFIG");
    basalt::common::AppConfig config;
    basalt::server::HttpServer server(config, nullptr, &world);
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    for (const auto* path : {"/api/v1/sandbox/worlds/failed-paced", "/api/v1/sandbox/worlds/failed-paced/status"}) {
        const auto response = cli.Get(path);
        EXPECT_TRUE(response);
        if (response) {
            EXPECT_EQ(response->status, 200);
            EXPECT_EQ(Json::parse(response->body).at("clock_mode"), "PAUSED");
            EXPECT_EQ(Json::parse(response->body).at("lifecycle_state"), "PAUSED_ERROR");
        }
    }
    server.stop(); worker.join();
}

TEST_F(HttpServerTest, CompilesPatchedHttpTransportAndRejectsPercentEncodedOriginAuthority) {
    EXPECT_STREQ(CPPHTTPLIB_VERSION, "0.58.0");

    auto cli = client();
    const auto response = cli.Get("/api/v1/health", httplib::Headers{{
        "Origin", "http://localhost%3a" + std::to_string(port)}});
    ASSERT_TRUE(response);
    EXPECT_EQ(response->status, 403);
    EXPECT_EQ(Json::parse(response->body).at("code"), "FORBIDDEN_ORIGIN");
    EXPECT_FALSE(response->has_header("Access-Control-Allow-Origin"));
}

TEST_F(HttpServerTest, BrowserSecurityHeadersCoverUiAndApiResponses) {
    auto cli = client();
    const auto verify_headers = [](const auto& response) {
        ASSERT_TRUE(response);
        EXPECT_EQ(response->get_header_value("X-Content-Type-Options"), "nosniff");
        EXPECT_EQ(response->get_header_value("X-Frame-Options"), "DENY");
        EXPECT_EQ(response->get_header_value("Referrer-Policy"), "no-referrer");
        EXPECT_EQ(response->get_header_value("Permissions-Policy"),
                  "camera=(), microphone=(), geolocation=()");
    };
    const auto ui = cli.Get("/");
    const auto api = cli.Get("/api/state");
    const auto legacy_js = cli.Get("/legacy.js");
    const auto legacy_css = cli.Get("/legacy.css");
    verify_headers(ui);
    verify_headers(api);
    ASSERT_TRUE(legacy_js);
    ASSERT_TRUE(legacy_css);
    ASSERT_TRUE(ui);
    ASSERT_TRUE(api);
    EXPECT_EQ(legacy_js->get_header_value("Content-Type"), "text/javascript; charset=utf-8");
    EXPECT_EQ(legacy_css->get_header_value("Content-Type"), "text/css; charset=utf-8");
    EXPECT_FALSE(legacy_js->body.empty());
    EXPECT_FALSE(legacy_css->body.empty());
    EXPECT_NE(legacy_js->body.find("addEventListener"), std::string::npos);
    EXPECT_EQ(legacy_js->body.find("https://"), std::string::npos);
    const auto csp = ui->get_header_value("Content-Security-Policy");
    EXPECT_NE(csp.find("default-src 'self'"), std::string::npos);
    EXPECT_NE(csp.find("script-src 'self'"), std::string::npos);
    EXPECT_NE(csp.find("object-src 'none'"), std::string::npos);
    EXPECT_NE(csp.find("frame-ancestors 'none'"), std::string::npos);
    EXPECT_EQ(csp.find("upgrade-insecure-requests"), std::string::npos);
    if (ui->body.find("CLOB Workbench") != std::string::npos) {
        EXPECT_NE(ui->body.find("href=\"/legacy.css\""), std::string::npos);
        EXPECT_NE(ui->body.find("src=\"/legacy.js\""), std::string::npos);
        EXPECT_EQ(ui->body.find("<script>"), std::string::npos);
        EXPECT_EQ(ui->body.find("cdn.tailwindcss.com"), std::string::npos);
    }
    EXPECT_TRUE(api->get_header_value("Content-Security-Policy").empty());
}

TEST_F(HttpServerTest, RejectsOversizedUriHeadersAndAmbiguousHostOrFraming) {
    const std::string host = "127.0.0.1:" + std::to_string(port);
    const std::string valid = "GET /api/v1/health HTTP/1.1\r\nHost: " + host +
        "\r\nConnection: close\r\n\r\n";
    EXPECT_EQ(send_raw_http_request(port, valid), 200);

    const std::string long_uri = "GET /api/v1/health?x=" + std::string(5000, 'a') +
        " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, long_uri), 200);

    const std::string long_header = "GET /api/v1/health HTTP/1.1\r\nHost: " + host +
        "\r\nX-Bulk: " + std::string(5000, 'a') + "\r\nConnection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, long_header), 200);

    std::string many_headers = "GET /api/v1/health HTTP/1.1\r\nHost: " + host + "\r\n";
    for (int i = 0; i < CPPHTTPLIB_HEADER_MAX_COUNT; ++i) {
        many_headers += "X-" + std::to_string(i) + ": x\r\n";
    }
    many_headers += "Connection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, many_headers), 200);

    const std::string duplicate_host = "GET /api/v1/health HTTP/1.1\r\nHost: " + host +
        "\r\nHost: attacker.example\r\nConnection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, duplicate_host), 200);

    const std::string duplicate_origin = "GET /api/v1/health HTTP/1.1\r\nHost: " + host +
        "\r\nOrigin: http://localhost:" + std::to_string(port) +
        "\r\nOrigin: http://attacker.example\r\nConnection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, duplicate_origin), 200);

    const std::string conflicting_framing = "POST /api/orders HTTP/1.1\r\nHost: " + host +
        "\r\nContent-Type: application/json\r\nContent-Length: 0\r\n"
        "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
    EXPECT_NE(send_raw_http_request(port, conflicting_framing), 200);
}

TEST_F(HttpServerTest, RejectsForeignHostHeaderAsDnsRebinding) {
    auto cli = client();
    const auto response = cli.Get("/api/state", httplib::Headers{{"Host", "attacker.example:" + std::to_string(port)}});
    ASSERT_TRUE(response);
    EXPECT_EQ(response->status, 403);
    EXPECT_EQ(Json::parse(response->body).at("code"), "FORBIDDEN_HOST");

    const auto root = cli.Get("/", httplib::Headers{{"Host", "attacker.example"}});
    ASSERT_TRUE(root);
    EXPECT_EQ(root->status, 403);
}

TEST_F(HttpServerTest, FramedReadRequestsStillEnforceHostOriginAndInstanceGuards) {
    const auto host = "127.0.0.1:" + std::to_string(port);
    const auto framed = [](const std::string& method, const std::string& path, const std::string& headers) {
        return method + " " + path + " HTTP/1.1\r\n" + headers + "Content-Length: 2\r\nConnection: close\r\n\r\n{}";
    };
    EXPECT_EQ(send_raw_http_request(port, framed("GET", "/api/v1/sandbox/active", "Host: " + host + "\r\n")), 200);
    EXPECT_NE(send_raw_http_request(port, framed("GET", "/api/v1/sandbox/active", "Host: attacker.example\r\n")), 200);
    EXPECT_NE(send_raw_http_request(port, framed("GET", "/", "Host: attacker.example\r\n")), 200);
    EXPECT_NE(send_raw_http_request(port, framed("HEAD", "/api/v1/sandbox/active", "Host: attacker.example\r\n")), 200);
    EXPECT_NE(send_raw_http_request(port, framed("OPTIONS", "/api/v1/sandbox/active", "Host: " + host + "\r\nOrigin: http://evil.example\r\n")), 204);
    EXPECT_NE(send_raw_http_request(port, framed("GET", "/api/v1/sandbox/worlds/test-world/genesis.json", "Host: " + host + "\r\nX-Basalt-Instance: stale\r\n")), 200);
    EXPECT_EQ(send_raw_http_request(port, framed("POST", "/api/v1/not-implemented", "Host: attacker.example\r\nContent-Type: application/json\r\n")), 403);
}

TEST_F(HttpServerTest, RejectsMismatchedOriginOnReadsAndMutations) {
    auto cli = client();
    const httplib::Headers evil{{"Origin", "http://evil.example"}};
    const auto read = cli.Get("/api/state", evil);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->status, 403);
    EXPECT_FALSE(read->has_header("Access-Control-Allow-Origin"));

    const auto before = Json::parse(cli.Get("/api/state")->body).at("market").at("total_orders_submitted");
    const auto write = cli.Post("/api/orders", evil,
                                R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1})", "application/json");
    ASSERT_TRUE(write);
    EXPECT_EQ(write->status, 403);
    const auto after = Json::parse(cli.Get("/api/state")->body).at("market").at("total_orders_submitted");
    EXPECT_EQ(before, after);
}

TEST_F(HttpServerTest, StateChangingRequestsRequireJsonContentType) {
    auto cli = client();
    const auto text = cli.Post("/api/orders", R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1})",
                               "text/plain");
    ASSERT_TRUE(text);
    EXPECT_EQ(text->status, 415);

    const auto reset_form = cli.Post("/api/reset", "seed_demo=true", "application/x-www-form-urlencoded");
    ASSERT_TRUE(reset_form);
    EXPECT_EQ(reset_form->status, 415);

    const auto malformed_type = cli.Post("/api/orders",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1})",
        "application/json; charset=");
    ASSERT_TRUE(malformed_type);
    EXPECT_EQ(malformed_type->status, 415);

    const auto cancel_untyped = cli.Delete("/api/orders/1");
    ASSERT_TRUE(cancel_untyped);
    EXPECT_EQ(cancel_untyped->status, 415);

    const auto json = cli.Post("/api/orders", R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1})",
                               "application/json");
    ASSERT_TRUE(json);
    EXPECT_EQ(json->status, 200);
    const auto order_id = Json::parse(json->body).at("order_id").get<std::uint64_t>();

    const auto cancel = cli.Delete("/api/orders/" + std::to_string(order_id), httplib::Headers{}, "", "application/json");
    ASSERT_TRUE(cancel);
    EXPECT_EQ(cancel->status, 200);
}

TEST_F(HttpServerTest, OrderJsonSchemaRejectsInvalidInputBeforeStateChanges) {
    auto cli = client();
    const auto initial_state = cli.Get("/api/state");
    ASSERT_TRUE(initial_state);
    const auto initial_market = Json::parse(initial_state->body).at("market");
    std::vector<std::string> invalid_bodies{
        "{",
        "[]",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1,"extra":true})",
        R"({"side":"BUY","type":"LIMIT","price":9000})",
        R"({"side":1,"type":"LIMIT","price":9000,"quantity":1})",
        R"({"side":"SHORT","type":"LIMIT","price":9000,"quantity":1})",
        R"({"side":"BUY","type":null,"price":9000,"quantity":1})",
        R"({"side":"BUY","type":"STOP","price":9000,"quantity":1})",
        R"({"side":"BUY","type":"LIMIT","price":9000.5,"quantity":1})",
        R"({"side":"BUY","type":"LIMIT","price":0,"quantity":1})",
        R"({"side":"BUY","type":"LIMIT","price":1000000000001,"quantity":1})",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1.5})",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":-1})",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1000000001})",
        R"({"side":"BUY","type":"LIMIT","quantity":1})",
        R"({"id":-1,"side":"BUY","type":"LIMIT","price":9000,"quantity":1})",
        R"({"side":"BUY","type":"MARKET","price":3,"quantity":1})",
    };
    std::string too_deep = R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1,"extra":)";
    too_deep.append(17, '[');
    too_deep += '0';
    too_deep.append(17, ']');
    too_deep += '}';
    invalid_bodies.push_back(std::move(too_deep));

    for (const auto& body : invalid_bodies) {
        const auto response = cli.Post("/api/orders", body, "application/json");
        ASSERT_TRUE(response) << body;
        EXPECT_EQ(response->status, 400) << body;
        const auto error = Json::parse(response->body);
        EXPECT_EQ(error.at("error"), "request_error");
        EXPECT_TRUE(error.contains("code"));
        EXPECT_FALSE(error.at("message").get<std::string>().empty());
        EXPECT_EQ(response->body.find("type_error"), std::string::npos);
    }

    const auto state = cli.Get("/api/state");
    ASSERT_TRUE(state);
    const auto market = Json::parse(state->body).at("market");
    EXPECT_EQ(market.at("total_orders_submitted"), initial_market.at("total_orders_submitted"));
    EXPECT_EQ(market.at("active_order_count"), initial_market.at("active_order_count"));

    const auto market_order = cli.Post("/api/orders",
        R"({"side":"BUY","type":"MARKET","price":0,"quantity":1})", "application/json");
    ASSERT_TRUE(market_order);
    EXPECT_EQ(market_order->status, 200);
}

TEST_F(HttpServerTest, SimulationAndResetSchemasRejectInvalidValuesWithoutMutation) {
    auto cli = client();
    const auto resting = cli.Post("/api/orders",
        R"({"side":"BUY","type":"LIMIT","price":9000,"quantity":1})", "application/json");
    ASSERT_TRUE(resting);
    ASSERT_EQ(resting->status, 200);
    const auto before_invalid_requests = cli.Get("/api/state");
    ASSERT_TRUE(before_invalid_requests);
    const auto original_order_count = Json::parse(before_invalid_requests->body)
                                          .at("book").at("resting_orders").size();

    for (const char* body : {"[]", "null", R"({"extra":true})", R"({"count":0})",
                             R"({"count":501})", R"({"count":-1})", R"({"count":1.5})",
                             R"({"count":"5"})", R"({"count":null})"}) {
        const auto response = cli.Post("/api/sim/step", body, "application/json");
        ASSERT_TRUE(response) << body;
        EXPECT_EQ(response->status, 400) << body;
    }
    for (const char* body : {"[]", "null", R"({"seed_demo":1})", R"({"seed_demo":null})",
                             R"({"seed_demo":false,"unexpected":true})"}) {
        const auto response = cli.Post("/api/reset", body, "application/json");
        ASSERT_TRUE(response) << body;
        EXPECT_EQ(response->status, 400) << body;
    }
    const auto ignored_delete_body = cli.Delete("/api/orders/1", httplib::Headers{},
                                                 "{}", "application/json");
    ASSERT_TRUE(ignored_delete_body);
    EXPECT_EQ(ignored_delete_body->status, 400);

    const auto state = cli.Get("/api/state");
    ASSERT_TRUE(state);
    const auto book = Json::parse(state->body).at("book");
    EXPECT_EQ(book.at("resting_orders").size(), original_order_count);

    const auto empty_step = cli.Post("/api/sim/step", "", "application/json");
    ASSERT_TRUE(empty_step);
    EXPECT_EQ(empty_step->status, 200);
    EXPECT_EQ(Json::parse(empty_step->body).at("executed"), 1);
    const auto empty_reset = cli.Post("/api/reset", "", "application/json");
    ASSERT_TRUE(empty_reset);
    EXPECT_EQ(empty_reset->status, 200);
}

TEST_F(HttpServerTest, UnsupportedMethodsAndPathVariantsCannotMutateSimulationState) {
    auto cli = client();
    const auto before = cli.Get("/api/state");
    ASSERT_TRUE(before);
    const auto before_market = Json::parse(before->body).at("market");

    const auto post_read = cli.Post("/api/state", "{}", "application/json");
    const auto get_write = cli.Get("/api/reset");
    const auto get_orders = cli.Get("/api/orders");
    const auto put_write = cli.Put("/api/orders", "{}", "application/json");
    const auto patch_read = cli.Patch("/api/state", "{}", "application/json");
    const auto delete_read = cli.Delete("/api/state", httplib::Headers{}, "{}", "application/json");
    const auto trailing_slash = cli.Get("/api/state/");
    const auto options = cli.Options("/api/state");

    for (const auto* response : {&post_read, &get_write, &get_orders, &put_write,
                                 &patch_read, &delete_read, &trailing_slash}) {
        ASSERT_TRUE(*response);
        EXPECT_EQ((*response)->status, 404);
    }
    ASSERT_TRUE(options);
    EXPECT_EQ(options->status, 204);

    const auto after = cli.Get("/api/state");
    ASSERT_TRUE(after);
    const auto after_market = Json::parse(after->body).at("market");
    EXPECT_EQ(after_market.at("total_orders_submitted"), before_market.at("total_orders_submitted"));
    EXPECT_EQ(after_market.at("total_orders_rejected"), before_market.at("total_orders_rejected"));
    EXPECT_EQ(after_market.at("active_order_count"), before_market.at("active_order_count"));
}

TEST_F(HttpServerTest, PreflightAllowsOnlyAllowlistedOrigins) {
    auto cli = client();
    const auto allowed = cli.Options("/api/orders", httplib::Headers{
        {"Origin", origin()}, {"Access-Control-Request-Method", "POST"},
        {"Access-Control-Request-Headers", "content-type"}});
    ASSERT_TRUE(allowed);
    EXPECT_EQ(allowed->status, 204);
    EXPECT_EQ(allowed->get_header_value("Access-Control-Allow-Origin"), origin());
    EXPECT_NE(allowed->get_header_value("Access-Control-Allow-Methods").find("POST"), std::string::npos);
    EXPECT_EQ(allowed->get_header_value("Access-Control-Allow-Headers"),
              "Content-Type, X-Request-ID, Idempotency-Key, X-Basalt-Instance");

    const auto localhost = cli.Options("/api/orders", httplib::Headers{
        {"Origin", "http://localhost:" + std::to_string(port)}, {"Access-Control-Request-Method", "POST"}});
    ASSERT_TRUE(localhost);
    EXPECT_EQ(localhost->status, 204);

    const auto denied = cli.Options("/api/orders", httplib::Headers{
        {"Origin", "http://evil.example"}, {"Access-Control-Request-Method", "POST"}});
    ASSERT_TRUE(denied);
    EXPECT_EQ(denied->status, 403);
    EXPECT_FALSE(denied->has_header("Access-Control-Allow-Origin"));
}

TEST_F(ConfiguredCorsHttpServerTest, AllowsOnlyConfiguredOriginForReadsAndPreflight) {
    auto cli = client();
    const auto allowed = cli.Get("/api/v1/health", httplib::Headers{{"Origin", "http://localhost:5173"}});
    ASSERT_TRUE(allowed);
    EXPECT_EQ(allowed->status, 200);
    EXPECT_EQ(allowed->get_header_value("Access-Control-Allow-Origin"), "http://localhost:5173");

    const auto preflight = cli.Options("/api/v1/orders", httplib::Headers{
        {"Origin", "http://localhost:5173"}, {"Access-Control-Request-Method", "PATCH"},
        {"Access-Control-Request-Headers", "content-type,x-request-id"}});
    ASSERT_TRUE(preflight);
    EXPECT_EQ(preflight->status, 204);
    EXPECT_NE(preflight->get_header_value("Access-Control-Allow-Methods").find("PATCH"), std::string::npos);
    EXPECT_NE(preflight->get_header_value("Access-Control-Allow-Headers").find("X-Request-ID"), std::string::npos);

    const auto denied = cli.Get("/api/v1/health", httplib::Headers{{"Origin", "http://localhost:5174"}});
    ASSERT_TRUE(denied);
    EXPECT_EQ(denied->status, 403);
    EXPECT_FALSE(denied->has_header("Access-Control-Allow-Origin"));
}

TEST_F(HttpServerTest, V1ReadRoutesReturnSchemaVersionedFrontendShapes) {
    auto cli = client();
    const auto health = cli.Get("/api/v1/health");
    ASSERT_TRUE(health);
    ASSERT_EQ(health->status, 200);
    const auto health_json = Json::parse(health->body);
    EXPECT_EQ(health_json.at("schema_version"), 1);
    EXPECT_EQ(health_json.at("state"), "OK");
    EXPECT_FALSE(health_json.at("websocket_available").get<bool>());
    EXPECT_FALSE(health_json.at("paper_trading_writable").get<bool>());
    EXPECT_EQ(health_json.at("historical_bars_available"), true);
    EXPECT_EQ(health_json.at("historical_bar_intervals"), Json::array({"1s", "1m"}));
    for (const auto* field : {"strategy_commands_available", "market_replay_available", "backtests_available"})
        EXPECT_FALSE(health_json.at(field).get<bool>()) << field;

    const auto watch = cli.Get("/api/v1/market/watch");
    ASSERT_TRUE(watch);
    ASSERT_EQ(watch->status, 200);
    const auto instruments = Json::parse(watch->body).at("instruments");
    ASSERT_FALSE(instruments.empty());
    EXPECT_TRUE(instruments.at(0).contains("instrumentId"));
    EXPECT_TRUE(instruments.at(0).contains("lastPrice"));
    EXPECT_TRUE(instruments.at(0).contains("priceUnit"));
    EXPECT_FALSE(instruments.at(0).contains("instrument_id"));

    const auto snapshot = cli.Get("/api/v1/instruments/9001/snapshot?depth=20");
    ASSERT_TRUE(snapshot);
    ASSERT_EQ(snapshot->status, 200);
    const auto snapshot_json = Json::parse(snapshot->body);
    EXPECT_EQ(snapshot_json.at("schema_version"), 1);
    EXPECT_TRUE(snapshot_json.at("book").contains("restingOrders"));
    EXPECT_TRUE(snapshot_json.at("book").contains("bestBid"));
    EXPECT_TRUE(snapshot_json.at("trades").is_array());
    EXPECT_TRUE(snapshot_json.at("activity").is_array());

    const auto metadata = cli.Get("/api/v1/instruments/9001");
    ASSERT_TRUE(metadata);
    ASSERT_EQ(metadata->status, 200);
    EXPECT_TRUE(Json::parse(metadata->body).contains("tickSizeMicro"));

    const auto portfolio = cli.Get("/api/v1/portfolio/1");
    ASSERT_TRUE(portfolio);
    ASSERT_EQ(portfolio->status, 200);
    const auto portfolio_json = Json::parse(portfolio->body);
    EXPECT_TRUE(portfolio_json.contains("cashMicro"));
    EXPECT_TRUE(portfolio_json.contains("realizedPnlMicro"));
    EXPECT_FALSE(portfolio_json.contains("cash_balance_micro"));

    for (const auto& path : {"/api/v1/risk/1", "/api/v1/system/metrics", "/api/v1/trades?limit=10"}) {
        const auto response = cli.Get(path);
        ASSERT_TRUE(response) << path;
        ASSERT_EQ(response->status, 200) << path;
        EXPECT_EQ(Json::parse(response->body).at("schema_version"), 1) << path;
    }
}

TEST(PlatformAvailability, QuoteHistoryRequiresAMountedRunner) {
    basalt::server::HttpServer server;
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    httplib::Client cli("127.0.0.1", server.port());
    const auto health = cli.Get("/api/v1/health");
    const auto history = cli.Get("/api/v1/instruments/9001/bars?interval=1m");
    server.stop();
    worker.join();
    ASSERT_TRUE(health && health->status == 200);
    const auto body = Json::parse(health->body);
    EXPECT_EQ(body.at("historical_bars_available"), false);
    EXPECT_EQ(body.at("historical_bar_intervals"), Json::array());
    ASSERT_TRUE(history);
    EXPECT_EQ(history->status, 503);
    EXPECT_EQ(Json::parse(history->body).at("code"), "PLATFORM_UNAVAILABLE");
}

TEST_F(HttpServerTest, QuoteHistoryReturnsTimestampedPricesWithoutAdvancingTheSession) {
    auto cli = client();
    const auto before = platform->snapshot();
    ASSERT_TRUE(before);
    const auto response = cli.Get("/api/v1/instruments/9001/bars?interval=1m&limit=300");
    ASSERT_TRUE(response);
    ASSERT_EQ(response->status, 200) << response->body;
    const auto history = Json::parse(response->body);
    EXPECT_EQ(history.at("instrumentId"), "9001");
    EXPECT_EQ(history.at("provider"), "SYNTHETIC");
    EXPECT_EQ(history.at("priceUnit"), "MICRO_INR");
    EXPECT_EQ(history.at("basis"), "QUOTE");
    EXPECT_EQ(history.at("interval"), "1m");
    EXPECT_EQ(history.at("as_of_ns"), "1800000012000000000");
    EXPECT_EQ(history.at("bars"), Json::parse(R"([{"open_time_ns":1800000000000000000,
        "open_micro":1008500,"high_micro":1008500,"low_micro":1003500,"close_micro":1008500,
        "quote_count":12,"finalized":false}])"));
    const auto seconds = cli.Get("/api/v1/instruments/9001/bars?limit=2&interval=1s");
    ASSERT_TRUE(seconds && seconds->status == 200);
    const auto tail = Json::parse(seconds->body);
    EXPECT_EQ(tail.at("limited"), true);
    EXPECT_EQ(tail.at("history_truncated"), false);
    ASSERT_EQ(tail.at("bars").size(), 2U);
    EXPECT_EQ(tail.at("bars").at(0).at("open_time_ns"), 1'800'000'011'000'000'000LL);
    EXPECT_EQ(tail.at("bars").at(0).at("finalized"), true);
    EXPECT_EQ(tail.at("bars").at(1).at("finalized"), false);
    const auto idle = cli.Get("/api/v1/instruments/9002/bars?interval=1m");
    ASSERT_TRUE(idle && idle->status == 200);
    const auto empty = Json::parse(idle->body);
    EXPECT_EQ(empty.at("bars"), Json::array());
    EXPECT_TRUE(empty.at("as_of_ns").is_null());
    const auto after = platform->snapshot();
    ASSERT_TRUE(after);
    EXPECT_EQ(before.value().ledger_hash, after.value().ledger_hash);
    EXPECT_EQ(before.value().ticks_processed, after.value().ticks_processed);
}

TEST_F(HttpServerTest, QuoteHistoryRejectsAmbiguousAndUnboundedRequests) {
    auto cli = client();
    for (const auto* suffix : {"0/bars?interval=1m", "bad/bars?interval=1m", "09001/bars?interval=1m",
                               "9001/bars", "9001/bars?interval=5m", "9001/bars?interval=1m&limit=0",
                               "9001/bars?interval=1s&limit=301", "9001/bars?interval=1s&limit=-1",
                               "9001/bars?interval=1m&limit=1.5", "9001/bars?interval=1m&limit=1&limit=1",
                               "9001/bars?interval=1m&interval=1s", "9001/bars?interval=1m&offset=42",
                               "9001/bars?interval=1m&limit=18446744073709551616"}) {
        const auto response = cli.Get(std::string("/api/v1/instruments/") + suffix);
        ASSERT_TRUE(response) << suffix;
        EXPECT_EQ(response->status, 400) << suffix;
        EXPECT_EQ(Json::parse(response->body).at("code"), "INVALID_ARGUMENT") << suffix;
    }
    const auto missing = cli.Get("/api/v1/instruments/9999/bars?interval=1m");
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);
    EXPECT_EQ(Json::parse(missing->body).at("code"), "UNKNOWN_INSTRUMENT");
}

TEST_F(HttpServerTest, SourceInventoryExposesOnlyTheActiveOfflineProvider) {
    auto cli = client();
    const auto response = cli.Get("/api/v1/data-sources");
    ASSERT_TRUE(response && response->status == 200);
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("schema_version"), 1);
    EXPECT_EQ(body.at("providers"), Json::parse(R"([{"id":"SYNTHETIC","name":"SYNTHETIC",
        "source":"SYNTHETIC","state":"CONNECTED","subscriptions":1,"quality":"OK"}])"));
}

TEST_F(HttpServerTest, StrategyInventoryIsReadOnlyAndLeavesThePaperLedgerUntouched) {
    auto cli = client();
    const auto before = platform->snapshot();
    ASSERT_TRUE(before);
    const auto response = cli.Get("/api/v1/strategies");
    ASSERT_TRUE(response && response->status == 200);
    const auto body = Json::parse(response->body);
    EXPECT_EQ(body.at("schema_version"), 1);
    EXPECT_EQ(body.at("strategies"), Json::parse(R"([{"id":"SYNTHETIC_DEMO","name":"Synthetic path demonstration",
        "version":"1.0.0","state":"RUNNING","lastSignal":null,"error":null}])"));
    const auto write = cli.Post("/api/v1/strategies/SYNTHETIC_DEMO/commands", R"({"action":"pause"})", "application/json");
    ASSERT_TRUE(write);
    EXPECT_EQ(write->status, 501);
    const auto after = platform->snapshot();
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value().ticks_processed, before.value().ticks_processed);
    EXPECT_EQ(after.value().ledger_hash, before.value().ledger_hash);
    ASSERT_TRUE(platform->strategy_snapshot());
    EXPECT_EQ(platform->strategy_snapshot()->state, basalt::strategy::LifecycleState::Running);
}

TEST_F(HttpServerTest, PaperWritesAreUnavailableAndNeverRoutedToTheLegacyBook) {
    auto cli = client();
    const auto before = cli.Get("/api/state");
    ASSERT_TRUE(before && before->status == 200);
    const auto create = cli.Post("/api/v1/orders", R"({"side":"BUY","type":"LIMIT","quantity":1,"price":10})", "application/json");
    const auto cancel = cli.Delete("/api/v1/orders/1", httplib::Headers{{"Content-Type", "application/json"}});
    const auto stop = cli.Post("/api/v1/kill-switch", "{}", "application/json");
    for (const auto* result : {&create, &cancel, &stop}) {
        ASSERT_TRUE(*result);
        EXPECT_EQ((*result)->status, 501);
        EXPECT_EQ(Json::parse((*result)->body).at("code"), "NOT_IMPLEMENTED");
    }
    const auto after = cli.Get("/api/state");
    ASSERT_TRUE(after && after->status == 200);
    EXPECT_EQ(Json::parse(before->body).at("book"), Json::parse(after->body).at("book"));
}

TEST_F(HttpServerTest, V1ValidationUnsupportedRoutesAndPayloadLimitAreStructured) {
    auto cli = client();
    for (const auto& path : {"/api/v1/instruments/9001/snapshot?depth=0",
                             "/api/v1/instruments/9001/snapshot?depth=201",
                             "/api/v1/instruments/not-an-id"}) {
        const auto response = cli.Get(path);
        ASSERT_TRUE(response) << path;
        EXPECT_EQ(response->status, 400) << path;
        EXPECT_EQ(Json::parse(response->body).at("schema_version"), 1) << path;
    }

    const auto unsupported = cli.Get("/api/v1/backtests/abc");
    ASSERT_TRUE(unsupported);
    EXPECT_EQ(unsupported->status, 501);
    EXPECT_EQ(Json::parse(unsupported->body).at("code"), "NOT_IMPLEMENTED");

    const auto stream = cli.Get("/api/v1/stream");
    ASSERT_TRUE(stream);
    EXPECT_EQ(stream->status, 501);
    EXPECT_EQ(Json::parse(stream->body).at("code"), "STREAM_UNAVAILABLE");

    const auto malformed = cli.Post("/api/orders", "{", "application/json");
    ASSERT_TRUE(malformed);
    EXPECT_EQ(malformed->status, 400);

    const std::string oversized(70U * 1024U, 'x');
    const auto too_large = cli.Post("/api/orders", oversized, "application/json");
    ASSERT_TRUE(too_large);
    EXPECT_EQ(too_large->status, 413);
}

TEST_F(HttpServerTest, BenchmarkRejectsOrderCountsAboveTheMcpCap) {
    auto cli = client();
    for (const char* body : {R"({"order_count":10001})", R"({"order_count":0})",
                             R"({"order_count":-5})", R"({"order_count":1000000})",
                             R"({"order_count":"100"})"}) {
        const auto response = cli.Post("/api/benchmark", body, "application/json");
        ASSERT_TRUE(response) << body;
        EXPECT_EQ(response->status, 400) << body;
    }
    const auto valid = cli.Post("/api/benchmark",
                                R"({"profile":"BALANCED","order_count":100,"compare_baseline":false})",
                                "application/json");
    ASSERT_TRUE(valid);
    EXPECT_EQ(valid->status, 200);
    const auto results = Json::parse(valid->body).at("results");
    ASSERT_FALSE(results.empty());
    EXPECT_EQ(results.at(0).at("orders_processed"), 100);
}

TEST_F(HttpServerTest, BenchmarkReportsBackpressureSeparatelyFromAttemptedThroughput) {
    auto cli = client();
    for (const auto* profile : {"MARKET_DATA_BURST", "SLOW_CONSUMER"}) {
        const auto body = Json{{"profile", profile}, {"order_count", 100}, {"compare_baseline", true}};
        const auto response = cli.Post("/api/benchmark", body.dump(), "application/json");
        ASSERT_TRUE(response);
        ASSERT_EQ(response->status, 200) << response->body;
        const auto results = Json::parse(response->body).at("results");
        ASSERT_EQ(results.size(), 1U);
        const auto& row = results.at(0);
        const int accepted = std::string_view(profile) == "SLOW_CONSUMER" ? 64 : 100;
        EXPECT_EQ(row.at("orders_processed"), 100);
        EXPECT_EQ(row.at("events_accepted"), accepted);
        EXPECT_EQ(row.at("events_dropped"), 100 - accepted);
        EXPECT_EQ(row.at("queue_high_water"), accepted);
    }
}

TEST_F(HttpServerTest, BenchmarkSchemaRejectsUnknownFieldsAndBadValuesBeforeAdmission) {
    auto cli = client();
    std::vector<std::string> invalid_bodies{
        "[]",
        R"({"unknown":true})",
        R"({"profile":4})",
        R"({"profile":"NOT_A_PROFILE"})",
        R"({"order_count":-1})",
        R"({"order_count":1.25})",
        R"({"order_count":"10"})",
        R"({"order_count":null})",
        R"({"compare_baseline":"false"})",
    };
    std::string too_deep = R"({"unexpected":)";
    too_deep.append(17, '{');
    too_deep += '"';
    too_deep += "x";
    too_deep += '\"';
    too_deep += ':';
    too_deep += '1';
    too_deep.append(17, '}');
    too_deep += '}';
    invalid_bodies.push_back(std::move(too_deep));

    for (const auto& body : invalid_bodies) {
        const auto response = cli.Post("/api/benchmark", body, "application/json");
        ASSERT_TRUE(response) << body;
        EXPECT_EQ(response->status, 400) << body;
        const auto error = Json::parse(response->body);
        EXPECT_TRUE(error.contains("code"));
        EXPECT_EQ(response->body.find("exception"), std::string::npos);
    }

    const auto valid = cli.Post("/api/benchmark",
        R"({"profile":"BALANCED","order_count":1,"compare_baseline":false})",
        "application/json");
    ASSERT_TRUE(valid);
    EXPECT_EQ(valid->status, 200) << valid->body;
}

TEST_F(HttpServerTest, ChronosExecutesAndResumesWithoutTouchingSandbox) {
    auto cli = client();
    const auto initial = sandbox->status().revision;
    const auto path = "/api/v1/research/chronos/run";
    auto spec = Json::parse(R"({"schema":1,"until_ns":"20","trace_limit":20,
        "config":{"version":1,"population":24,"autonomous":false,"defaults":{"report":"5"},
        "commands":[{"actor":1,"order":1,"action":"sell","price":50,"quantity":2,"send_ns":"2"},
                    {"actor":13,"order":2,"action":"buy","price":51,"quantity":1,"send_ns":"3"}]}})");
    const auto full = cli.Post(path, spec.dump(), "application/json");
    ASSERT_TRUE(full);
    ASSERT_EQ(full->status, 200) << full->body;
    EXPECT_EQ(full->get_header_value("Cache-Control"), "no-store");
    const auto result = Json::parse(full->body);
    const auto& inspection = result.at("inspection");
    EXPECT_EQ(inspection.at("markets").size(), 12U);
    EXPECT_EQ(inspection.at("actors").size(), 24U);
    EXPECT_EQ(inspection.at("fills").at(0).at("buyer"), 13);
    EXPECT_EQ(inspection.at("orders").at(0).at("remaining"), 1);
    const auto& ledger = inspection.at("ledger");
    EXPECT_EQ(ledger.at("issued"),1980000);
    EXPECT_EQ(ledger.at("investors").at("held"),1000000);
    EXPECT_EQ(ledger.at("investors").at("reserved"),0);
    EXPECT_EQ(ledger.at("reservations"),1);
    EXPECT_EQ(ledger.at("assets").at(0).at("reserved"),1);
    EXPECT_EQ(ledger.at("assets").at(0).at("held"),1980);
    const auto& buyer_now = inspection.at("actors").at(12);
    const auto& seller_now = inspection.at("actors").at(0);
    EXPECT_EQ(buyer_now.at("cash").get<int>(),buyer_now.at("opening").get<int>() - 50);
    EXPECT_EQ(seller_now.at("cash").get<int>(),seller_now.at("opening").get<int>() + 50);
    spec["until_ns"] = "3";
    const auto cut = cli.Post(path, spec.dump(), "application/json");
    ASSERT_TRUE(cut);
    const auto prefix = Json::parse(cut->body);
    const auto& seller = prefix.at("inspection").at("actors").at(0);
    EXPECT_EQ(seller.at("reserved_assets"), 1);
    EXPECT_EQ(seller.at("local").at("balance").at("reserved_assets"), 0);
    Json resume{{"schema",1},{"until_ns","20"},{"resume",prefix.at("checkpoint")}};
    const auto end = cli.Post(path, resume.dump(), "application/json");
    ASSERT_TRUE(end);
    EXPECT_EQ(Json::parse(end->body).at("checkpoint"), result.at("checkpoint"));
    EXPECT_EQ(sandbox->status().revision, initial);
}

TEST_F(HttpServerTest, ChronosActorSamplesAndBarsMatchPlaybackAndRejectInvalidTargets) {
    auto cli = client();
    const auto path = "/api/v1/research/chronos/run";
    auto body = Json::parse(R"({"schema":1,"until_ns":"40","max_events":100,"track_actor":1,
      "config":{"version":1,"population":24,"autonomous":false,"commands":[
        {"actor":1,"action":"sell","price":45,"quantity":1,"order":1,"send_ns":"2"},
        {"actor":13,"action":"buy","price":45,"quantity":1,"order":2,"send_ns":"8"}]}})");
    const auto run = cli.Post(path,body.dump(),"application/json");
    ASSERT_TRUE(run);
    ASSERT_EQ(run->status,200) << run->body;
    const auto data = Json::parse(run->body);
    const auto& inspection = data.at("inspection");
    const auto& series = inspection.at("path");
    ASSERT_GE(series.size(),2U);
    EXPECT_EQ(series.front().at("revision"),0);
    EXPECT_EQ(series.back().at("revision"),data.at("checkpoint").at("events"));
    EXPECT_EQ(series.back().at("cash"),inspection.at("actors").at(0).at("cash"));
    EXPECT_EQ(inspection.at("actors").at(0).at("positions").size(),12U);
    EXPECT_EQ(inspection.at("markets").at(0).at("candles").at(0).at("open"),45);
    body.erase("track_actor");
    body["pause_on"]="trade";
    const auto cut = cli.Post(path,body.dump(),"application/json");
    ASSERT_TRUE(cut);
    const auto paused = Json::parse(cut->body);
    EXPECT_TRUE(paused.at("paused"));
    EXPECT_EQ(inspection.at("fills").at(0).at("revision"),paused.at("checkpoint").at("events"));
    EXPECT_EQ(inspection.at("fills").at(0).at("aggressor"),"buy");
    EXPECT_LT(paused.at("checkpoint").at("events"),data.at("checkpoint").at("events"));
    body["track_actor"]=25;
    const auto bad = cli.Post(path,body.dump(),"application/json");
    ASSERT_TRUE(bad);
    EXPECT_EQ(bad->status,422);
}

TEST_F(HttpServerTest, ChronosConservesCashAndEveryShareAcrossAnOperatingClose) {
    auto cli = client();
    const auto result = cli.Post("/api/v1/research/chronos/run",
        R"({"schema":1,"until_ns":"30000000001","config":{"version":1,"population":24,"autonomous":false,
          "commands":[{"actor":2,"order":5,"action":"buy","price":40,"quantity":2,"send_ns":"2"}]}})",
        "application/json");
    ASSERT_TRUE(result);
    ASSERT_EQ(result->status,200) << result->body;
    const auto inspection = Json::parse(result->body).at("inspection");
    const auto& ledger = inspection.at("ledger");
    EXPECT_EQ(ledger.at("investors").at("reserved"),80);
    EXPECT_EQ(ledger.at("reservations"),inspection.at("working"));
    ASSERT_EQ(ledger.at("assets").size(),12U);
    for (const auto& row : ledger.at("assets")) EXPECT_EQ(row.at("issued"),row.at("held"));
    ASSERT_EQ(ledger.at("treasuries").size(),12U);
    ASSERT_EQ(inspection.at("reports").size(),12U);
    int treasury = 0, before = 0, after = 0;
    for (const auto& firm : ledger.at("treasuries")) treasury += firm.at("held").get<int>();
    EXPECT_EQ(treasury,ledger.at("firms").at("held"));
    for (const auto* key : {"investors","household","firms"}) {
        before += ledger.at(key).at("opening").get<int>();
        after += ledger.at(key).at("held").get<int>();
    }
    EXPECT_NE(ledger.at("household").at("held"),ledger.at("household").at("opening"));
    EXPECT_EQ(before,ledger.at("issued"));
    EXPECT_EQ(before,after);
}

TEST_F(HttpServerTest, ChronosLookupLinksOrdersToCausalEventsWithoutChangingTheRun) {
    auto cli = client();
    auto request = Json::parse(R"({"schema":1,"until_ns":"40","trace_limit":0,
      "config":{"version":1,"population":24,"autonomous":false,"commands":[
        {"actor":1,"action":"sell","price":45,"quantity":1,"order":1,"send_ns":"2"},
        {"actor":13,"action":"buy","price":45,"quantity":1,"order":2,"send_ns":"8"}]}})");
    const auto run = [&]() {
        auto response = cli.Post("/api/v1/research/chronos/run",request.dump(),"application/json");
        if (!response || response->status != 200) throw std::runtime_error("lookup failed");
        return Json::parse(response->body);
    };
    const auto original = run();
    EXPECT_FALSE(original.at("inspection").contains("lookup"));
    request["lookup"] = {{"by","order"},{"id","2"}};
    const auto result = run();
    EXPECT_EQ(result.at("checkpoint"),original.at("checkpoint"));
    EXPECT_TRUE(result.at("trace").empty());
    const auto& hits = result.at("inspection").at("lookup").at("hits");
    ASSERT_GE(hits.size(),5U);
    EXPECT_EQ(hits.at(0).at("phase"),"send");
    EXPECT_EQ(hits.at(3).at("phase"),"settle");
    EXPECT_EQ(hits.at(3).at("revision"),result.at("inspection").at("fills").at(0).at("revision"));
    request["lookup"]["after"] = hits.at(2).at("revision");
    EXPECT_EQ(run().at("inspection").at("lookup").at("hits").at(0),hits.at(3));
    request["lookup"] = {{"by","event"},{"id",hits.at(3).at("parent").dump()}};
    EXPECT_EQ(run().at("inspection").at("lookup").at("hits"),Json::array({hits.at(2)}));
    request["lookup"]["by"] = "parent";
    EXPECT_EQ(run().at("inspection").at("lookup").at("hits").at(0),hits.at(3));
    request["lookup"] = {{"by","order"},{"id","18446744073709551615"}};
    EXPECT_EQ(run().at("inspection").at("lookup").at("count"),0);
}

TEST_F(HttpServerTest, ChronosRejectsForeignOriginsUnsafeNumbersAndOversizedInputs) {
    auto cli = client();
    const auto path = "/api/v1/research/chronos/run";
    const std::string valid = R"({"schema":1,"until_ns":"10","config":{"version":1}})";
    const auto foreign = cli.Post(path, {{"Origin","https://example.invalid"}}, valid, "application/json");
    ASSERT_TRUE(foreign);
    EXPECT_EQ(foreign->status, 403);
    const auto plain = cli.Post(path, valid, "text/plain");
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain->status, 415);
    for (const auto* body : {R"({"schema":1,"until_ns":"10","config":{"version":1,"population":257}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1,"tie_seed":9007199254740992}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"trace_limit":1025})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"lookup":{"by":"order","id":"18446744073709551616"}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"lookup":{"by":"entity","id":"1"}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"lookup":{"by":"event","id":"01"}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"lookup":{"by":"event","id":"2","after":100001}})",
                             R"({"schema":1,"until_ns":"10","config":{"version":1},"lookup":{"by":"event","id":"2"},"pause_on":"trade"})",
                             R"({"schema":1,"schema":1,"until_ns":"10","config":{"version":1}})"}) {
        const auto bad = cli.Post(path, std::string(body), "application/json");
        ASSERT_TRUE(bad);
        EXPECT_EQ(bad->status, 422) << bad->body;
        EXPECT_FALSE(Json::parse(bad->body).contains("checkpoint"));
    }
}

TEST_F(HttpServerTest, BenchmarkRequestsAreRateLimitedAfterInputValidation) {
    EXPECT_EQ(CPPHTTPLIB_REQUEST_URI_MAX_LENGTH, 4096);
    EXPECT_EQ(CPPHTTPLIB_HEADER_MAX_LENGTH, 4096);
    EXPECT_EQ(CPPHTTPLIB_HEADER_MAX_COUNT, 64);

    auto cli = client();
    const std::string body = R"({"order_count":1,"compare_baseline":false})";
    for (std::size_t i = 0; i < basalt::server::MAX_HTTP_BENCHMARK_REQUESTS_PER_MINUTE; ++i) {
        const auto response = cli.Post("/api/benchmark", body, "application/json");
        ASSERT_TRUE(response) << "benchmark request " << i;
        EXPECT_EQ(response->status, 200) << response->body;
    }

    const auto limited = cli.Post("/api/benchmark", body, "application/json");
    ASSERT_TRUE(limited);
    EXPECT_EQ(limited->status, 429);
    EXPECT_EQ(limited->get_header_value("Retry-After"), "60");
    EXPECT_EQ(Json::parse(limited->body).at("code"), "RATE_LIMITED");
}

TEST(HttpValidationTest, ValidatesAlreadyParsedObjectsAndRejectsNonHexChunks) {
    const std::string hash(64, 'a');
    Json valid_chunk{{"sha256", hash}, {"total", 2}, {"offset", 0}, {"hex", "0a0f"}};
    EXPECT_TRUE(basalt::server::detail::validate_mutation_object(
        valid_chunk, basalt::server::detail::MutationBodySchema::SandboxImportChunk));

    Json upper_hex{{"sha256", hash}, {"total", 2}, {"offset", 0}, {"hex", "0A0F"}};
    const auto rejected_upper = basalt::server::detail::validate_mutation_object(
        upper_hex, basalt::server::detail::MutationBodySchema::SandboxImportChunk);
    EXPECT_FALSE(rejected_upper);
    EXPECT_STREQ(rejected_upper.code, "INVALID_FIELD");

    Json non_hex{{"sha256", hash}, {"total", 2}, {"offset", 0}, {"hex", "zz"}};
    const auto rejected_non_hex = basalt::server::detail::validate_mutation_object(
        non_hex, basalt::server::detail::MutationBodySchema::SandboxImportChunk);
    EXPECT_FALSE(rejected_non_hex);
    EXPECT_STREQ(rejected_non_hex.code, "INVALID_FIELD");

    const auto duplicate = basalt::server::detail::parse_json_object(R"({"a":1,"a":2,"b":3})");
    EXPECT_FALSE(duplicate);
    EXPECT_STREQ(duplicate.code, "DUPLICATE_FIELD");
}

TEST(RequestGuardTest, Port80OriginAllowsOmittedDefaultPort) {
    EXPECT_TRUE(basalt::server::is_allowed_origin("http://127.0.0.1", 80));
    EXPECT_TRUE(basalt::server::is_allowed_origin("http://localhost", 80));
    EXPECT_TRUE(basalt::server::is_allowed_origin("http://[::1]", 80));
    EXPECT_FALSE(basalt::server::is_allowed_origin("http://127.0.0.1", 8080));
    EXPECT_FALSE(basalt::server::is_allowed_origin("https://127.0.0.1", 80));
}

TEST_F(HttpServerTest, GenesisImportChunkRejectsNonHexAndDuplicateFields) {
    auto cli = client();
    const std::string hash(64, 'b');
    const auto upper = cli.Post("/api/v1/sandbox/worlds/genesis-import/chunk",
        Json{{"sha256", hash}, {"total", 2}, {"offset", 0}, {"hex", "ABCD"}}.dump(),
        "application/json");
    ASSERT_TRUE(upper);
    EXPECT_EQ(upper->status, 400);
    EXPECT_EQ(Json::parse(upper->body).at("code"), "INVALID_FIELD");

    const auto dup = cli.Post("/api/v1/sandbox/worlds/genesis-import/chunk",
        R"({"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","total":1,"offset":0,"hex":"61","hex":"62"})",
        "application/json");
    ASSERT_TRUE(dup);
    EXPECT_EQ(dup->status, 400);
    EXPECT_EQ(Json::parse(dup->body).at("code"), "DUPLICATE_FIELD");
}

TEST_F(HttpServerTest, RejectedSandboxMutationDoesNotLeakErrorDetailsOrSkipGuard) {
    auto cli = client();
    const auto bad_origin = cli.Post("/api/v1/sandbox/worlds/test-world/step",
        httplib::Headers{{"Origin", "http://evil.example"}}, "{}", "application/json");
    ASSERT_TRUE(bad_origin);
    EXPECT_EQ(bad_origin->status, 403);
    EXPECT_EQ(Json::parse(bad_origin->body).at("code"), "FORBIDDEN_ORIGIN");
    EXPECT_EQ(bad_origin->get_header_value("Vary"), "Origin");

    const auto bad_json = cli.Post("/api/orders", "{bad", "application/json");
    ASSERT_TRUE(bad_json);
    EXPECT_EQ(bad_json->status, 400);
    EXPECT_EQ(bad_json->get_header_value("Vary"), "Origin");
}

TEST(OperatingSnapshotTest, HandlesEmptyReportsAndEarlyVirtualTimeSafely) {
    auto fallback = basalt::economy::WorldRuntime(
        basalt::economy::World::create(basalt::economy::default_genesis()).value()).snapshot();
    fallback.virtual_time_ns = fallback.genesis.start_time_ns - 5'000'000'000LL;
    fallback.operations.reports.push_back({});
    const auto fallback_projected = basalt::server::operating_snapshot(fallback);
    EXPECT_EQ(fallback_projected.at("step"), 0U);
    EXPECT_TRUE(fallback_projected.at("household_cash").is_null());
    EXPECT_TRUE(fallback_projected.at("history").empty());

    auto genesis = basalt::economy::scenario_genesis("equilibrium");
    ASSERT_TRUE(genesis.has_value());
    auto snapshot = basalt::economy::WorldRuntime(
        basalt::economy::World::create(std::move(*genesis)).value()).snapshot();
    snapshot.virtual_time_ns = snapshot.genesis.start_time_ns - 5'000'000'000LL;
    snapshot.operations.reports.push_back({});
    const auto projected = basalt::server::operating_snapshot(snapshot);
    EXPECT_EQ(projected.at("step"), 0U);
    EXPECT_TRUE(projected.at("household_cash").is_number());
    EXPECT_TRUE(projected.at("history").empty());
}

TEST(HttpServerHardeningTest, EnforcesInstanceHeaderOnActiveSandboxRoutesAndSanitizesRequestId) {
    auto created = basalt::economy::World::create(basalt::economy::default_genesis());
    ASSERT_TRUE(created);
    basalt::economy::WorldRuntime runtime(std::move(created.value()));
    basalt::common::AppConfig config;
    config.port = 8080;
    config.bind_address = "127.0.0.1";
    basalt::server::HttpServer server(config, nullptr, &runtime);
    ASSERT_TRUE(server.bind_to_any_port());
    const int port = server.port();
    std::thread thread([&server] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    struct StopGuard {
        basalt::server::HttpServer& s;
        std::thread& t;
        ~StopGuard() { s.stop(); t.join(); }
    } guard{server, thread};

    httplib::Client cli("127.0.0.1", port);
    const auto status = cli.Get("/api/v1/sandbox/active/status");
    ASSERT_TRUE(status);
    ASSERT_EQ(status->status, 200);
    const auto instance = Json::parse(status->body).at("instance_id").get<std::string>();
    const httplib::Headers stale{{"X-Basalt-Instance", std::string(32, '0')}};
    const httplib::Headers valid{{"X-Basalt-Instance", instance}};

    for (const char* path : {"/api/v1/sandbox/active", "/api/v1/sandbox/active/status", "/api/v1/sandbox/active/catalog"}) {
        const auto rejected = cli.Get(path, stale);
        ASSERT_TRUE(rejected) << path;
        EXPECT_EQ(rejected->status, 409) << path;
        EXPECT_EQ(Json::parse(rejected->body).at("code"), "SANDBOX_INSTANCE_CHANGED") << path;

        const auto ok = cli.Get(path, valid);
        ASSERT_TRUE(ok) << path;
        EXPECT_EQ(ok->status, 200) << path;
    }

    const auto bad_utf8 = cli.Get("/api/v1/trades", httplib::Headers{{"X-Request-ID", std::string("\xff\xfe", 2)}});
    ASSERT_TRUE(bad_utf8);
    EXPECT_EQ(bad_utf8->status, 503);
    EXPECT_EQ(Json::parse(bad_utf8->body).at("request_id"), "");

    const auto too_long = cli.Get("/api/v1/trades", httplib::Headers{{"X-Request-ID", std::string(129, 'a')}});
    ASSERT_TRUE(too_long);
    EXPECT_EQ(too_long->status, 503);
    EXPECT_EQ(Json::parse(too_long->body).at("request_id"), "");

    const auto good_id = cli.Get("/api/v1/trades", httplib::Headers{{"X-Request-ID", "req-ok-123"}});
    ASSERT_TRUE(good_id);
    EXPECT_EQ(good_id->status, 503);
    EXPECT_EQ(Json::parse(good_id->body).at("request_id"), "req-ok-123");

    const auto dup_state_depth = cli.Get("/api/state?depth=5&depth=10");
    ASSERT_TRUE(dup_state_depth);
    EXPECT_EQ(dup_state_depth->status, 400);

    const auto dup_snap_depth = cli.Get("/api/v1/instruments/1/snapshot?depth=5&depth=10");
    ASSERT_TRUE(dup_snap_depth);
    EXPECT_EQ(dup_snap_depth->status, 400);

    basalt::platform::PlatformRunner platform;
    ASSERT_TRUE(platform.run(12));
    basalt::server::HttpServer platform_server(config, &platform, &runtime);
    ASSERT_TRUE(platform_server.bind_to_any_port());
    const int pport = platform_server.port();
    std::thread pthread([&platform_server] { static_cast<void>(platform_server.run_bound()); });
    platform_server.wait_until_ready();
    struct PStopGuard {
        basalt::server::HttpServer& s;
        std::thread& t;
        ~PStopGuard() { s.stop(); t.join(); }
    } pguard{platform_server, pthread};
    httplib::Client pcli("127.0.0.1", pport);
    const auto dup_limit = pcli.Get("/api/v1/trades?limit=1&limit=2");
    ASSERT_TRUE(dup_limit);
    EXPECT_EQ(dup_limit->status, 400);
    const auto dup_instrument = pcli.Get("/api/v1/trades?instrument_id=1&instrument_id=2");
    ASSERT_TRUE(dup_instrument);
    EXPECT_EQ(dup_instrument->status, 400);
}

TEST(HttpServerHardeningTest, ResearchImportRejectsDeeplyNestedAndDuplicateManifest) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-manifest-guard-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    struct DirGuard {
        std::filesystem::path p;
        ~DirGuard() { std::error_code ec; std::filesystem::remove_all(p, ec); }
    } dir_guard{dir};

    auto created = basalt::economy::World::create(basalt::economy::default_genesis());
    ASSERT_TRUE(created);
    basalt::economy::WorldRuntime runtime(std::move(created.value()));
    basalt::server::ResearchArchive archive(dir);
    basalt::common::AppConfig config;
    config.port = 8080;
    config.bind_address = "127.0.0.1";
    basalt::server::HttpServer server(config, nullptr, &runtime, &archive);
    ASSERT_TRUE(server.bind_to_any_port());
    const int port = server.port();
    std::thread thread([&server] { static_cast<void>(server.run_bound()); });
    server.wait_until_ready();
    struct StopGuard {
        basalt::server::HttpServer& s;
        std::thread& t;
        ~StopGuard() { s.stop(); t.join(); }
    } guard{server, thread};

    httplib::Client cli("127.0.0.1", port);
    const auto hex = [](std::string_view bytes) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        out.reserve(bytes.size() * 2);
        for (unsigned char ch : bytes) {
            out.push_back(digits[ch >> 4]);
            out.push_back(digits[ch & 0x0f]);
        }
        return out;
    };
    const std::string world_id = runtime.status().world_id;
    const std::string csv = "timestamp_ns,open,high,low,close,volume\n";
    const std::string csv_hash = basalt::persistence::HistoryStore::sha256(csv);
    const std::string out_hash(64, 'a');
    for (const std::string& bad_manifest : {
        std::string(20, '{') + std::string(20, '}'),
        std::string(R"({"dataset":{},"dataset":{"sha256":")" + csv_hash + R"("}})")
    }) {
        const std::string bundle = Json{
            {"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", world_id},
            {"source", "SYNTHETIC_VIRTUAL_TIME"}, {"strategy", "SMA_CROSSOVER"},
            {"execution_model", "NEXT_BAR_OPEN"}, {"price_scale", basalt::common::PRICE_SCALE},
            {"history_truncated", false}, {"instrument_id", 1}, {"world_revision", 0},
            {"dataset_csv", csv}, {"dataset_sha256", csv_hash},
            {"manifest_json", bad_manifest},
            {"manifest_sha256", basalt::persistence::HistoryStore::sha256(bad_manifest)},
            {"output_sha256", out_hash}, {"valid", true},
            {"equity_curve", Json::array()}, {"fills", Json::array()},
            {"signals", Json::array()}, {"metrics", Json::array()}, {"warnings", Json::array()}
        }.dump();
        const std::string chunk_body = Json{
            {"sha256", basalt::persistence::HistoryStore::sha256(bundle)},
            {"total", bundle.size()}, {"offset", 0}, {"hex", hex(bundle)}
        }.dump();
        const auto resp = cli.Post("/api/v1/sandbox/worlds/" + world_id + "/research/import/chunk",
                                   chunk_body, "application/json");
        ASSERT_TRUE(resp);
        EXPECT_EQ(resp->status, 422) << resp->body;
        EXPECT_EQ(Json::parse(resp->body).at("code"), "RESEARCH_REPLAY_INVALID");
    }
}

} // namespace
