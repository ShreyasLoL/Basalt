#include "basalt/economy/world.hpp"
#include "basalt/economy/circulation.hpp"
#include "basalt/economy/market_quality.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/disclosure.hpp"
#include "basalt/economy/operations.hpp"
#include "basalt/economy/company_observation.hpp"
#include "basalt/economy/index_history.hpp"
#include "basalt/economy/portfolio_observation.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/durable_world.hpp"
#include "../src/persistence/storage_io.hpp"
#include <chrono>
#include <nlohmann/json.hpp>
#include <gtest/gtest.h>

namespace basalt::economy {
namespace {
GenesisConfig village() {
    GenesisConfig g{7, "village", 42, 1, "BSC", 2, 1000, 1, "FARM", 1, 10,
        {{1, 100, 4}, {2, 100, 6}, {3, 600, 0}, {4, 100, 0}, {5, 100, 0}}};
    g.additional_instruments = {{2, "SHOP", 1, 10, {{2, 10}}}};
    g.companies = {{1, "Farm", "Food", 1, 50}, {2, "Shop", "Retail", 2, 50}};
    g.autonomous_demo = true;
    g.participant_model_version = 11;
    g.participants = {{1, 100, 99, 50, 10, ParticipantStrategy::Value}};
    g.economy = {3, 10, 3, 2, {{1, 4, 0, 8, 2, 5, 2, 4, 0}, {2, 5, 1, 10, 8, 10, 1, 3, 0}}};
    return g;
}

TEST(Equilibrium, CashCirculationDistinguishesInputBillingAndWriteoffs) {
    auto g = village();
    g.economy.firms[0].dividend_bps = 10000;
    g.economy.firms[1].overhead = 110;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    auto prior = opening_stocks(g);
    Operations history;
    for (int i = 1; i <= 3; ++i) {
        ASSERT_TRUE(close_period(w.value(), history));
        auto rows = history.reports.back();
        auto c = circulation(g, w.value().accounts(), rows, prior);
        EXPECT_TRUE(c.reconciled);
        EXPECT_EQ(c.relief, i == 3 ? 230 : 0);
        EXPECT_EQ(c.inputs, 0);
        EXPECT_EQ(c.labour, (i == 1 ? 100 : 0) + rows[0].wages + 4);
        ++rows[0].input_sales;
        EXPECT_FALSE(circulation(g, w.value().accounts(), rows, prior).reconciled);
        prior = c;
    }
}

TEST(Equilibrium, FundsLabourAndInputsOnlyForDeliveredUnits) {
    auto w = World::create(village());
    ASSERT_TRUE(w);
    Operations history;
    ASSERT_TRUE(close_period(w.value(), history));
    const auto& rows = history.reports.back();
    EXPECT_EQ(rows[0].produced, 8);
    EXPECT_EQ(rows[0].final_units, 2);
    EXPECT_EQ(rows[0].input_sales, 30);
    EXPECT_EQ(rows[1].costs, 30);
    EXPECT_EQ(rows[1].final_units, 6);
    EXPECT_EQ(rows[0].profit, 20);
    EXPECT_EQ(rows[1].profit, 21);
    const auto c = circulation(village(), w.value().accounts(), rows, opening_stocks(village()));
    EXPECT_TRUE(c.reconciled);
    EXPECT_EQ(c.inputs, 30);
    EXPECT_EQ(c.labour, 29);
    EXPECT_EQ(c.consumption, 70);
    EXPECT_EQ(w.value().accounts().at(3).cash, 559);
    EXPECT_EQ(w.value().accounts().at(4).cash, 120);
    EXPECT_EQ(w.value().accounts().at(5).cash, 121);
    EXPECT_TRUE(w.value().verify_invariants());
}

TEST(Equilibrium, PaysRegisteredOwnersIncludingReservedSharesAndRetainsDust) {
    auto g = village();
    for (auto& f : g.economy.firms) f.dividend_bps = 10000;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    ASSERT_TRUE(w.value().reserve(1, {1, 0, 4}));
    Operations history;
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_EQ(w.value().accounts().at(1).cash, 108);
    EXPECT_EQ(w.value().accounts().at(2).cash, 132);
    EXPECT_EQ(w.value().accounts().at(5).cash, 101);
    EXPECT_EQ(history.reports.back()[1].dividends, 20);
    EXPECT_EQ(w.value().accounts().at(1).reserved_assets, 4);
    EXPECT_TRUE(w.value().verify_invariants());
}

TEST(Equilibrium, WritesOffUnpaidLabourWithoutRedeemingOrCreatingMoney) {
    auto g = village();
    g.economy.firms.front().overhead = 110;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    Operations history;
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_EQ(history.reports.back()[0].payable, 10);
    EXPECT_EQ(history.reports.back()[0].equity(), -10);
    EXPECT_EQ(history.reports.back()[1].produced, 0);
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_FALSE(history.reports.back()[0].failed);
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_TRUE(history.reports.back()[0].failed);
    EXPECT_EQ(history.reports.back()[0].writeoff, 230);
    EXPECT_EQ(history.reports.back()[0].equity(), 0);
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_EQ(history.reports.back()[0].writeoff, 0);
    EXPECT_EQ(history.reports.back()[0].overhead, 0);
    EXPECT_EQ(w.value().accounts().at(1).asset_quantity, 4);
    EXPECT_TRUE(w.value().verify_invariants());
}

TEST(Equilibrium, ImageRebuildInterleavesOperatingCashAndExecutedTransfers) {
    auto g = village();
    g.economy.firms[0].dividend_bps = 10000;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    ExchangeWorld exchange(std::move(w.value()));
    ASSERT_TRUE(exchange.submit(1, 44, Side::Sell, 50, 1, 1));
    ASSERT_TRUE(exchange.close_operations());
    ASSERT_TRUE(exchange.submit(2, 45, Side::Buy, 50, 1, 10'000'000'001ULL));
    ASSERT_TRUE(exchange.close_operations());
    EXPECT_EQ(exchange.ownership().accounts().at(1).cash, 100 + 8 + 50 + 6);
    auto image = exchange.capture_state();
    const auto encoded = serialize_exchange_state_json(image);
    ASSERT_TRUE(encoded);
    auto decoded = parse_exchange_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    ASSERT_TRUE(exchange.restore_state(decoded.value()));
    EXPECT_EQ(exchange.operations().periods, 2);
    ++image.ownership.accounts.at(1).cash;
    --image.ownership.accounts.at(2).cash;
    EXPECT_FALSE(exchange.restore_state(image));
    EXPECT_EQ(exchange.ownership().accounts().at(1).cash, 164);
}

TEST(Equilibrium, ClosesOnQuietStepsAndRestoresExactClockBoundary) {
    auto w = World::create(village());
    ASSERT_TRUE(w);
    WorldRuntime runtime(std::move(w.value()));
    for (int i = 0; i < 9; ++i) ASSERT_TRUE(runtime.step());
    EXPECT_TRUE(runtime.snapshot().operations.reports.empty());
    ASSERT_TRUE(runtime.step());
    const auto s = runtime.snapshot();
    ASSERT_EQ(s.operations.periods, 1);
    EXPECT_EQ(s.accounts.at(4).cash, 120);
    EXPECT_TRUE(s.trades.empty());
    auto image = runtime.capture_state_image();
    auto bytes = serialize_runtime_state_json(image);
    ASSERT_TRUE(bytes);
    ASSERT_TRUE(parse_runtime_state_json(bytes.value()));
    auto replay = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replay);
    EXPECT_EQ(replay.value()->snapshot().operations, s.operations);
    image.exchange.completed_periods = 0;
    EXPECT_FALSE(WorldRuntime::restore_state_image(image));
}

TEST(Equilibrium, SupplyOutagePropagatesAndEndsWithoutDirectPriceWrites) {
    auto g = village();
    g.seed = 1;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    ExchangeWorld exchange(std::move(w.value()));
    bool disrupted = false;
    for (unsigned i = 1; i <= 6; ++i) {
        ASSERT_TRUE(exchange.close_operations());
        const auto& report = exchange.operations().reports.back();
        if (report[0].capacity == 2) {
            disrupted = true;
            EXPECT_EQ(report[1].final_units, 0);
        }
        EXPECT_TRUE(exchange.recent_trades().empty());
        EXPECT_TRUE(exchange.bars().empty());
    }
    EXPECT_TRUE(disrupted);
    EXPECT_EQ(exchange.operations().reports.back()[0].capacity, 8);
    EXPECT_EQ(exchange.operations().reports.back()[1].final_units, 6);
}

TEST(Equilibrium, EarningsRequirePublicationDeliveryAndDecisionTime) {
    auto g = village();
    auto& p = g.participants.front();
    p.mandate = {7000, 2, 3, 4, 2, true};
    auto w = World::create(g);
    ASSERT_TRUE(w);
    Operations history;
    ASSERT_TRUE(close_period(w.value(), history));
    ASSERT_TRUE(close_period(w.value(), history));
    EXPECT_FALSE(earnings_at(g, history, p, 18));
    auto first = earnings_at(g, history, p, 19);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->published_step, 12);
    EXPECT_EQ(first->samples, 1);
    EXPECT_EQ(first->mean_profit, 20);
    auto next = earnings_at(g, history, p, 29);
    ASSERT_TRUE(next);
    EXPECT_EQ(next->samples, 2);
    p.mandate.reports = false;
    EXPECT_FALSE(earnings_at(g, history, p, 30));
    auto decoded = parse_genesis_json(serialize_genesis_json(g));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), g);
}

TEST(Equilibrium, InstitutionalAndRetailOrdersRespectCapitalAndSignalBounds) {
    auto p = village().participants.front();
    p.mandate.risk_bps = 8000;
    ParticipantObservation o{1, 42, 15, 100, 0, 4, 1, 49, 45, 50};
    auto decision = rebalance(p, o);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->quantity, 2);
    o.buyer_fee_bps = 10;
    decision = rebalance(p, o);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->quantity, 1);
    o.pending_buy_assets = 4;
    EXPECT_FALSE(rebalance(p, o));
    EXPECT_TRUE(retail_order(p, o));
    o.available_cash = 50;
    EXPECT_FALSE(retail_order(p, o));
    adjust_reference(p, EarningsSignal{1, 12, 1, -1900, false}, 1);
    EXPECT_EQ(p.reference_ticks, 38);
    adjust_reference(p, EarningsSignal{2, 22, 1, 0, true}, 1);
    EXPECT_EQ(p.reference_ticks, 3);
}

TEST(Equilibrium, AutonomousOperatingWorldReplaysFillsWithNoExtraIssuance) {
    for (auto name : {"equilibrium", "steady"}) {
        auto g = scenario_genesis(name);
        ASSERT_TRUE(g);
        EXPECT_EQ(g->issued_cash, default_genesis().issued_cash);
        auto w = World::create(*g);
        ASSERT_TRUE(w);
        WorldRuntime runtime(std::move(w.value()));
        for (unsigned i = 0; i < 95; ++i) ASSERT_TRUE(runtime.step());
        const auto s = runtime.snapshot();
        EXPECT_EQ(s.operations.periods, 3);
        std::size_t fills = s.trades.size();
        for (const auto& [id, m] : s.additional_markets) fills += m.trades.size();
        EXPECT_GT(fills, 0);
        auto image = serialize_runtime_state_json(runtime.capture_state_image());
        ASSERT_TRUE(image);
        auto replay = WorldRuntime::replay(runtime.journal());
        ASSERT_TRUE(replay);
        auto recovered = serialize_runtime_state_json(replay.value()->capture_state_image());
        ASSERT_TRUE(recovered);
        EXPECT_EQ(image.value(), recovered.value());
    }
}

TEST(Equilibrium, QualityMeasuresExecutedSweepAndLeavesMissingSpreadUnknown) {
    auto g = village();
    g.allocations[0].cash = 300;
    g.allocations[2].cash -= 200;
    auto w = World::create(g);
    ASSERT_TRUE(w);
    ExchangeWorld exchange(std::move(w.value()));
    ASSERT_TRUE(exchange.submit(2, 1, Side::Sell, 20, 2));
    ASSERT_TRUE(exchange.submit(2, 2, Side::Sell, 23, 3));
    ASSERT_TRUE(exchange.submit(1, 3, Side::Buy, 23, 4));
    auto q = market_quality(exchange.book(), exchange.recent_trades());
    EXPECT_EQ(q.volume, 4);
    EXPECT_EQ(q.ask_depth, 1);
    EXPECT_EQ(q.sweep_cost, 1.5);
    EXPECT_EQ(q.signed_move, 3);
    EXPECT_FALSE(q.spread);
    EXPECT_FALSE(q.volatility_bps);
}

TEST(Equilibrium, DurableCloseRollsBackOnWriteFailureAndContinuesAfterCompaction) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-period-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "operating.bcp";
    auto scenario = operating_genesis("equilibrium");
    ASSERT_TRUE(scenario);
    auto durable = DurableWorld::create_new(path, *scenario, 59);
    ASSERT_TRUE(durable);
    const auto before = durable.value()->snapshot();
    {
        persistence::detail::ScopedStorageFailure injection(persistence::detail::StorageFailurePoint::Rename);
        EXPECT_FALSE(durable.value()->step());
    }
    const auto unchanged = durable.value()->snapshot();
    EXPECT_EQ(before.operations, unchanged.operations);
    EXPECT_EQ(before.revision, unchanged.revision);
    EXPECT_EQ(before.accounts.at(10001).cash, unchanged.accounts.at(10001).cash);
    auto original = load_checkpoint(path);
    ASSERT_TRUE(original);
    ASSERT_TRUE(durable.value()->step());
    ASSERT_TRUE(durable.value()->compact_checkpoint());
    ASSERT_TRUE(durable.value()->step());
    durable.value().reset();
    auto reopened = DurableWorld::open_existing(path, scenario->world_id);
    ASSERT_TRUE(reopened);
    for (unsigned i = 0; i < 2; ++i) ASSERT_TRUE(original.value()->step());
    for (unsigned i = 0; i < 31; ++i) {
        ASSERT_TRUE(original.value()->step());
        ASSERT_TRUE(reopened.value()->step());
    }
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    auto a = serialize_runtime_state_json(original.value()->capture_state_image());
    auto b = serialize_runtime_state_json(restored.value()->capture_state_image());
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_EQ(a.value(), b.value());
    reopened.value().reset();
    std::filesystem::remove_all(dir);
}

TEST(Equilibrium, GeneratedOperatingPoliciesConserveCashAndReconcileEquity) {
    for (unsigned seed = 0; seed < 64; ++seed) {
        auto g = village();
        g.seed = seed;
        g.economy.firms[0].capacity = 1 + seed % 11;
        g.economy.firms[1].dividend_bps = (seed * 1237) % 10001;
        g.economy.firms[0].overhead = seed % 23;
        auto w = World::create(g);
        ASSERT_TRUE(w);
        Operations history;
        for (int period = 0; period < 35; ++period) {
            ASSERT_TRUE(close_period(w.value(), history));
            const auto& rows = history.reports.back();
            EXPECT_EQ(rows[0].input_sales, rows[1].costs);
            EXPECT_LE(rows[0].produced, rows[0].capacity);
            EXPECT_LE(rows[1].produced, rows[1].demand);
            EXPECT_TRUE(w.value().verify_invariants());
        }
        EXPECT_EQ(history.reports.size(), 8);
    }
}

TEST(Equilibrium, LongerHoldingPeriodProjectsOnlyEligibleEarnings) {
    auto short_term = village().participants.front();
    auto long_term = short_term;
    long_term.mandate.horizon = 4;
    const EarningsSignal known{1, 12, 1, 175, false};
    adjust_reference(short_term, known, 1);
    adjust_reference(long_term, known, 1);
    EXPECT_EQ(short_term.reference_ticks, 51);
    EXPECT_EQ(long_term.reference_ticks, 57);
}

TEST(Equilibrium, RefuseExcessReplayWorkBeforeApplyingAnyCloses) {
    auto w = World::create(village());
    ASSERT_TRUE(w);
    const auto limit = operating_period_limit(w.value());
    EXPECT_EQ(limit, 10000);
    ExchangeWorld exchange(std::move(w.value()));
    auto image = exchange.capture_state();
    image.completed_periods = limit + 1;
    EXPECT_FALSE(exchange.restore_state(image));
    EXPECT_EQ(exchange.operations().periods, 0);
}

TEST(Axiom, InterventionsRequireExplicitSchemaAndKnownIssuer) {
    auto g = village();
    g.economy.trial.bonus_bps = 5000;
    EXPECT_FALSE(World::create(g));
    g.version = 8;
    g.participant_model_version = 12;
    auto& x = g.economy.trial;
    x.start = 2; x.periods = 1; x.firm = 33; x.capacity_bps = 0;
    EXPECT_FALSE(World::create(g));
    x.firm = 1;
    auto decoded = parse_genesis_json(serialize_genesis_json(g));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), g);
    auto j = nlohmann::json::parse(serialize_genesis_json(g));
    j["economy"]["trial"]["rotate"] = 1;
    EXPECT_FALSE(parse_genesis_json(j.dump()));
    x.bonus_bps = 10001;
    EXPECT_FALSE(World::create(g));
}

TEST(Axiom, ProfitSharingAndTemporaryShutdownReconcileWithoutIssuance) {
    auto g = village();
    g.version = 8;
    g.participant_model_version = 12;
    g.scenario_name = "steady";
    g.economy.trial = {5000, true, 1, 2, 1, 0};
    auto w = World::create(g);
    ASSERT_TRUE(w);
    WorldRuntime runtime(std::move(w.value()));
    auto prior = opening_stocks(g);
    for (int n = 1; n <= 3; ++n) {
        for (int i = 0; i < 10; ++i) ASSERT_TRUE(runtime.step());
        auto s = runtime.snapshot();
        const auto& rows = s.operations.reports.back();
        prior = circulation(g, s.accounts, rows, prior);
        EXPECT_TRUE(prior.reconciled);
        if (n == 1) {
            EXPECT_EQ(prior.household, 579);
            EXPECT_EQ(rows.front().profit, 10);
        }
        EXPECT_EQ(rows.back().final_units, n == 2 ? 0 : 6);
        auto restored = WorldRuntime::restore_state_image(runtime.capture_state_image());
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored.value()->snapshot().operations,s.operations);
    }
}

TEST(Axiom, MakerWithdrawsOffScheduleThenWaitsForNextTurn) {
    auto g = village();
    g.version = 8;
    g.participant_model_version = 12;
    g.economy.trial.pause_step = 2;
    g.economy.trial.pause_steps = 2;
    g.participants = {{1, 2, 1, 50, 10, ParticipantStrategy::MarketMaker}};
    auto w = World::create(g);
    ASSERT_TRUE(w);
    WorldRuntime runtime(std::move(w.value()));
    for (int i = 1; i <= 5; ++i) {
        ASSERT_TRUE(runtime.step());
        EXPECT_EQ(runtime.snapshot().working_orders.size(), (i == 1 || i == 5) ? 2U : 0U);
    }
}

TEST(Axiom, TraceIsPostCommitAndLeavesReceiptsIdentical) {
    auto g = operating_genesis("equilibrium");
    ASSERT_TRUE(g);
    auto left = World::create(*g), right = World::create(*g);
    WorldRuntime a(std::move(left.value())), b(std::move(right.value()));
    CycleTrace trace;
    std::size_t fills = 0, orders = 0;
    for (unsigned t = 0; t < 47; ++t) {
        ASSERT_TRUE(a.step());
        ASSERT_TRUE(b.step_impl(t, &trace));
        orders += trace.submitted.size();
        for (const auto& o : trace.submitted) {
            for (const auto& x : o.result.trades) {
                ++fills;
                EXPECT_EQ(o.result.order_id, x.trade.aggressor_order_id);
                EXPECT_TRUE(o.side == Side::Buy ? o.before.ask.has_value() : o.before.bid.has_value());
            }
        }
    }
    EXPECT_GT(fills, 0U);
    EXPECT_EQ(orders, b.snapshot().accepted_order_count);
    auto last = trace.submitted.size();
    EXPECT_FALSE(b.step_impl(0, &trace));
    EXPECT_EQ(last, trace.submitted.size());
    auto plain = serialize_runtime_state_json(a.capture_state_image());
    auto observed = serialize_runtime_state_json(b.capture_state_image());
    ASSERT_TRUE(plain && observed);
    EXPECT_EQ(plain.value(), observed.value());
}

TEST(Equilibrium, PolicyIsVersionedAndStrictlyParsed) {
    const auto json = serialize_genesis_json(village());
    const auto parsed = parse_genesis_json(json);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed.value(), village());
    auto j = nlohmann::json::parse(json);
    j["economy"]["firms"][1][8] = 4294967296ULL;
    EXPECT_FALSE(parse_genesis_json(j.dump()));
    j.erase("economy");
    EXPECT_FALSE(parse_genesis_json(j.dump()));
}

TEST(Equilibrium, RequiresSeparateFundedNonTradingAccounts) {
    auto w = World::create(village());
    ASSERT_TRUE(w);
    for (const auto id : {3U, 4U, 5U}) EXPECT_FALSE(w.value().reserve(1, {id, 1, 0}));
    EXPECT_TRUE(w.value().reserve(1, {1, 1, 0}));
    for (const auto bad : {1U, 3U, 4U, 42U}) {
        auto g = village();
        g.economy.firms[1].treasury = bad;
        EXPECT_FALSE(World::create(g));
    }
    auto g = village();
    g.economy.firms[0].supplier = 2;
    EXPECT_FALSE(World::create(g));
    g = village();
    g.version = 6;
    g.participant_model_version = 10;
    EXPECT_FALSE(World::create(g));
}

TEST(Equilibrium, ObservationGuardsNonPositivePricesAgainstUnsignedWrap) {
    RuntimeSnapshot snap;
    snap.genesis = village();
    snap.virtual_time_ns = 120'000'000'000LL;
    snap.accounts = {{1, {1, 100, 4, 0, 0}}};
    InstrumentTrade bad_trade{};
    bad_trade.instrument_id = snap.genesis.instrument_id;
    bad_trade.trade.price = -5;
    bad_trade.trade.timestamp_ns = 60'000'000'000ULL;
    snap.trades.push_back(bad_trade);
    snap.bars.push_back({60'000'000'000ULL, -5, -5, -5, -5, 1, 1});

    const auto companies = observe_companies(snap);
    ASSERT_FALSE(companies.empty());
    EXPECT_TRUE(companies.front().market_cap_overflow);
    EXPECT_FALSE(companies.front().market_cap.has_value());

    const auto portfolios = observe_portfolios(snap);
    ASSERT_EQ(portfolios.size(), 1U);
    EXPECT_TRUE(portfolios.front().overflow);
    EXPECT_FALSE(portfolios.front().total_value.has_value());

    const auto hist = observe_sector_history(snap, "Food");
    ASSERT_EQ(hist.points.size(), 1U);
    EXPECT_EQ(hist.points.front().status, "OVERFLOW");
    EXPECT_FALSE(hist.points.front().value.has_value());
}

TEST(Equilibrium, ExchangeJsonRejectsNonObjectBeforeSchemaLookupAndDirectBaseLoadMatches) {
    for (const auto bad : {"[]", "42", "\"x\"", "null"}) {
        const auto parsed = parse_exchange_state_json(bad);
        ASSERT_FALSE(parsed);
        EXPECT_EQ(parsed.error().code, "EXCHANGE_IMAGE_INVALID");
    }
    auto w = World::create(village());
    ASSERT_TRUE(w);
    WorldRuntime rt(std::move(w.value()));
    ASSERT_TRUE(rt.step());
    ASSERT_TRUE(rt.compact_checkpoint());
    ASSERT_TRUE(rt.step());
    const auto path = std::filesystem::temp_directory_path() / "basalt_sim_eng_schema4_check.bcp";
    std::filesystem::remove(path);
    ASSERT_TRUE(save_checkpoint(rt, path));
    auto loaded = load_checkpoint(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(loaded);
    const auto a = serialize_runtime_state_json(rt.capture_state_image());
    const auto b = serialize_runtime_state_json(loaded.value()->capture_state_image());
    ASSERT_TRUE(a && b);
    EXPECT_EQ(a.value(), b.value());
}
}
} // namespace basalt::economy
