#include "basalt/server/mcp_server.hpp"
#include "basalt/persistence/event_log.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>

namespace {

using Json = nlohmann::json;
using basalt::server::McpServer;

Json bars() {
    return Json::array({
        Json{{"open_micro", 10}, {"high_micro", 10}, {"low_micro", 10}, {"close_micro", 10}, {"volume", 100}},
        Json{{"open_micro", 10}, {"high_micro", 10}, {"low_micro", 10}, {"close_micro", 10}, {"volume", 100}},
        Json{{"open_micro", 20}, {"high_micro", 20}, {"low_micro", 20}, {"close_micro", 20}, {"volume", 100}},
        Json{{"open_micro", 21}, {"high_micro", 23}, {"low_micro", 20}, {"close_micro", 22}, {"volume", 100}}
    });
}

class McpTest : public testing::Test {
protected:
    std::filesystem::path directory;
    std::filesystem::path audit_path;
    std::filesystem::path kill_path;
    std::unique_ptr<McpServer> server;
    std::int64_t now_ns{1'800'000'000'000'000'000LL};

    void SetUp() override {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::temp_directory_path() / ("basalt-mcp-tests-" + std::to_string(unique));
        std::filesystem::create_directories(directory);
        audit_path = directory / "mcp_audit.jsonl";
        kill_path = directory / "mcp_killswitch.blog";
        server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; });
    }

    void TearDown() override {
        server.reset();
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    }

    Json send(const Json& request) {
        const auto response = server->process_line(request.dump());
        if (response.empty()) return Json();
        return Json::parse(response);
    }

    void initialize() {
        const auto response = send({{"jsonrpc", "2.0"}, {"id", "init"}, {"method", "initialize"},
            {"params", {{"protocolVersion", "2025-11-25"}, {"capabilities", Json::object()},
                         {"clientInfo", {{"name", "mcp-tests"}, {"version", "1"}}}}}});
        ASSERT_TRUE(response.contains("result"));
        ASSERT_EQ(response["result"]["protocolVersion"], "2025-11-25");
        EXPECT_NE(response["result"]["instructions"].get<std::string>().find("not connected to the active Sandbox"), std::string::npos);
        EXPECT_EQ(send({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}), Json());
    }

    Json call(const std::string& id, const std::string& tool, Json args = Json::object()) {
        return send({{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"},
            {"params", {{"name", tool}, {"arguments", std::move(args)}}}});
    }

    static bool is_tool_error(const Json& response) {
        return response.contains("result") && response["result"].value("isError", false);
    }
};

TEST_F(McpTest, RejectsDuplicateKeysAndExcessiveNestingWithoutExecuting) {
    initialize();
    const auto duplicate = Json::parse(server->process_line(R"({"jsonrpc":"2.0","id":1,"method":"ping","m\u0065thod":"shutdown"})"));
    EXPECT_EQ(duplicate.at("error").at("code"), -32600);
    const auto nested = std::string(R"({"jsonrpc":"2.0","id":2,"method":"ping","params":)") + std::string(33, '[') + "0" + std::string(33, ']') + "}";
    const auto too_deep = Json::parse(server->process_line(nested));
    EXPECT_EQ(too_deep.at("error").at("code"), -32600);
    const auto nested_duplicate = Json::parse(server->process_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"get_system_health","arguments":{"x":1,"x":2}}})"));
    EXPECT_EQ(nested_duplicate.at("error").at("code"), -32600);
    const auto valid = send({{"jsonrpc", "2.0"}, {"id", 4}, {"method", "ping"}, {"params", {{"text", std::string(100, '[')}}}});
    EXPECT_TRUE(valid.contains("result"));
    const auto boundary = std::string(R"({"jsonrpc":"2.0","id":5,"method":"ping","params":)") + std::string(31, '[') + "0" + std::string(31, ']') + "}";
    EXPECT_TRUE(Json::parse(server->process_line(boundary)).contains("result"));
}

TEST_F(McpTest, NegotiatesLifecycleAndDiscoversClosedTools) {
    auto before_initialize = send({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}});
    ASSERT_TRUE(before_initialize.contains("error"));
    EXPECT_EQ(before_initialize["error"]["code"], -32002);

    initialize();
    const auto response = send({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    ASSERT_TRUE(response.contains("result"));
    const auto& tools = response["result"]["tools"];
    ASSERT_EQ(tools.size(), 25U);
    EXPECT_EQ(tools.front()["name"], "get_system_health");
    EXPECT_EQ(tools.back()["name"], "trigger_kill_switch");
    for (const auto& tool : tools) {
        EXPECT_EQ(tool["inputSchema"]["additionalProperties"], false);
        EXPECT_TRUE(tool["annotations"].contains("readOnlyHint"));
        EXPECT_FALSE(tool["annotations"]["openWorldHint"].get<bool>());
    }
    auto unsupported = send({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "initialize"},
        {"params", {{"protocolVersion", "2099-01-01"}}}});
    EXPECT_TRUE(unsupported.contains("error"));
    EXPECT_EQ(unsupported["error"]["code"], -32602);
}

TEST_F(McpTest, SandboxReadsRequireExplicitLoopbackConfigurationAndSafeIdentifiers) {
    initialize();
    const auto unavailable = call("unconfigured", "get_sandbox_status");
    ASSERT_TRUE(is_tool_error(unavailable));
    EXPECT_EQ(unavailable["result"]["structuredContent"]["error"]["code"], "SANDBOX_NOT_CONFIGURED");
    server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; }, 1);
    const auto init = send({{"jsonrpc", "2.0"}, {"id", "init2"}, {"method", "initialize"},
        {"params", {{"protocolVersion", "2025-11-25"}}}});
    ASSERT_TRUE(init.contains("result"));
    EXPECT_NE(init["result"]["instructions"].get<std::string>().find("loopback"), std::string::npos);
    const auto invalid = call("bad-route", "get_sandbox_market", {{"world_route_id", "../other"},
        {"instance_id", std::string(32, 'a')}, {"instrument_id", 1}});
    ASSERT_TRUE(is_tool_error(invalid));
    EXPECT_EQ(invalid["result"]["structuredContent"]["error"]["code"], "INVALID_SANDBOX_ID");
    const auto bad_instance = call("bad-instance", "get_sandbox_account", {{"world_route_id", "world"},
        {"instance_id", std::string(31, 'a') + "G"}, {"participant_id", 1}});
    ASSERT_TRUE(is_tool_error(bad_instance));
    EXPECT_EQ(bad_instance["result"]["structuredContent"]["error"]["code"], "INVALID_SANDBOX_ID");
    const auto bad_cursor = call("bad-cursor", "list_sandbox_participants", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"after", "18446744073709551616"}});
    ASSERT_TRUE(is_tool_error(bad_cursor));
    EXPECT_EQ(bad_cursor["result"]["structuredContent"]["error"]["code"], "INVALID_ARGUMENT");
    const auto bad_id = call("bad-id", "get_sandbox_account", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"participant_id", "18446744073709551616"}});
    ASSERT_TRUE(is_tool_error(bad_id));
    EXPECT_EQ(bad_id["result"]["structuredContent"]["error"]["code"], "ARGUMENT_RANGE");
    const auto bad_revision = call("bad-revision", "step_sandbox", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"expected_revision", -1}});
    ASSERT_TRUE(is_tool_error(bad_revision));
    EXPECT_EQ(bad_revision["result"]["structuredContent"]["error"]["code"], "ARGUMENT_RANGE");
    const auto killed = call("kill", "trigger_kill_switch", {{"scope", "global"}, {"reason", "test"}});
    ASSERT_FALSE(is_tool_error(killed));
    const auto step = call("step", "step_sandbox", {{"world_route_id", "world"}, {"instance_id", std::string(32, 'a')}});
    ASSERT_TRUE(is_tool_error(step));
    EXPECT_EQ(step["result"]["structuredContent"]["error"]["code"], "KILL_SWITCH_ACTIVE");
    const auto blocked_order = call("blocked-order", "submit_sandbox_order", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"participant_id", 1}, {"order_id", 42}, {"instrument_id", 1},
        {"side", "BUY"}, {"type", "LIMIT"}, {"price", 10}, {"quantity", 1}});
    ASSERT_TRUE(is_tool_error(blocked_order));
    EXPECT_EQ(blocked_order["result"]["structuredContent"]["error"]["code"], "KILL_SWITCH_ACTIVE");
}

TEST_F(McpTest, ReadToolsReturnRealSimulationStateAndTruthfulUnavailableServices) {
    initialize();
    auto health = call("health", "get_system_health");
    ASSERT_FALSE(is_tool_error(health));
    EXPECT_EQ(health["result"]["structuredContent"]["mode"], "simulation_only");
    EXPECT_FALSE(health["result"]["structuredContent"]["live_execution_enabled"].get<bool>());
    EXPECT_EQ(health["result"]["structuredContent"]["environment"], "MCP_ISOLATED_SIMULATION");
    EXPECT_FALSE(health["result"]["structuredContent"]["active_sandbox_connected"].get<bool>());

    auto book = call("book", "get_order_book", {{"source", "internal_simulated"}, {"depth", 10}});
    ASSERT_FALSE(is_tool_error(book));
    EXPECT_EQ(book["result"]["structuredContent"]["available"], true);
    EXPECT_FALSE(book["result"]["structuredContent"]["active_sandbox_connected"].get<bool>());
    EXPECT_FALSE(book["result"]["structuredContent"]["book"]["bids"].empty());

    auto watch = call("watch", "get_market_watch", {{"limit", 5}});
    ASSERT_FALSE(is_tool_error(watch));
    EXPECT_EQ(watch["result"]["structuredContent"]["available"], false);
    EXPECT_TRUE(watch["result"]["structuredContent"]["items"].empty());
}

TEST_F(McpTest, AccountKillSwitchAcceptsExactLargeIdentifier) {
    server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; }, 1);
    const auto init = send({{"jsonrpc", "2.0"}, {"id", "init-large"}, {"method", "initialize"},
        {"params", {{"protocolVersion", "2025-11-25"}}}});
    ASSERT_TRUE(init.contains("result"));
    const std::string participant = "9007199254740993";
    const auto kill = call("kill-large", "trigger_kill_switch", {{"scope", "account"}, {"target_id", participant}, {"reason", "test"}});
    ASSERT_FALSE(is_tool_error(kill));
    EXPECT_EQ(kill["result"]["structuredContent"]["target_id_exact"], participant);
    const auto blocked = call("submit-large", "submit_sandbox_order", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"participant_id", participant}, {"order_id", "9007199254740994"},
        {"instrument_id", "9007199254740995"}, {"side", "BUY"}, {"type", "LIMIT"}, {"price", 10}, {"quantity", 1}});
    ASSERT_TRUE(is_tool_error(blocked));
    EXPECT_EQ(blocked["result"]["structuredContent"]["error"]["code"], "KILL_SWITCH_ACTIVE");
    server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; }, 1);
    const auto reinit = send({{"jsonrpc", "2.0"}, {"id", "reinit-large"}, {"method", "initialize"},
        {"params", {{"protocolVersion", "2025-11-25"}}}});
    ASSERT_TRUE(reinit.contains("result"));
    const auto blocked_after_restart = call("submit-large-again", "submit_sandbox_order", {{"world_route_id", "world"},
        {"instance_id", std::string(32, 'a')}, {"participant_id", participant}, {"order_id", "9007199254740994"},
        {"instrument_id", "9007199254740995"}, {"side", "BUY"}, {"type", "LIMIT"}, {"price", 10}, {"quantity", 1}});
    ASSERT_TRUE(is_tool_error(blocked_after_restart));
    EXPECT_EQ(blocked_after_restart["result"]["structuredContent"]["error"]["code"], "KILL_SWITCH_ACTIVE");
}

TEST_F(McpTest, ClosedSchemasAndUnknownToolsFailWithoutEchoingArguments) {
    initialize();
    const std::string secret = "token-value-must-not-leak";
    auto invalid = call("invalid", "get_system_health", {{"unexpected", secret}});
    ASSERT_TRUE(is_tool_error(invalid));
    EXPECT_EQ(invalid["result"]["structuredContent"]["error"]["code"], "UNKNOWN_ARGUMENT");
    EXPECT_EQ(invalid.dump().find(secret), std::string::npos);

    for (const auto& name : {"execute_shell", "read_file", "read_environment", "place_live_order"}) {
        auto unknown = call(std::string("unknown-") + name, name, {{"value", secret}});
        ASSERT_TRUE(is_tool_error(unknown));
        EXPECT_EQ(unknown.dump().find(secret), std::string::npos);
    }
    std::ifstream audit(audit_path, std::ios::binary);
    const std::string records((std::istreambuf_iterator<char>(audit)), std::istreambuf_iterator<char>());
    EXPECT_EQ(records.find(secret), std::string::npos);
    EXPECT_NE(records.find("UNKNOWN_ARGUMENT"), std::string::npos);
    EXPECT_NE(records.find("UNRECOGNIZED"), std::string::npos);
}

TEST_F(McpTest, InlineBacktestUsesBoundedEventsAndReturnsEighteenMetrics) {
    initialize();
    auto response = call("backtest-1", "run_backtest", {{"strategy", "SMA_CROSSOVER"}, {"bars", bars()}});
    ASSERT_FALSE(is_tool_error(response)) << response.dump();
    const auto& result = response["result"]["structuredContent"];
    EXPECT_TRUE(result["valid"].get<bool>());
    EXPECT_EQ(result["bars_supplied"], 4U);
    EXPECT_EQ(result["data_split"], "TEST");
    EXPECT_EQ(result["analytics"].size(), 18U);
    EXPECT_EQ(result["input_sha256"].get<std::string>().size(), 64U);

    auto invalid_bars = bars();
    invalid_bars[0]["high_micro"] = 1;
    auto rejected = call("backtest-2", "run_backtest", {{"strategy", "SMA_CROSSOVER"}, {"bars", invalid_bars}});
    EXPECT_TRUE(is_tool_error(rejected));
}

TEST_F(McpTest, ReplayIsBoundedAndControlledCallsAreIdempotentByRequestId) {
    initialize();
    const Json request{{"jsonrpc", "2.0"}, {"id", "same-id"}, {"method", "tools/call"},
        {"params", {{"name", "run_replay"}, {"arguments", {{"action", "start"}, {"bars", bars()}}}}}};
    const auto first = send(request);
    ASSERT_FALSE(is_tool_error(first)) << first.dump();
    EXPECT_EQ(first["result"]["structuredContent"]["cursor"], 0U);
    EXPECT_EQ(send(request), first);

    auto conflict = request;
    conflict["params"]["arguments"] = {{"action", "step"}, {"steps", 1}};
    auto rejected = send(conflict);
    ASSERT_TRUE(is_tool_error(rejected));
    EXPECT_EQ(rejected["result"]["structuredContent"]["error"]["code"], "IDEMPOTENCY_CONFLICT");

    auto step = call("step-1", "run_replay", {{"action", "step"}, {"steps", 2}});
    ASSERT_FALSE(is_tool_error(step)) << step.dump();
    EXPECT_EQ(step["result"]["structuredContent"]["advanced"], 2U);
    EXPECT_EQ(step["result"]["structuredContent"]["current_sequence"], 2U);
}

TEST_F(McpTest, NamedSuitesAndAllowlistedBenchmarkRunInProcess) {
    initialize();
    auto suite = call("suite", "run_test_suite", {{"suite", "all"}});
    ASSERT_FALSE(is_tool_error(suite)) << suite.dump();
    EXPECT_TRUE(suite["result"]["structuredContent"]["passed"].get<bool>());
    EXPECT_EQ(suite["result"]["structuredContent"]["checks"].size(), 2U);

    auto benchmark = call("bench", "run_benchmark", {{"profile", "BALANCED"}, {"orders", 1},
                                                        {"implementation", "map_list"}});
    ASSERT_FALSE(is_tool_error(benchmark)) << benchmark.dump();
    const auto& results = benchmark["result"]["structuredContent"]["results"];
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0]["orders_processed"], 1U);
    EXPECT_EQ(results[0]["implementation"], "StandardOrderBook (map/list)");

    auto excessive = call("bench-too-large", "run_benchmark", {{"profile", "BALANCED"}, {"orders", 10001}});
    EXPECT_TRUE(is_tool_error(excessive));
}

TEST_F(McpTest, KillSwitchPersistsOnlyRedactedReasonAndRateLimitsAfterFiveCalls) {
    initialize();
    const std::string secret = "private-incident-credential-123";
    for (std::uint64_t i = 1; i <= 5; ++i) {
        auto response = call("kill-" + std::to_string(i), "trigger_kill_switch",
            {{"scope", "account"}, {"target_id", i}, {"reason", secret}});
        ASSERT_FALSE(is_tool_error(response)) << response.dump();
        EXPECT_EQ(response["result"]["structuredContent"]["reason"], "[REDACTED]");
        EXPECT_EQ(response.dump().find(secret), std::string::npos);
    }
    auto limited = call("kill-6", "trigger_kill_switch",
        {{"scope", "account"}, {"target_id", 6}, {"reason", secret}});
    ASSERT_TRUE(is_tool_error(limited));
    EXPECT_EQ(limited["result"]["structuredContent"]["error"]["code"], "RATE_LIMITED");

    std::ifstream audit(audit_path, std::ios::binary);
    const std::string audit_text((std::istreambuf_iterator<char>(audit)), std::istreambuf_iterator<char>());
    EXPECT_EQ(audit_text.find(secret), std::string::npos);
    std::ifstream log(kill_path, std::ios::binary);
    const std::string kill_text((std::istreambuf_iterator<char>(log)), std::istreambuf_iterator<char>());
    EXPECT_EQ(kill_text.find(secret), std::string::npos);
    EXPECT_NE(kill_text.find("[REDACTED]"), std::string::npos);
}

TEST_F(McpTest, GlobalKillSwitchLatchSurvivesProcessRestart) {
    initialize();
    auto activated = call("global-kill", "trigger_kill_switch",
        {{"scope", "global"}, {"reason", "operator emergency stop"}});
    ASSERT_FALSE(is_tool_error(activated)) << activated.dump();
    EXPECT_TRUE(activated["result"]["structuredContent"]["active"].get<bool>());

    server.reset();
    basalt::persistence::EventLog kill_log(kill_path);
    const auto recovery = kill_log.recover();
    ASSERT_TRUE(recovery);
    const auto persisted_frames = kill_log.read_all();
    ASSERT_TRUE(persisted_frames);
    ASSERT_EQ(persisted_frames.value().size(), 1U);
    const auto persisted_event = Json::parse(persisted_frames.value().front().payload);
    EXPECT_EQ(persisted_event.at("schema_version"), 1);
    EXPECT_EQ(persisted_event.at("actor"), "local-stdio");
    EXPECT_EQ(persisted_event.at("reason"), "[REDACTED]");
    EXPECT_EQ(persisted_frames.value().front().payload.find("operator emergency stop"), std::string::npos);
    ASSERT_TRUE(kill_log.close());
    server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; });
    initialize();
    auto health = call("after-restart", "get_system_health");
    ASSERT_FALSE(is_tool_error(health));
    EXPECT_TRUE(health["result"]["structuredContent"]["kill_switch"]["global_active"].get<bool>());
    EXPECT_EQ(health["result"]["structuredContent"]["kill_switch"]["persisted_event_count"], 1U);
}

TEST_F(McpTest, AuditFileRotatesWithinTheConfiguredStorageBound) {
    initialize();
    constexpr std::size_t max_audit = 1024U * 1024U;
    {
        std::ofstream seed(audit_path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(seed.good());
        const std::string record(max_audit - 64U, 'x');
        seed.write(record.data(), static_cast<std::streamsize>(record.size()));
        ASSERT_TRUE(seed.good());
    }
    auto response = call("rotation", "get_system_health");
    ASSERT_FALSE(is_tool_error(response)) << response.dump();
    auto backup = audit_path;
    backup += ".1";
    ASSERT_TRUE(std::filesystem::exists(backup));
    EXPECT_EQ(std::filesystem::file_size(backup), max_audit - 64U);
    EXPECT_LT(std::filesystem::file_size(audit_path), max_audit);
    EXPECT_LE(std::filesystem::file_size(backup) + std::filesystem::file_size(audit_path), 2U * max_audit);
}

TEST_F(McpTest, StdioWritesOnlyJsonRpcFramesAndHonorsShutdown) {
    std::stringstream input;
    input << R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})" << '\n';
    input << R"({"jsonrpc":"2.0","method":"notifications/initialized"})" << '\n';
    input << R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" << '\n';
    input << R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})" << '\n';
    std::stringstream output;
    EXPECT_TRUE(server->run_stdio(input, output));
    std::string line;
    std::size_t frames = 0;
    while (std::getline(output, line)) {
        const Json frame = Json::parse(line);
        EXPECT_EQ(frame["jsonrpc"], "2.0");
        EXPECT_TRUE(frame.contains("id"));
        ++frames;
    }
    EXPECT_EQ(frames, 3U);
    EXPECT_EQ(output.str().find("token"), std::string::npos);
}

TEST_F(McpTest, OversizeFramesAreRejectedWithBoundedProtocolError) {
    const auto response = Json::parse(server->process_line(std::string(256U * 1024U + 1U, 'x')));
    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"]["code"], -32600);
    EXPECT_LT(response.dump().size(), 256U);
}

TEST_F(McpTest, TriggerKillSwitchReportsErrorWhenNotPersistedWhileKeepingInProcessLatch) {
    initialize();
    // The log is already open. Changing permissions cannot revoke an open
    // POSIX descriptor, so exercise the 1 MiB persistence limit instead.
    constexpr std::uintmax_t over_limit = 1024U * 1024U + 1U;
    std::filesystem::resize_file(kill_path, over_limit);
    ASSERT_EQ(std::filesystem::file_size(kill_path), over_limit);
    const auto response = call("kill-over-limit", "trigger_kill_switch",
                               {{"scope", "global"}, {"reason", "log at capacity"}});
    ASSERT_TRUE(is_tool_error(response)) << response.dump();
    const auto& content = response["result"]["structuredContent"];
    EXPECT_EQ(content["error"]["code"], "KILL_SWITCH_NOT_PERSISTED");
    EXPECT_EQ(content["code"], "KILL_SWITCH_NOT_PERSISTED");
    EXPECT_FALSE(content["persisted"].get<bool>());
    EXPECT_TRUE(content["active"].get<bool>());
    EXPECT_NE(content["error"]["message"].get<std::string>().find("in-process"), std::string::npos);

    auto health = call("health-after-unpersisted-kill", "get_system_health");
    ASSERT_FALSE(is_tool_error(health));
    EXPECT_TRUE(health["result"]["structuredContent"]["kill_switch"]["global_active"].get<bool>());

    // Also verify with an invalid kill-log path (a directory instead of a file).
    const auto invalid_kill_dir = directory / "invalid_kill_log_dir";
    std::filesystem::create_directories(invalid_kill_dir);
    server = std::make_unique<McpServer>(audit_path, invalid_kill_dir, [this] { return now_ns++; });
    initialize();
    auto invalid_resp = call("kill-invalid-path", "trigger_kill_switch",
                             {{"scope", "global"}, {"reason", "invalid path"}});
    ASSERT_TRUE(is_tool_error(invalid_resp)) << invalid_resp.dump();
    EXPECT_EQ(invalid_resp["result"]["structuredContent"]["error"]["code"], "KILL_SWITCH_NOT_PERSISTED");
    EXPECT_TRUE(invalid_resp["result"]["structuredContent"]["active"].get<bool>());
}

TEST_F(McpTest, ResolveDataDirUsesEnvThenExecutableDirThenTempWithWarning) {
    const auto env_dir = directory / "env_data_dir";
    const auto exe_dir = directory / "exe_data_dir";
    std::ostringstream warnings;
    EXPECT_EQ(McpServer::resolve_data_dir(env_dir, exe_dir, &warnings), env_dir);
    EXPECT_TRUE(std::filesystem::is_directory(env_dir));
    EXPECT_TRUE(warnings.str().empty());

    EXPECT_EQ(McpServer::resolve_data_dir(std::filesystem::path{}, exe_dir, &warnings), exe_dir);
    EXPECT_TRUE(std::filesystem::is_directory(exe_dir));
    EXPECT_TRUE(warnings.str().empty());

    const auto blocker = directory / "file_blocker";
    {
        std::ofstream out(blocker, std::ios::binary);
        out << "not a directory";
    }
    const auto fallback = McpServer::resolve_data_dir(blocker / "sub", blocker / "sub2", &warnings);
    EXPECT_FALSE(fallback.empty());
    EXPECT_TRUE(std::filesystem::is_directory(fallback));
    EXPECT_NE(warnings.str().find("Warning"), std::string::npos);
}

TEST_F(McpTest, InvalidRequestWithNonPrimitiveIdReturnsNullId) {
    const auto object_id = Json::parse(server->process_line(R"({"jsonrpc":"1.0","id":{"nested":1},"method":"ping"})"));
    ASSERT_TRUE(object_id.contains("error"));
    EXPECT_EQ(object_id.at("error").at("code"), -32600);
    EXPECT_TRUE(object_id.at("id").is_null());

    const auto array_id = Json::parse(server->process_line(R"({"jsonrpc":"2.0","id":[1,2]})"));
    ASSERT_TRUE(array_id.contains("error"));
    EXPECT_EQ(array_id.at("error").at("code"), -32600);
    EXPECT_TRUE(array_id.at("id").is_null());

    const auto valid_id = Json::parse(server->process_line(R"({"jsonrpc":"1.0","id":"req-1","method":"ping"})"));
    ASSERT_TRUE(valid_id.contains("error"));
    EXPECT_EQ(valid_id.at("error").at("code"), -32600);
    EXPECT_EQ(valid_id.at("id"), "req-1");
}

TEST_F(McpTest, RejectsLeadingZeroSandboxIdentifiersAndCursors) {
    server = std::make_unique<McpServer>(audit_path, kill_path, [this] { return now_ns++; }, 1);
    const auto init = send({{"jsonrpc", "2.0"}, {"id", "init-lz"}, {"method", "initialize"},
        {"params", {{"protocolVersion", "2025-11-25"}}}});
    ASSERT_TRUE(init.contains("result"));

    const auto bad_account = call("lz-acct", "get_sandbox_account", {
        {"world_route_id", "world"}, {"instance_id", std::string(32, 'a')}, {"participant_id", "01"}});
    ASSERT_TRUE(is_tool_error(bad_account));
    EXPECT_EQ(bad_account["result"]["structuredContent"]["error"]["code"], "ARGUMENT_RANGE");

    const auto bad_cursor = call("lz-cursor", "list_sandbox_participants", {
        {"world_route_id", "world"}, {"instance_id", std::string(32, 'a')}, {"after", "00"}});
    ASSERT_TRUE(is_tool_error(bad_cursor));
    EXPECT_EQ(bad_cursor["result"]["structuredContent"]["error"]["code"], "INVALID_ARGUMENT");
}

TEST_F(McpTest, StdioAllowsExactMaxFrameWithCrlfAndRejectsOverflowAfterCr) {
    constexpr std::size_t max_frame_bytes = 256U * 1024U;
    const std::string prefix = R"({"jsonrpc":"2.0","id":1,"method":"ping","params":{"pad":")";
    const std::string suffix = R"("}})";
    ASSERT_LT(prefix.size() + suffix.size(), max_frame_bytes);
    const std::string exact_frame = prefix + std::string(max_frame_bytes - prefix.size() - suffix.size(), 'x') + suffix;
    ASSERT_EQ(exact_frame.size(), max_frame_bytes);

    std::istringstream ok_in(exact_frame + "\r\n");
    std::ostringstream ok_out;
    EXPECT_TRUE(server->run_stdio(ok_in, ok_out));
    const auto ok_resp = Json::parse(ok_out.str());
    EXPECT_TRUE(ok_resp.contains("result"));
    EXPECT_EQ(ok_resp.at("id"), 1);

    std::istringstream bad_in(exact_frame + "\rx\n");
    std::ostringstream bad_out;
    EXPECT_TRUE(server->run_stdio(bad_in, bad_out));
    const auto bad_resp = Json::parse(bad_out.str());
    ASSERT_TRUE(bad_resp.contains("error"));
    EXPECT_EQ(bad_resp.at("error").at("code"), -32600);
}

} // namespace
