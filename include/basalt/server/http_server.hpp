#pragma once

#include "basalt/bench/benchmark_runner.hpp"
#include "basalt/common/config.hpp"
#include "basalt/platform/platform_runner.hpp"
#include "basalt/server/simulation_facade.hpp"
#include "basalt/economy/runtime.hpp"
#include "basalt/server/research_import.hpp"

#include <httplib.h>

#include <cstdint>
#include <atomic>
#include <memory>
#include <map>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace basalt::persistence::detail { class ExclusiveFileLock; }

namespace basalt::server {

class ResearchArchive;

class HttpServer {
public:
    explicit HttpServer(int port = 8080);
    // The optional platform read model is non-owning and must outlive the server.
    explicit HttpServer(const common::AppConfig& config,
                        platform::PlatformRunner* platform_runner = nullptr,
                        economy::SandboxRuntime* sandbox = nullptr,
                        ResearchArchive* research_archive = nullptr);
    ~HttpServer();
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    [[nodiscard]] bool run();
    // Call before serving, with a trusted private directory. Refuses to start
    // discovery if any managed checkpoint cannot be recovered.
    [[nodiscard]] common::Result<void> enable_durable_worlds(const std::filesystem::path& directory);
    // Test/embedding support: bind the configured address to an OS-assigned free
    // port (updating port() and the Host/Origin allowlist), then serve it with
    // run_bound(). Must be called before run_bound() starts on another thread.
    [[nodiscard]] bool bind_to_any_port();
    [[nodiscard]] bool run_bound();
    void wait_until_ready() const;
    void stop() noexcept;
    [[nodiscard]] int port() const noexcept { return port_; }

private:
    friend struct HttpServerTestAccess;
    [[nodiscard]] static std::string make_instance_id();
    int port_;
    const std::string instance_id_{make_instance_id()};
    std::string bind_address_{"127.0.0.1"};
    std::vector<std::string> cors_allowed_origins_{};
    std::chrono::steady_clock::time_point start_time_{std::chrono::steady_clock::now()};
    httplib::Server server_{};
    SimulationFacade simulation_{};
    platform::PlatformRunner* platform_runner_{};
    economy::SandboxRuntime* sandbox_{};
    std::string world_route_id_{};
    struct WorldSelection {
        economy::SandboxRuntime* runtime{};
        std::shared_ptr<economy::SandboxRuntime> owner;
        std::string route;
    };
    mutable std::mutex worlds_mutex_{};
    // Declared before world owners so it is released after their checkpoint locks.
    std::unique_ptr<persistence::detail::ExclusiveFileLock> durable_world_lock_{};
    std::map<std::string, std::shared_ptr<economy::SandboxRuntime>> volatile_worlds_{};
    std::map<std::string, std::shared_ptr<economy::SandboxRuntime>> durable_worlds_{};
    struct ArchivedWorld { std::uint64_t revision{}; std::string checkpoint_sha256; };
    std::map<std::string, ArchivedWorld> archived_worlds_{};
    std::filesystem::path durable_world_directory_{};
    bool world_registry_uncertain_{};
    std::set<std::string> pending_world_ids_{};
    std::set<std::string> archiving_world_ids_{};
    // Empty in production; copied under worlds_mutex_ and invoked without it.
    std::function<void(const std::string&)> after_world_reservation_for_test_{};
    std::set<std::string> archive_export_ids_{};
    std::set<std::string> retired_world_ids_{};
    [[nodiscard]] WorldSelection select_world(const std::string& route) const;
    ResearchArchive* research_archive_{};
    ResearchImportBuffer research_import_{};
    ResearchImportBuffer history_import_{};
    ResearchImportBuffer genesis_import_{};
    std::mutex genesis_import_mutex_{};
    std::map<std::string, std::chrono::steady_clock::time_point> revoked_genesis_transfers_{};
    bench::BenchmarkRunner benchmark_runner_{};
    mutable std::mutex simulation_rng_mutex_{};
    std::mt19937_64 simulation_rng_{42};
    std::mutex benchmark_rate_mutex_{};
    std::mutex chronos_mutex_{};
    std::deque<std::chrono::steady_clock::time_point> chronos_requests_{};
    std::mutex sandbox_research_mutex_{};
    std::mutex research_import_request_mutex_{};
    std::mutex history_import_request_mutex_{};
    std::shared_ptr<std::atomic_bool> checkpoint_export_busy_{std::make_shared<std::atomic_bool>(false)};
    std::deque<std::chrono::steady_clock::time_point> benchmark_request_times_{};

    void register_routes();
    void register_chronos_routes();
    void register_world_registry_routes();
    void register_world_creation_routes();
    void register_research_archive_routes();
    void register_sandbox_observation_routes();
    void register_sandbox_history_routes();
    void register_sandbox_export_routes();
    void register_sandbox_snapshot_routes();
    void register_sandbox_command_routes();
    void configure_request_guards();
    void register_ui_routes();
    void register_platform_routes();
    void register_legacy_routes();
    void register_benchmark_routes();
    void register_unsupported_v1_routes();
    [[nodiscard]] bool matches_world(const std::string& requested, const std::string& actual) const noexcept;
    bool guard_request(const httplib::Request& request, httplib::Response& response) const;
    [[nodiscard]] bool admit_benchmark_request();
    [[nodiscard]] static std::string ui_html();
};

} // namespace basalt::server
