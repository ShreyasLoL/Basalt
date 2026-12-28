#include "basalt/platform/platform_runner.hpp"
#include "basalt/server/http_server.hpp"

#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <array>
#include <string>
#include <thread>
#include <vector>

namespace {

using Json = nlohmann::json;

TEST(PlatformRunnerIntegrationTest, StartupUsesTwelveOneSecondSyntheticQuotes) {
    basalt::platform::PlatformRunner runner;
    constexpr std::array<int, 12> prices{
        1'008'500, 1'003'500, 1'004'000, 1'004'500, 1'005'000, 1'005'500,
        1'006'000, 1'006'500, 1'007'000, 1'007'500, 1'008'000, 1'008'500};
    std::int64_t time = 1'800'000'000'000'000'000LL;
    std::uint64_t sequence = 0;
    for (const auto price : prices) {
        ASSERT_TRUE(runner.run(1));
        const auto snapshot = runner.market_snapshot(9001);
        ASSERT_TRUE(snapshot && snapshot.value().event);
        const auto& event = *snapshot.value().event;
        time += 1'000'000'000;
        ++sequence;
        EXPECT_EQ(event.provider, "SYNTHETIC");
        EXPECT_EQ(event.source, basalt::common::DataSourceType::Synthetic);
        EXPECT_EQ(event.instrument_id, 9001U);
        EXPECT_EQ(event.kind, basalt::market_data::MarketEventKind::Quote);
        EXPECT_EQ(event.event_time_ns, time);
        EXPECT_EQ(event.provider_sequence, sequence);
        EXPECT_EQ(event.price_micro, price);
        EXPECT_FALSE(event.quantity);
    }
}

TEST(PlatformRunnerIntegrationTest, QuoteHistoryMatchesChunkedStartupAndDoesNotAdvanceState) {
    using namespace basalt::platform;
    PlatformRunner whole, split;
    const auto cold = whole.quote_history(9001, QuoteInterval::Minute, 1);
    ASSERT_TRUE(cold);
    EXPECT_TRUE(cold.value().bars.empty());
    EXPECT_FALSE(whole.source_snapshot().connected);
    const auto before = whole.run(12);
    ASSERT_TRUE(before);
    ASSERT_TRUE(split.run(5));
    ASSERT_TRUE(split.run(7));
    const auto minute = whole.quote_history(9001, QuoteInterval::Minute, 300);
    ASSERT_TRUE(minute);
    EXPECT_EQ(minute.value().bars, (std::vector<QuoteBar>{
        {1'800'000'000'000'000'000LL, 1'008'500, 1'008'500, 1'003'500, 1'008'500, 12, false}}));
    for (const auto interval : {QuoteInterval::Minute, QuoteInterval::Second}) {
        const auto a = whole.quote_history(9001, interval, 300);
        const auto b = split.quote_history(9001, interval, 300);
        ASSERT_TRUE(a && b);
        EXPECT_EQ(a.value(), b.value());
    }
    const auto idle = whole.quote_history(9002, QuoteInterval::Second, 1);
    ASSERT_TRUE(idle);
    EXPECT_TRUE(idle.value().bars.empty());
    EXPECT_FALSE(whole.quote_history(9999, QuoteInterval::Minute, 1));
    EXPECT_FALSE(whole.quote_history(9001, QuoteInterval::Minute, 0));
    EXPECT_FALSE(whole.quote_history(9001, QuoteInterval::Minute, 301));
    const auto after = whole.snapshot();
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value().ledger_hash, before.value().ledger_hash);
    EXPECT_EQ(after.value().ticks_processed, 12U);
    EXPECT_EQ(whole.source_snapshot().subscriptions, 1U);
    const auto strategy = whole.strategy_snapshot();
    ASSERT_TRUE(strategy);
    EXPECT_EQ(strategy->state, basalt::strategy::LifecycleState::Running);
}

TEST(PlatformRunnerIntegrationTest, OnlyTheSubscribedSymbolClosesItsMinuteAtSecondSixty) {
    using namespace basalt::platform;
    PlatformRunnerConfig config;
    config.instrument_id = 9002;
    PlatformRunner runner(config);
    ASSERT_TRUE(runner.run(59));
    const auto first = runner.quote_history(9002, QuoteInterval::Minute, 300);
    ASSERT_TRUE(first);
    ASSERT_EQ(first.value().bars.size(), 1U);
    EXPECT_EQ(first.value().bars.front().quote_count, 59U);
    EXPECT_FALSE(first.value().bars.front().finalized);
    ASSERT_TRUE(runner.run(1));
    const auto next = runner.quote_history(9002, QuoteInterval::Minute, 300);
    ASSERT_TRUE(next);
    ASSERT_EQ(next.value().bars.size(), 2U);
    auto finalized = first.value().bars.front();
    finalized.finalized = true;
    EXPECT_EQ(next.value().bars.front(), finalized);
    EXPECT_EQ(next.value().bars.back().open_time_ns, config.base_event_time_ns + 60'000'000'000LL);
    EXPECT_EQ(next.value().bars.back().quote_count, 1U);
    EXPECT_FALSE(next.value().bars.back().finalized);
    const auto idle = runner.quote_history(9001, QuoteInterval::Minute, 300);
    ASSERT_TRUE(idle);
    EXPECT_TRUE(idle.value().bars.empty());
}

TEST(PlatformRunnerIntegrationTest, InventoryReadsDoNotInitializeOrAdvanceTheSession) {
    basalt::platform::PlatformRunner runner;
    EXPECT_FALSE(runner.strategy_snapshot());
    const auto idle = runner.source_snapshot();
    EXPECT_FALSE(idle.connected);
    EXPECT_EQ(idle.subscriptions, 0U);
    EXPECT_EQ(idle.quality, basalt::common::FeedQualityState::Disconnected);

    const auto initial = runner.run(8);
    ASSERT_TRUE(initial);
    const auto source = runner.source_snapshot();
    EXPECT_TRUE(source.connected);
    EXPECT_EQ(source.name, "SYNTHETIC");
    EXPECT_EQ(source.subscriptions, 1U);
    EXPECT_EQ(source.quality, basalt::common::FeedQualityState::Ok);
    const auto strategy = runner.strategy_snapshot();
    ASSERT_TRUE(strategy);
    EXPECT_EQ(strategy->id, "SYNTHETIC_DEMO");
    EXPECT_EQ(strategy->state, basalt::strategy::LifecycleState::Running);
    const auto after = runner.snapshot();
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value().ticks_processed, initial.value().ticks_processed);
    EXPECT_EQ(after.value().ledger_hash, initial.value().ledger_hash);
}

TEST(PlatformRunnerIntegrationTest, DeterministicSyntheticPathReachesPortfolioApiAndHonorsRiskAndKillSwitch) {
    basalt::platform::PlatformRunner first;
    basalt::platform::PlatformRunner second;

    const auto first_run = first.run(8);
    const auto second_run = second.run(8);
    ASSERT_TRUE(first_run) << first_run.error().message;
    ASSERT_TRUE(second_run) << second_run.error().message;

    EXPECT_EQ(first_run.value().ticks_processed, 8U);
    EXPECT_EQ(first_run.value().signals, 6U);
    EXPECT_EQ(first_run.value().orders, 4U);
    EXPECT_EQ(first_run.value().fills, 4U);
    ASSERT_EQ(first_run.value().risk_rejections, 2U);
    EXPECT_EQ(first_run.value().risk_rejection_codes,
              (std::vector<std::string>{"ORDER_QUANTITY_LIMIT", "ORDER_QUANTITY_LIMIT"}));
    EXPECT_EQ(first_run.value().ledger_hash, second_run.value().ledger_hash);
    EXPECT_EQ(first_run.value().total_pnl_micro, second_run.value().total_pnl_micro);
    ASSERT_TRUE(first.verify_reconciliation());
    ASSERT_TRUE(second.verify_reconciliation());

    basalt::platform::PlatformRunnerConfig alternate_config;
    alternate_config.random_seed = 43;
    basalt::platform::PlatformRunner alternate(alternate_config);
    const auto alternate_run = alternate.run(8);
    ASSERT_TRUE(alternate_run);
    EXPECT_NE(first_run.value().ledger_hash, alternate_run.value().ledger_hash);

    const auto kill = first.activate_kill_switch("integration-test", "stop after first session");
    EXPECT_TRUE(kill.active);
    const auto halted_run = first.run(4);
    ASSERT_TRUE(halted_run);
    EXPECT_TRUE(halted_run.value().execution_halted);
    EXPECT_EQ(halted_run.value().ticks_processed, first_run.value().ticks_processed);
    EXPECT_EQ(halted_run.value().orders, first_run.value().orders);
    EXPECT_EQ(halted_run.value().fills, first_run.value().fills);
    EXPECT_EQ(halted_run.value().ledger_hash, first_run.value().ledger_hash);
    ASSERT_TRUE(first.verify_reconciliation());

    basalt::server::HttpServer server(basalt::common::AppConfig{}, &first);
    ASSERT_TRUE(server.bind_to_any_port());
    std::thread worker([&server] { static_cast<void>(server.run_bound()); });
    struct ServerCleanup {
        basalt::server::HttpServer& server;
        std::thread& worker;
        ~ServerCleanup() {
            server.stop();
            if (worker.joinable()) worker.join();
        }
    } cleanup{server, worker};
    server.wait_until_ready();

    httplib::Client client("127.0.0.1", server.port());
    const auto response = client.Get("/api/v1/portfolio/1");
    ASSERT_TRUE(response);
    ASSERT_EQ(response->status, 200);
    const Json body = Json::parse(response->body);
    EXPECT_EQ(body.at("schema_version"), 1);
    EXPECT_EQ(body.at("accountId"), "1");
    EXPECT_EQ(body.at("cashMicro"), halted_run.value().portfolio.cash_balance_micro);
    EXPECT_EQ(body.at("feesMicro"), halted_run.value().portfolio.total_fees_micro);
    EXPECT_EQ(body.at("realizedPnlMicro"), halted_run.value().portfolio.realized_pnl_micro);
    EXPECT_EQ(body.at("unrealizedPnlMicro"), halted_run.value().portfolio.unrealized_pnl_micro);
    EXPECT_TRUE(body.at("positions").is_array());
    EXPECT_TRUE(body.at("dataAgeNs").is_null());

    const auto missing = client.Get("/api/v1/portfolio/999");
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);
    EXPECT_EQ(Json::parse(missing->body).at("code"), "ACCOUNT_NOT_FOUND");
}

} // namespace
