#include "basalt/economy/world.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/company_observation.hpp"
#include "basalt/economy/index_history.hpp"
#include "basalt/economy/portfolio_observation.hpp"
#include "basalt/economy/exchange_world.hpp"
#include "basalt/economy/bar_aggregation.hpp"
#include "basalt/economy/runtime.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/history_export.hpp"
#include "basalt/economy/fees.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include <nlohmann/json.hpp>
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/private_storage.hpp"
#include "basalt/economy/paced_world.hpp"
#include "../src/persistence/storage_io.hpp"
#include <gtest/gtest.h>
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <set>
#include <fstream>
#include <chrono>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#endif
#include <limits>
#include <ostream>
#include <thread>

using namespace basalt::economy;

TEST(EconomyBars, AggregatesTradedMinutesAndMarksIncompleteRetention) {
    constexpr std::uint64_t minute = 60'000'000'000ULL;
    const std::vector<TradeBar> input{
        {minute, 10, 13, 9, 12, 3, 2},
        {3 * minute, 12, 14, 11, 11, 4, 1},
        {6 * minute, 20, 20, 19, 19, 2, 1}};
    const auto result = aggregate_bars(input, 5 * minute, 7 * minute, true);
    ASSERT_TRUE(result); ASSERT_EQ(result->size(), 2U);
    const auto& first = result->at(0);
    EXPECT_EQ(first.bar.start_ns, 0U);
    EXPECT_EQ(first.bar.open, 10); EXPECT_EQ(first.bar.high, 14);
    EXPECT_EQ(first.bar.low, 9); EXPECT_EQ(first.bar.close, 11);
    EXPECT_EQ(first.bar.volume, 7U); EXPECT_EQ(first.bar.trade_count, 3U);
    EXPECT_TRUE(first.finalized); EXPECT_TRUE(first.partial_history);
    EXPECT_EQ(result->at(1).bar.start_ns, 5 * minute);
    EXPECT_FALSE(result->at(1).finalized); EXPECT_FALSE(result->at(1).partial_history);
    const auto one_minute = aggregate_bars(input, minute, 7 * minute, true);
    ASSERT_TRUE(one_minute); EXPECT_FALSE(one_minute->at(0).partial_history);
    auto overflow = input;
    overflow[0].volume = std::numeric_limits<basalt::Quantity>::max();
    EXPECT_FALSE(aggregate_bars(overflow, 5 * minute, 7 * minute, false));
    overflow = input;
    overflow[0].trade_count = std::numeric_limits<std::uint64_t>::max();
    EXPECT_FALSE(aggregate_bars(overflow, 5 * minute, 7 * minute, false));
    EXPECT_FALSE(aggregate_bars(input, 0, 0, false));
}

static GenesisConfig valid_genesis() {
    return {1, "world-1", 42, 100, "BSC", 2, 1000, 1, "ORE", 1, 10,
            {{1, 1000, 0}, {2, 0, 10}}};
}

TEST(EconomyWorldState, StagedOwnershipSharesGenesisAndKeepsBalancesIndependent) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    auto staged = initial.value();
    EXPECT_EQ(&staged.genesis(), &initial.value().genesis());
    ASSERT_TRUE(staged.transfer_cash(1, 2, 75));
    EXPECT_EQ(initial.value().accounts().at(1).cash - staged.accounts().at(1).cash, 75);
    auto image = staged.capture_state();
    image.genesis.world_id = "independent-image";
    EXPECT_NE(image.genesis.world_id, staged.genesis().world_id);
    EXPECT_TRUE(initial.value().verify_invariants());
    EXPECT_TRUE(staged.verify_invariants());
}

TEST(EconomyWorldState, RestoresReservationsAndContinuesSettlement) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    auto& original = initial.value();
    ASSERT_TRUE(original.reserve(10, {1, 250, 0, 1}));
    ASSERT_TRUE(original.reserve(11, {2, 0, 5, 1}));
    ASSERT_TRUE(original.settle(10, 11, 50, 2));
    const auto image = original.capture_state();
    auto restored = World::restore_state(image);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value().accounts().at(1).cash, original.accounts().at(1).cash);
    EXPECT_EQ(restored.value().accounts().at(1).reserved_cash, 150);
    EXPECT_EQ(restored.value().accounts().at(2).reserved_assets, 3U);
    ASSERT_TRUE(original.settle(10, 11, 50, 3));
    ASSERT_TRUE(restored.value().settle(10, 11, 50, 3));
    EXPECT_EQ(restored.value().accounts().at(1).cash, original.accounts().at(1).cash);
    EXPECT_EQ(restored.value().accounts().at(1).asset_quantity, original.accounts().at(1).asset_quantity);
    EXPECT_EQ(restored.value().accounts().at(2).cash, original.accounts().at(2).cash);
    EXPECT_TRUE(restored.value().reservations().empty());
    EXPECT_TRUE(restored.value().verify_invariants());
}

TEST(EconomyWorldState, RejectsNonconservingOrForeignOwnership) {
    auto original = World::create(valid_genesis());
    ASSERT_TRUE(original);
    ASSERT_TRUE(original.value().reserve(10, {1, 50, 0, 1}));
    const auto good = original.value().capture_state();
    auto bad = good;
    bad.accounts.at(1).cash++;
    EXPECT_FALSE(World::restore_state(bad));
    bad = good;
    bad.accounts.at(1).reserved_cash = 0;
    EXPECT_FALSE(World::restore_state(bad));
    bad = good;
    bad.reservations.at(10).participant_id = 2;
    EXPECT_FALSE(World::restore_state(bad));
    bad = good;
    auto account = bad.accounts.extract(1);
    account.key() = 99;
    account.mapped().participant_id = 99;
    bad.accounts.insert(std::move(account));
    EXPECT_FALSE(World::restore_state(bad));
    bad = good;
    bad.version = 2;
    EXPECT_FALSE(World::restore_state(bad));
    EXPECT_TRUE(original.value().verify_invariants());
}

TEST(EconomyWorldState, PreservesSecondaryInstrumentOwnership) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 1, 5, {{2, 5}}}};
    auto original = World::create(config);
    ASSERT_TRUE(original);
    ASSERT_TRUE(original.value().reserve(10, {1, 100, 0, 2}));
    ASSERT_TRUE(original.value().reserve(11, {2, 0, 5, 2}));
    ASSERT_TRUE(original.value().settle(10, 11, 20, 2));
    const auto image = original.value().capture_state();
    auto restored = World::restore_state(image);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value().accounts().at(1).additional_assets.at(2).quantity, 2U);
    EXPECT_EQ(restored.value().accounts().at(2).additional_assets.at(2).reserved, 3U);
    ASSERT_TRUE(restored.value().settle(10, 11, 20, 3));
    EXPECT_EQ(restored.value().accounts().at(1).additional_assets.at(2).quantity, 5U);
    EXPECT_TRUE(restored.value().verify_invariants());
    auto invalid = image;
    invalid.accounts.at(2).additional_assets.erase(2);
    EXPECT_FALSE(World::restore_state(invalid));
}

TEST(EconomyWorldState, OwnershipJsonRoundTripsExactValuesAndReservations) {
    auto config = valid_genesis();
    config.version = 2;
    config.issued_cash = 9'007'199'254'740'993LL;
    config.allocations[0].cash = config.issued_cash;
    config.additional_instruments = {{2, "COPPER", 1, 5, {{2, 5}}}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    ASSERT_TRUE(initial.value().reserve(10, {1, 100, 0, 2}));
    ASSERT_TRUE(initial.value().reserve(11, {2, 0, 5, 2}));
    ASSERT_TRUE(initial.value().settle(10, 11, 20, 2));
    const auto image = initial.value().capture_state();
    const auto encoded = serialize_ownership_state_json(image);
    ASSERT_TRUE(encoded);
    const auto decoded = parse_ownership_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().accounts.at(1).cash, 9'007'199'254'740'953LL);
    EXPECT_EQ(decoded.value().accounts.at(1).reserved_cash, 60);
    EXPECT_EQ(decoded.value().accounts.at(2).additional_assets.at(2).reserved, 3U);
    const auto reencoded = serialize_ownership_state_json(decoded.value());
    ASSERT_TRUE(reencoded); EXPECT_EQ(reencoded.value(), encoded.value());
    auto restored = World::restore_state(decoded.value());
    ASSERT_TRUE(restored); ASSERT_TRUE(restored.value().settle(10, 11, 20, 3));
    EXPECT_EQ(restored.value().accounts().at(1).additional_assets.at(2).quantity, 5U);
    EXPECT_TRUE(restored.value().verify_invariants());
}

TEST(EconomyWorldState, OwnershipJsonRejectsAmbiguityAndNonconservingData) {
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    ASSERT_TRUE(initial.value().reserve(10, {1, 50, 0, 1}));
    const auto encoded = serialize_ownership_state_json(initial.value().capture_state());
    ASSERT_TRUE(encoded);
    auto duplicate_field = encoded.value();
    duplicate_field.insert(1, "\"schema_vers\\u0069on\":1,");
    EXPECT_FALSE(parse_ownership_state_json(duplicate_field));
    auto document = nlohmann::json::parse(encoded.value());
    document["accounts"].push_back(document["accounts"][0]);
    EXPECT_FALSE(parse_ownership_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["reservations"][0][2] = 49;
    EXPECT_FALSE(parse_ownership_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["genesis"]["unexpected"] = true;
    EXPECT_FALSE(parse_ownership_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["schema_version"] = 2;
    EXPECT_FALSE(parse_ownership_state_json(document.dump()));
    auto invalid = initial.value().capture_state();
    invalid.accounts.at(1).cash++;
    EXPECT_FALSE(serialize_ownership_state_json(invalid));
    EXPECT_TRUE(initial.value().verify_invariants());
}

TEST(EconomyCheckpoint, EngineImageJsonPreservesPriorityStopsAndExactIds) {
    constexpr std::uint64_t first_id = 9'007'199'254'740'993ULL;
    basalt::MultiInstrumentEngine source;
    basalt::AdvancedOrderRequest order{};
    order.id = first_id; order.instrument_id = 1; order.side = basalt::Side::Sell;
    order.type = basalt::AdvancedOrderType::Limit; order.price = 50; order.quantity = 3; order.account_id = "seller-a";
    ASSERT_EQ(source.submit_order(order, 10).status, basalt::OrderStatus::New);
    order.id++; order.account_id = "seller-b"; order.quantity = 2;
    ASSERT_EQ(source.submit_order(order, 11).status, basalt::OrderStatus::New);
    order.id++; order.side = basalt::Side::Buy; order.type = basalt::AdvancedOrderType::Ioc; order.quantity = 1; order.account_id = "buyer";
    ASSERT_EQ(source.submit_order(order, 12).filled_quantity, 1U);
    order.id++; order.type = basalt::AdvancedOrderType::StopLimit; order.stop_price = 60;
    ASSERT_EQ(source.submit_order(order).status, basalt::OrderStatus::New);
    const auto encoded = serialize_engine_state_json(source.capture_state());
    ASSERT_TRUE(encoded);
    const auto decoded = parse_engine_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    ASSERT_EQ(decoded.value().resting_orders.size(), 2U);
    EXPECT_EQ(decoded.value().resting_orders.front().request.id, first_id);
    ASSERT_EQ(decoded.value().stop_orders.size(), 1U);
    const auto reencoded = serialize_engine_state_json(decoded.value());
    ASSERT_TRUE(reencoded); EXPECT_EQ(reencoded.value(), encoded.value());
    basalt::MultiInstrumentEngine restored;
    ASSERT_TRUE(restored.restore_state(decoded.value()));
    order.id++; order.type = basalt::AdvancedOrderType::Ioc; order.stop_price = 0; order.quantity = 3;
    const auto expected = source.submit_order(order, 13), actual = restored.submit_order(order, 13);
    ASSERT_EQ(expected.trades.size(), 2U); ASSERT_EQ(actual.trades.size(), 2U);
    EXPECT_EQ(actual.trades[0].trade, expected.trades[0].trade);
    EXPECT_EQ(actual.trades[1].trade, expected.trades[1].trade);
    const auto expected_stop = source.process_reference_trade(1, 60, 14);
    const auto actual_stop = restored.process_reference_trade(1, 60, 14);
    ASSERT_TRUE(expected_stop); ASSERT_TRUE(actual_stop);
    ASSERT_EQ(expected_stop.value().size(), 1U); ASSERT_EQ(actual_stop.value().size(), 1U);
    ASSERT_EQ(expected_stop.value()[0].trades.size(), 1U); ASSERT_EQ(actual_stop.value()[0].trades.size(), 1U);
    EXPECT_EQ(actual_stop.value()[0].trades[0].trade, expected_stop.value()[0].trades[0].trade);
}

TEST(EconomyCheckpoint, EngineImageJsonRejectsMalformedState) {
    basalt::MultiInstrumentEngine source;
    basalt::AdvancedOrderRequest order{};
    order.id = 1; order.instrument_id = 1; order.side = basalt::Side::Buy;
    order.type = basalt::AdvancedOrderType::Limit; order.price = 50; order.quantity = 1;
    ASSERT_EQ(source.submit_order(order).status, basalt::OrderStatus::New);
    const auto encoded = serialize_engine_state_json(source.capture_state()); ASSERT_TRUE(encoded);
    auto duplicate = encoded.value(); duplicate.insert(1, "\"schema_vers\\u0069on\":1,");
    EXPECT_FALSE(parse_engine_state_json(duplicate));
    auto document = nlohmann::json::parse(encoded.value());
    document["resting_orders"][0][0][2] = 2;
    EXPECT_FALSE(parse_engine_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["resting_orders"].push_back(document["resting_orders"][0]);
    EXPECT_FALSE(parse_engine_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["next_sequence"] = 0;
    EXPECT_FALSE(parse_engine_state_json(document.dump()));
    document = nlohmann::json::parse(encoded.value());
    document["unexpected"] = true;
    EXPECT_FALSE(parse_engine_state_json(document.dump()));
    auto invalid = source.capture_state(); invalid.resting_orders.front().remaining_quantity = 0;
    EXPECT_FALSE(serialize_engine_state_json(invalid));
    EXPECT_TRUE(source.verify_invariants());
}

TEST(EconomyFees, ReservesPerUnitAndTransfersRoundedFeesAcrossPartialFills) {
    auto config = valid_genesis();
    config.version = 6;
    config.allocations = {{1, 1000, 0}, {2, 0, 10}, {3, 0, 0}};
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 3;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(1, 1, basalt::Side::Buy, 50, 4));
    EXPECT_EQ(world.snapshot().accounts.at(1).reserved_cash, 204);
    ASSERT_TRUE(world.submit(2, 2, basalt::Side::Sell, 40, 1));
    auto state = world.snapshot();
    EXPECT_EQ(state.accounts.at(1).cash, 949);
    EXPECT_EQ(state.accounts.at(1).reserved_cash, 153);
    EXPECT_EQ(state.accounts.at(2).cash, 50);
    EXPECT_EQ(state.accounts.at(3).cash, 1);
    ASSERT_EQ(state.trades.size(), 1U);
    EXPECT_EQ(state.trades[0].buyer_fee_minor, 1);
    ASSERT_TRUE(world.accepted_order(1, 1));
    EXPECT_EQ(world.accepted_order(1, 1)->cumulative_buyer_fee_minor, 1U);
    EXPECT_EQ(world.accepted_order(2, 2)->cumulative_buyer_fee_minor, 0U);
    EXPECT_EQ(state.trades[0].fee_recipient_participant_id, 3U);
    const auto revision = state.revision;
    const auto retry = world.submit(2, 2, basalt::Side::Sell, 40, 1);
    ASSERT_TRUE(retry);
    EXPECT_EQ(world.snapshot().revision, revision);
    EXPECT_EQ(world.snapshot().accounts.at(3).cash, 1);
    ASSERT_TRUE(world.submit(2, 3, basalt::Side::Sell, 40, 2));
    state = world.snapshot();
    EXPECT_EQ(state.accounts.at(1).cash, 848);
    EXPECT_EQ(state.accounts.at(1).reserved_cash, 51);
    EXPECT_EQ(state.accounts.at(2).cash, 150);
    EXPECT_EQ(state.accounts.at(3).cash, 2);
    EXPECT_EQ(state.trades.back().buyer_fee_minor, 1);
    EXPECT_EQ(world.accepted_order(1, 1)->cumulative_buyer_fee_minor, 2U);
    ASSERT_TRUE(world.cancel(1, 1));
    EXPECT_EQ(world.snapshot().accounts.at(1).reserved_cash, 0);
    EXPECT_TRUE(world.integrity().ledger_ok);
    EXPECT_TRUE(world.integrity().exchange_ok);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().accounts.at(3).cash, 2);
    EXPECT_EQ(replayed.value()->snapshot().trades.back().buyer_fee_minor, 1);
    EXPECT_EQ(replayed.value()->accepted_order(1, 1)->cumulative_buyer_fee_minor, 2U);
    const auto path = std::filesystem::temp_directory_path() /
        ("basalt-fees-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bcp");
    ASSERT_TRUE(save_checkpoint(world, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().genesis.buyer_fee_bps, 100U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(3).cash, 2);
    EXPECT_EQ(restored.value()->accepted_order(1, 1)->cumulative_buyer_fee_minor, 2U);
    EXPECT_TRUE(std::filesystem::remove(path));
}

TEST(EconomyFees, IncomingBuyReceiptAccumulatesFeesAcrossExecutions) {
    auto config = valid_genesis();
    config.version = 6;
    config.allocations = {{1, 1000, 0}, {2, 0, 10}, {3, 0, 0}};
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 3;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(world.submit(2, 2, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(world.submit(1, 3, basalt::Side::Buy, 50, 2));
    ASSERT_TRUE(world.accepted_order(1, 3));
    EXPECT_EQ(world.accepted_order(1, 3)->cumulative_buyer_fee_minor, 2U);
    EXPECT_EQ(world.accepted_order(2, 1)->cumulative_buyer_fee_minor, 0U);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->accepted_order(1, 3)->cumulative_buyer_fee_minor, 2U);
}

TEST(EconomyFees, RequiresVersionedRecipientAndCoversSplitFillRounding) {
    auto config = valid_genesis();
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 2;
    EXPECT_FALSE(World::create(config));
    config.version = 6;
    ASSERT_TRUE(World::create(config));
    const auto encoded = serialize_genesis_json(config);
    const auto decoded = parse_genesis_json(encoded);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().fee_recipient_participant_id, 2U);
    config.fee_recipient_participant_id = 99;
    EXPECT_FALSE(World::create(config));
    config.fee_recipient_participant_id = 2; config.buyer_fee_bps = 1001;
    EXPECT_FALSE(World::create(config));
    EXPECT_EQ(buyer_fee(101, 100).value(), 2);
    EXPECT_EQ(buyer_reservation_per_unit(101, 100).value(), 103);
    EXPECT_FALSE(buyer_fee(1, 1001));
    EXPECT_EQ(serialize_genesis_json(valid_genesis()).find("buyer_fee_bps"), std::string::npos);
}

TEST(EconomyFees, RecipientMayAlsoBeBuyerOrSellerWithoutBreakingConservation) {
    for (std::uint64_t recipient : {1ULL, 2ULL}) {
        auto config = valid_genesis();
        config.version = 6; config.buyer_fee_bps = 100; config.fee_recipient_participant_id = recipient;
        auto initial = World::create(config); ASSERT_TRUE(initial);
        WorldRuntime world(std::move(initial.value()));
        ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(world.submit_protected(0, 1, 2, basalt::Side::Buy, 50, 1));
        const auto state = world.snapshot();
        EXPECT_EQ(state.accounts.at(1).cash, recipient == 1 ? 950 : 949);
        EXPECT_EQ(state.accounts.at(2).cash, recipient == 2 ? 51 : 50);
        EXPECT_EQ(state.accounts.at(1).reserved_cash, 0);
        EXPECT_EQ(state.trades.back().buyer_fee_minor, 1);
        EXPECT_TRUE(world.integrity().ledger_ok);
        EXPECT_TRUE(world.integrity().exchange_ok);
    }
}

TEST(EconomyFees, InsufficientFeeCoverageDoesNotCommitAndParticipantsDoNotOvercommit) {
    auto config = valid_genesis();
    config.version = 6; config.buyer_fee_bps = 100; config.fee_recipient_participant_id = 2;
    config.allocations = {{1, 50, 0}, {2, 950, 10}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 50, 1));
    const auto before = world.snapshot();
    EXPECT_FALSE(world.submit_protected(0, 1, 2, basalt::Side::Buy, 50, 1));
    EXPECT_EQ(world.snapshot().revision, before.revision);
    EXPECT_EQ(world.snapshot().accounts.at(1).cash, 50);
    EXPECT_EQ(world.snapshot().accounts.at(2).reserved_assets, 1U);
    config.autonomous_demo = true;
    config.participant_model_version = 5;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    auto autonomous = World::create(config); ASSERT_TRUE(autonomous);
    WorldRuntime scheduled(std::move(autonomous.value()));
    ASSERT_TRUE(scheduled.step());
    EXPECT_TRUE(scheduled.snapshot().working_orders.empty());
    EXPECT_TRUE(scheduled.integrity().ledger_ok);
}

TEST(EconomyMarketTotals, RetainsLifetimeTotalsBeyondTradeWindowAndReplays) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    auto empty = world.snapshot().market_totals;
    EXPECT_EQ(empty.execution_count, 0U); EXPECT_EQ(empty.volume, 0U); EXPECT_EQ(empty.notional_minor, 0U);
    for (std::uint64_t i = 0; i < 1001; ++i) {
        const auto seller = i % 2 == 0 ? 2 : 1;
        const auto buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(world.submit(seller, 2 * i + 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(world.submit(buyer, 2 * i + 2, basalt::Side::Buy, 50, 1));
    }
    const auto state = world.snapshot();
    ASSERT_TRUE(state.trades_truncated);
    EXPECT_EQ(state.trades.size(), 1000U);
    EXPECT_EQ(state.market_totals.execution_count, 1001U);
    EXPECT_EQ(state.market_totals.volume, 1001U);
    EXPECT_EQ(state.market_totals.notional_minor, 50050U);
    EXPECT_EQ(state.market_totals.buyer_fees_minor, 0U);
    auto first_page = world.execution_history(1, 0, 2);
    ASSERT_TRUE(first_page); ASSERT_EQ(first_page.value().page.executions.size(), 2U);
    EXPECT_EQ(first_page.value().page.executions[0].trade.trade_id, 1U);
    EXPECT_EQ(first_page.value().page.executions[1].trade.trade_id, 2U);
    EXPECT_EQ(first_page.value().page.next_after, 2U);
    auto boundary = world.execution_history(1, 255, 3);
    ASSERT_TRUE(boundary); ASSERT_EQ(boundary.value().page.executions.size(), 3U);
    EXPECT_EQ(boundary.value().page.executions[0].trade.trade_id, 256U);
    EXPECT_EQ(boundary.value().page.executions[2].trade.trade_id, 258U);
    EXPECT_EQ(boundary.value().page.next_after, 258U);
    auto newest = world.execution_history_reverse(1, std::nullopt, 2);
    ASSERT_TRUE(newest); ASSERT_EQ(newest.value().page.executions.size(), 2U);
    EXPECT_EQ(newest.value().page.executions[0].trade.trade_id, 1001U);
    EXPECT_EQ(newest.value().page.executions[1].trade.trade_id, 1000U);
    EXPECT_EQ(newest.value().page.next_after, 1000U);
    auto reverse_boundary = world.execution_history_reverse(1, 258, 3);
    ASSERT_TRUE(reverse_boundary); ASSERT_EQ(reverse_boundary.value().page.executions.size(), 3U);
    EXPECT_EQ(reverse_boundary.value().page.executions[0].trade.trade_id, 257U);
    EXPECT_EQ(reverse_boundary.value().page.executions[2].trade.trade_id, 255U);
    EXPECT_EQ(reverse_boundary.value().page.next_after, 255U);
    auto participant_boundary = world.participant_execution_history_reverse(1, 1, 258, 3);
    ASSERT_TRUE(participant_boundary); ASSERT_EQ(participant_boundary.value().page.executions.size(), 3U);
    EXPECT_EQ(participant_boundary.value().page.executions[0].trade.trade_id, 257U);
    EXPECT_EQ(participant_boundary.value().page.executions[2].trade.trade_id, 255U);
    EXPECT_EQ(participant_boundary.value().page.next_after, 255U);
    auto no_earlier = world.execution_history_reverse(1, 1, 3);
    ASSERT_TRUE(no_earlier); EXPECT_TRUE(no_earlier.value().page.executions.empty());
    auto past_end = world.execution_history_reverse(1, std::numeric_limits<basalt::TradeId>::max(), 1);
    ASSERT_TRUE(past_end); EXPECT_EQ(past_end.value().page.executions[0].trade.trade_id, 1001U);
    auto final_page = world.execution_history(1, 999, 2);
    ASSERT_TRUE(final_page); ASSERT_EQ(final_page.value().page.executions.size(), 2U);
    EXPECT_EQ(final_page.value().page.executions[1].trade.trade_id, 1001U);
    EXPECT_FALSE(final_page.value().page.next_after);
    EXPECT_FALSE(world.execution_history(999, 0, 1));
    EXPECT_FALSE(world.execution_history(1, 0, 101));
    auto branch = world.clone();
    ASSERT_TRUE(branch->submit(1, 2003, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(branch->submit(2, 2004, basalt::Side::Buy, 50, 1));
    auto branch_page = branch->execution_history(1, 1001, 2);
    ASSERT_TRUE(branch_page); ASSERT_EQ(branch_page.value().page.executions.size(), 1U);
    EXPECT_EQ(branch_page.value().page.executions[0].trade.trade_id, 1002U);
    auto unchanged_page = world.execution_history(1, 1001, 2);
    ASSERT_TRUE(unchanged_page); EXPECT_TRUE(unchanged_page.value().page.executions.empty());
    auto branch_participant = branch->participant_execution_history_reverse(1, 1, std::nullopt, 1);
    ASSERT_TRUE(branch_participant); EXPECT_EQ(branch_participant.value().page.executions[0].trade.trade_id, 1002U);
    auto unchanged_participant = world.participant_execution_history_reverse(1, 1, std::nullopt, 1);
    ASSERT_TRUE(unchanged_participant); EXPECT_EQ(unchanged_participant.value().page.executions[0].trade.trade_id, 1001U);
    auto recovered = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->snapshot().market_totals.notional_minor, 50050U);
    EXPECT_EQ(recovered.value()->snapshot().market_totals.execution_count, 1001U);
    auto replay_page = recovered.value()->execution_history(1, 0, 1);
    ASSERT_TRUE(replay_page); ASSERT_EQ(replay_page.value().page.executions.size(), 1U);
    EXPECT_EQ(replay_page.value().page.executions[0].trade.trade_id, 1U);
    auto restored = WorldRuntime::restore_state_image(world.capture_state_image());
    ASSERT_TRUE(restored);
    auto restored_page = restored.value()->execution_history(1, 1000, 100);
    ASSERT_TRUE(restored_page); ASSERT_EQ(restored_page.value().page.executions.size(), 1U);
    EXPECT_EQ(restored_page.value().page.executions[0].trade.trade_id, 1001U);
    auto restored_reverse = restored.value()->execution_history_reverse(1, 258, 3);
    ASSERT_TRUE(restored_reverse); ASSERT_EQ(restored_reverse.value().page.executions.size(), 3U);
    EXPECT_EQ(restored_reverse.value().page.executions[2].trade.trade_id, 255U);
    auto restored_participant = restored.value()->participant_execution_history_reverse(1, 1, 258, 3);
    ASSERT_TRUE(restored_participant); ASSERT_EQ(restored_participant.value().page.executions.size(), 3U);
    EXPECT_EQ(restored_participant.value().page.executions[2].trade.trade_id, 255U);
    EXPECT_TRUE(recovered.value()->integrity().ledger_ok);
}

TEST(EconomyMarketTotals, ParticipantExecutionIndexSkipsUnrelatedTradesAndSurvivesImageRestore) {
    auto config = valid_genesis();
    config.issued_cash = 1500;
    config.allocations = {{1, 1000, 0}, {2, 0, 10}, {3, 500, 0}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(world.submit(1, 2, basalt::Side::Buy, 50, 1));
    ASSERT_TRUE(world.submit(2, 3, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(world.submit(3, 4, basalt::Side::Buy, 50, 1));
    const auto first = world.participant_execution_history_reverse(1, 1, std::nullopt, 1);
    ASSERT_TRUE(first); ASSERT_EQ(first.value().page.executions.size(), 1U);
    EXPECT_EQ(first.value().page.executions[0].trade.trade_id, 1U);
    EXPECT_FALSE(first.value().page.next_after);
    const auto second = world.participant_execution_history_reverse(3, 1, std::nullopt, 1);
    ASSERT_TRUE(second); ASSERT_EQ(second.value().page.executions.size(), 1U);
    EXPECT_EQ(second.value().page.executions[0].trade.trade_id, 2U);
    auto restored = WorldRuntime::restore_state_image(world.capture_state_image()); ASSERT_TRUE(restored);
    const auto restored_first = restored.value()->participant_execution_history_reverse(1, 1, std::nullopt, 1);
    ASSERT_TRUE(restored_first); ASSERT_EQ(restored_first.value().page.executions.size(), 1U);
    EXPECT_EQ(restored_first.value().page.executions[0].trade.trade_id, 1U);
    EXPECT_FALSE(restored_first.value().page.next_after);
}

TEST(EconomyMarketTotals, ReportsNotionalOverflowWithoutRejectingValidTrades) {
    auto config = valid_genesis();
    config.issued_cash = 1'000'000'000'000'000'000LL;
    config.issued_assets = 1'000'000;
    config.allocations = {{1, config.issued_cash, 0}, {2, 0, config.issued_assets}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    for (std::uint64_t i = 0; i < 19; ++i) {
        const auto seller = i % 2 == 0 ? 2 : 1;
        const auto buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(world.submit(seller, 2 * i + 1, basalt::Side::Sell, 1'000'000'000'000LL, 1'000'000));
        ASSERT_TRUE(world.submit(buyer, 2 * i + 2, basalt::Side::Buy, 1'000'000'000'000LL, 1'000'000));
    }
    const auto totals = world.snapshot().market_totals;
    EXPECT_EQ(totals.execution_count, 19U);
    EXPECT_EQ(totals.volume, 19'000'000U);
    EXPECT_FALSE(totals.notional_minor);
    EXPECT_EQ(totals.buyer_fees_minor, 0U);
    EXPECT_TRUE(world.integrity().ledger_ok);
    EXPECT_TRUE(world.integrity().exchange_ok);
}

TEST(EconomyGenesis, ParsesAndValidatesExplicitGenesisJson) {
    const std::string document = R"({"version":1,"world_id":"world-1","seed":42,"start_time_ns":100,"currency":"BSC","currency_decimals":2,"issued_cash":1000,"instrument_id":1,"asset_symbol":"ORE","tick_size":1,"issued_assets":10,"allocations":[[1,1000,0],[2,0,10]]})";
    const auto parsed = parse_genesis_json(document);
    ASSERT_TRUE(parsed) << parsed.error().message;
    EXPECT_EQ(parsed.value().seed, 42U);
    EXPECT_EQ(parsed.value().allocations.size(), 2U);
    const auto default_json = serialize_genesis_json(default_genesis());
    const auto roundtrip = parse_genesis_json(default_json);
    ASSERT_TRUE(roundtrip) << roundtrip.error().message;
    EXPECT_EQ(serialize_genesis_json(roundtrip.value()), default_json);
    auto invalid = nlohmann::json::parse(document);
    invalid["issued_cash"] = 999;
    EXPECT_FALSE(parse_genesis_json(invalid.dump()));
    invalid = nlohmann::json::parse(document); invalid["participant_model_verison"] = 1;
    EXPECT_FALSE(parse_genesis_json(invalid.dump()));
    EXPECT_FALSE(parse_genesis_json(R"({"version":1,"version":2})"));
    EXPECT_FALSE(parse_genesis_json(std::string(70, '[') + "0" + std::string(70, ']')));
    EXPECT_FALSE(parse_genesis_json("[]"));
    EXPECT_FALSE(parse_genesis_json("{"));
    EXPECT_FALSE(parse_genesis_json(std::string(4U * 1024U * 1024U + 1, ' ')));
}

TEST(EconomyGenesis, DefaultPopulationHasSixStrategiesAndAllocatedSupply) {
    auto config = default_genesis();
    ASSERT_EQ(config.allocations.size(), 100U);
    ASSERT_EQ(config.participants.size(), 100U);
    ASSERT_EQ(config.additional_instruments.size(), 11U);
    EXPECT_EQ(config.additional_instruments[0].symbol, "SLATE");
    std::array<bool, 6> seen{};
    for (const auto& participant : config.participants)
        seen.at(static_cast<std::size_t>(participant.strategy)) = true;
    for (bool present : seen) EXPECT_TRUE(present);
    auto world = World::create(config);
    ASSERT_TRUE(world);
    EXPECT_TRUE(world.value().verify_invariants());
}

TEST(EconomyParticipants, EmeraldMarketPreservesSupplyAndResumesAfterCompaction) {
    std::ifstream file(std::filesystem::path(BASALT_SOURCE_DIR) / "frontend/src/emerald-genesis.json");
    ASSERT_TRUE(file);
    const std::string text((std::istreambuf_iterator<char>(file)), {});
    const auto genesis = parse_genesis_json(text);
    ASSERT_TRUE(genesis);
    for (const auto seed : {42U, 713U}) {
        SCOPED_TRACE(seed);
        auto config = genesis.value();
        config.seed = seed;
        auto initial = World::create(config);
        ASSERT_TRUE(initial);
        WorldRuntime world(std::move(initial.value()));
        for (int i = 1; i <= 1200; ++i) {
            ASSERT_TRUE(world.step()) << i;
            if (i == 600) ASSERT_TRUE(world.compact_checkpoint());
            if (i % 200 != 0) continue;
            const auto state = world.snapshot();
            const auto integrity = world.integrity();
            ASSERT_TRUE(integrity.ledger_ok && integrity.exchange_ok);
            ASSERT_FALSE(state.trades.empty());
            ASSERT_FALSE(state.additional_markets.at(2).trades.empty());
            std::int64_t cash = 0;
            std::uint64_t diamonds = 0, netherite = 0;
            for (const auto& [id, account] : state.accounts) {
                cash += account.cash;
                diamonds += account.asset_quantity;
                netherite += account.additional_assets.at(2).quantity;
            }
            EXPECT_EQ(cash, 9216);
            EXPECT_EQ(diamonds, 512U);
            EXPECT_EQ(netherite, 64U);
            EXPECT_EQ(state.accounts.at(1).cash, 1024);
        }
        auto replay = WorldRuntime::replay(world.journal());
        ASSERT_TRUE(replay);
        ASSERT_TRUE(replay.value()->step());
        ASSERT_TRUE(world.step());
        const auto expected = serialize_runtime_state_json(world.capture_state_image());
        const auto actual = serialize_runtime_state_json(replay.value()->capture_state_image());
        ASSERT_TRUE(expected && actual);
        EXPECT_TRUE(expected.value() == actual.value());
    }
}

TEST(EconomyParticipants, DefaultPopulationTradesAndReplaysOverMultipleSchedules) {
    auto world = World::create(default_genesis());
    ASSERT_TRUE(world);
    WorldRuntime runtime(std::move(world.value()));
    for (int i = 0; i < 200; ++i) ASSERT_TRUE(runtime.step()) << "step " << i;
    const auto state = runtime.snapshot();
    ASSERT_FALSE(state.trades.empty());
    ASSERT_FALSE(state.additional_markets.at(9002).trades.empty());
    const auto& secondary_trade = state.additional_markets.at(9002).trades.front().trade;
    const auto secondary_order = runtime.accepted_order(std::stoull(state.additional_markets.at(9002).trades.front().buyer_account_id), secondary_trade.buy_order_id);
    ASSERT_TRUE(secondary_order);
    EXPECT_EQ(secondary_order->command.instrument_id, 9002U);
    std::int64_t cash = 0;
    std::uint64_t assets = 0;
    for (const auto& [id, account] : state.accounts) {
        cash += account.cash;
        assets += account.asset_quantity;
        EXPECT_LE(account.reserved_cash, account.cash);
        EXPECT_LE(account.reserved_assets, account.asset_quantity);
    }
    EXPECT_EQ(cash, state.genesis.issued_cash);
    EXPECT_EQ(assets, state.genesis.issued_assets);
    std::uint64_t slate = 0;
    for (const auto& [id, account] : state.accounts) slate += account.additional_assets.at(9002).quantity;
    EXPECT_EQ(slate, state.genesis.additional_instruments[0].issued_assets);
    for (const auto& instrument : state.genesis.additional_instruments) {
        std::uint64_t supply = 0;
        for (const auto& [id, account] : state.accounts) supply += account.additional_assets.at(instrument.instrument_id).quantity;
        EXPECT_EQ(supply, instrument.issued_assets);
    }
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    const auto restored = replayed.value()->snapshot();
    ASSERT_EQ(restored.trades.size(), state.trades.size());
    for (std::size_t i = 0; i < state.trades.size(); ++i)
        EXPECT_EQ(restored.trades[i].trade, state.trades[i].trade);
    EXPECT_EQ(restored.accounts.at(1).cash, state.accounts.at(1).cash);
    const auto& actual_secondary = state.additional_markets.at(9002).trades;
    const auto& replayed_secondary = restored.additional_markets.at(9002).trades;
    ASSERT_EQ(actual_secondary.size(), replayed_secondary.size());
    for (std::size_t i = 0; i < actual_secondary.size(); ++i)
        EXPECT_EQ(actual_secondary[i].trade, replayed_secondary[i].trade);
}

TEST(EconomyEvents, PresetScenariosAreExplicitAndValid) {
    EXPECT_FALSE(scenario_genesis("unknown"));
    auto normal = scenario_genesis("normal");
    ASSERT_TRUE(normal);
    EXPECT_TRUE(normal->events.empty());
    for (const auto name : {"positive-sentiment", "sector-shock", "liquidity-contraction", "high-volatility"}) {
        auto scenario = scenario_genesis(name);
        ASSERT_TRUE(scenario);
        EXPECT_EQ(scenario->scenario_name, name);
        ASSERT_FALSE(scenario->events.empty());
        EXPECT_TRUE(World::create(*scenario));
        for (const auto& event : scenario->events) {
            EXPECT_EQ(event.start_step, 40U);
            EXPECT_EQ(event.duration_steps, 120U);
            if (std::string_view(name) == "liquidity-contraction") EXPECT_EQ(event.cadence_multiplier, 4U);
            if (std::string_view(name) == "high-volatility") EXPECT_EQ(event.jitter_ticks, 8U);
            if (std::string_view(name) == "sector-shock") EXPECT_LT(event.reference_delta_ticks, 0);
        }
    }
}

TEST(EconomyEvents, ScheduledReferenceShiftChangesOrdersWithoutCreatingTrades) {
    auto config = valid_genesis();
    config.version = 5;
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 9;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    config.events = {{1, "Demand shift", 1, 2, 2, 10}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.snapshot().book.bids.at(0).price, 49);
    ASSERT_TRUE(runtime.step());
    auto state = runtime.snapshot();
    EXPECT_EQ(state.book.bids.at(0).price, 59);
    EXPECT_EQ(state.book.asks.at(0).price, 61);
    EXPECT_TRUE(state.trades.empty());
    EXPECT_EQ(state.accounts.at(1).cash, 500);
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.snapshot().book.bids.at(0).price, 59);
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.snapshot().book.bids.at(0).price, 49);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().book.bids.at(0).price, 49);
    config.participant_model_version = 8;
    EXPECT_FALSE(World::create(config));
    config.participant_model_version = 9;
    config.events[0].instrument_id = 999;
    EXPECT_FALSE(World::create(config));
    config.events[0].instrument_id = 1;
    config.events[0].duration_steps = 0;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyEvents, CadenceAndJitterAffectDecisionsDeterministically) {
    auto config = valid_genesis();
    config.version = 5;
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 9;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    config.events = {{1, "Contraction and volatility", 1, 1, 3, 0, 2, 5}};
    auto first = World::create(config), second = World::create(config);
    ASSERT_TRUE(first); ASSERT_TRUE(second);
    WorldRuntime left(std::move(first.value())), right(std::move(second.value()));
    ASSERT_TRUE(left.step()); ASSERT_TRUE(right.step());
    EXPECT_TRUE(left.snapshot().book.bids.empty());
    ASSERT_TRUE(left.step()); ASSERT_TRUE(right.step());
    const auto quote = left.snapshot().book.bids.at(0).price;
    EXPECT_GE(quote, 44);
    EXPECT_LE(quote, 54);
    EXPECT_EQ(quote, right.snapshot().book.bids.at(0).price);
    ASSERT_TRUE(left.step()); ASSERT_TRUE(right.step());
    EXPECT_TRUE(left.snapshot().book.bids.empty());
    ASSERT_TRUE(left.step()); ASSERT_TRUE(right.step());
    EXPECT_EQ(left.snapshot().book.bids.at(0).price, 49);
    EXPECT_TRUE(left.snapshot().trades.empty());
    auto replayed = WorldRuntime::replay(left.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().book.bids.at(0).price, 49);
    config.events[0].cadence_multiplier = 0;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyEvents, EventsAffectOnlyTheirTargetMarket) {
    auto config = valid_genesis();
    config.version = 5;
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 10}, {2, 10}}}};
    config.autonomous_demo = true;
    config.participant_model_version = 9;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker},
                           {2, 1, 0, 50, 20, ParticipantStrategy::MarketMaker, 2}};
    config.events = {{1, "Copper shift", 2, 1, 1, 5}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    const auto state = runtime.snapshot();
    EXPECT_EQ(state.book.bids.at(0).price, 49);
    EXPECT_EQ(state.additional_markets.at(2).book.bids.at(0).price, 108);
    EXPECT_TRUE(state.trades.empty());
    EXPECT_TRUE(state.additional_markets.at(2).trades.empty());
}

TEST(EconomyEvents, EventConfigurationSurvivesCheckpointAndContinues) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-events-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.version = 5;
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 9;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    config.scenario_name = "test-scenario";
    config.events = {{1, "Demand shift", 1, 2, 2, -5, 1, 3}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    ASSERT_EQ(restored.value()->snapshot().genesis.events.size(), 1U);
    EXPECT_EQ(restored.value()->snapshot().genesis.events[0].jitter_ticks, 3U);
    EXPECT_EQ(restored.value()->snapshot().genesis.scenario_name, "test-scenario");
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(restored.value()->step());
    EXPECT_EQ(restored.value()->snapshot().book.bids.at(0).price, runtime.snapshot().book.bids.at(0).price);
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyGenesis, IndicesRequireKnownDistinctConstituents) {
    auto config = default_genesis();
    ASSERT_EQ(config.indices.size(), 3U);
    ASSERT_TRUE(World::create(config));
    config.indices[0].company_ids.push_back(config.indices[0].company_ids[0]);
    EXPECT_FALSE(World::create(config));
    config = default_genesis();
    config.indices[0].company_ids[0] = 99999;
    EXPECT_FALSE(World::create(config));
    config = default_genesis();
    config.version = 3;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyCompanies, IndexUsesCommittedCapitalizationAndRequiresAllPrices) {
    auto config = valid_genesis();
    config.version = 4;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    config.companies = {{1, "Ore Works", "Materials", 1, 75}, {2, "Copper Labs", "Technology", 2, 25}};
    config.indices = {{1, "Test", 10000, {1, 2}}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    auto observe = [&] { const auto state = runtime.snapshot(); return observe_indices(state.genesis.indices, observe_companies(state)); };
    ASSERT_EQ(observe()[0].status, "MISSING_PRICES");
    ASSERT_TRUE(runtime.submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(runtime.submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    EXPECT_EQ(observe()[0].priced_companies, 1U);
    EXPECT_FALSE(observe()[0].value);
    ASSERT_TRUE(runtime.submit(2, 3, basalt::Side::Sell, 60, 1));
    ASSERT_TRUE(runtime.submit(1, 4, basalt::Side::Buy, 60, 1));
    const auto observation = observe()[0];
    ASSERT_TRUE(observation.value);
    EXPECT_EQ(*observation.value, 8000U);
    EXPECT_EQ(observation.status, "AVAILABLE");
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    const auto recovered = replayed.value()->snapshot();
    EXPECT_EQ(observe_indices(recovered.genesis.indices, observe_companies(recovered))[0].value, observation.value);
}

TEST(EconomyCompanies, IndexHistoryUsesFinalizedRetainedConstituentCloses) {
    auto config = valid_genesis(); config.version = 4;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    config.companies = {{1, "Ore Works", "Materials", 1, 75}, {2, "Copper Labs", "Materials", 2, 25}};
    config.indices = {{1, "Test", 10000, {1, 2}}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 60, 1));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 60, 1));
    EXPECT_TRUE(observe_index_history(runtime.snapshot(), config.indices[0]).points.empty());
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit_instrument(2, 2, 3, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(runtime.submit_instrument(2, 1, 4, basalt::Side::Buy, 40, 1));
    auto first = observe_index_history(runtime.snapshot(), config.indices[0]);
    ASSERT_EQ(first.points.size(), 1U); EXPECT_EQ(first.points[0].status, "MISSING_PRICES");
    auto sector = observe_sector_history(runtime.snapshot(), "Materials");
    ASSERT_EQ(sector.points.size(), 1U); EXPECT_EQ(sector.points[0].status, "MISSING_PRICES");
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(runtime.step());
    auto snapshot = runtime.snapshot();
    auto history = observe_index_history(snapshot, config.indices[0]);
    ASSERT_EQ(history.points.size(), 2U); ASSERT_TRUE(history.points[1].value);
    EXPECT_EQ(*history.points[1].value, 8000U); EXPECT_EQ(history.points[1].priced_companies, 2U);
    sector = observe_sector_history(snapshot, "Materials");
    ASSERT_EQ(sector.points.size(), 2U); ASSERT_TRUE(sector.points[1].value);
    EXPECT_EQ(*sector.points[1].value, 1400U); EXPECT_EQ(sector.points[1].priced_companies, 2U);
    auto replayed = WorldRuntime::replay(runtime.journal()); ASSERT_TRUE(replayed);
    EXPECT_EQ(observe_index_history(replayed.value()->snapshot(), config.indices[0]).points[1].value, history.points[1].value);
    EXPECT_EQ(observe_sector_history(replayed.value()->snapshot(), "Materials").points[1].value, sector.points[1].value);
    snapshot.bars.clear(); snapshot.bars_truncated = true;
    history = observe_index_history(snapshot, config.indices[0]);
    ASSERT_TRUE(history.source_history_truncated); ASSERT_EQ(history.points.size(), 1U);
    EXPECT_EQ(history.points[0].status, "MISSING_PRICES");
    sector = observe_sector_history(snapshot, "Materials");
    ASSERT_TRUE(sector.source_history_truncated); ASSERT_EQ(sector.points.size(), 1U);
    EXPECT_EQ(sector.points[0].status, "MISSING_PRICES");
    constexpr basalt::TimestampNs minute = 60'000'000'000LL;
    snapshot.bars.clear();
    for (int i = 0; i < 110; ++i) snapshot.bars.push_back({i * minute, 60, 60, 60, 60, 1, 1});
    snapshot.virtual_time_ns = 111 * minute;
    history = observe_index_history(snapshot, config.indices[0]);
    EXPECT_TRUE(history.earlier_points_omitted); ASSERT_EQ(history.points.size(), 100U);
    EXPECT_EQ(history.points.front().start_ns, 10 * minute);
    sector = observe_sector_history(snapshot, "Materials");
    EXPECT_TRUE(sector.earlier_points_omitted); ASSERT_EQ(sector.points.size(), 100U);
    snapshot.genesis.issued_assets = UINT64_MAX;
    sector = observe_sector_history(snapshot, "Materials");
    EXPECT_EQ(sector.points.back().status, "OVERFLOW"); EXPECT_FALSE(sector.points.back().value);
}

TEST(EconomyRuntime, ProtectedImmediateOrdersSettleAndReleaseUnfilledReservations) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 40, 2));
    ASSERT_TRUE(world.submit(2, 2, basalt::Side::Sell, 60, 3));
    const auto buy = world.submit_protected(0, 1, 3, basalt::Side::Buy, 50, 4);
    ASSERT_TRUE(buy);
    EXPECT_EQ(buy.value().filled_quantity, 2U);
    EXPECT_EQ(buy.value().remaining_quantity, 0U);
    EXPECT_EQ(buy.value().status, basalt::OrderStatus::Cancelled);
    auto snapshot = world.snapshot();
    EXPECT_EQ(snapshot.accounts.at(1).cash, 920);
    EXPECT_EQ(snapshot.accounts.at(1).reserved_cash, 0);
    EXPECT_EQ(snapshot.accounts.at(1).asset_quantity, 2U);
    EXPECT_EQ(snapshot.accounts.at(2).cash, 80);
    EXPECT_EQ(snapshot.accounts.at(2).asset_quantity, 8U);
    EXPECT_EQ(snapshot.accounts.at(2).reserved_assets, 3U);
    ASSERT_EQ(snapshot.working_orders.size(), 1U);
    EXPECT_EQ(snapshot.working_orders[0].id, 2U);
    const auto receipt = world.accepted_order(1, 3);
    ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->command.kind, WorldCommandKind::SubmitProtected);
    EXPECT_EQ(receipt->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(receipt->cumulative_filled, 2U);
    const auto revision = snapshot.revision;
    EXPECT_TRUE(world.submit_protected(0, 1, 3, basalt::Side::Buy, 50, 4));
    EXPECT_FALSE(world.submit(1, 3, basalt::Side::Buy, 50, 4));
    EXPECT_EQ(world.snapshot().revision, revision);
    const auto empty = world.submit_protected(0, 1, 4, basalt::Side::Buy, 50, 1);
    ASSERT_TRUE(empty); EXPECT_EQ(empty.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(world.snapshot().accounts.at(1).reserved_cash, 0);
    ASSERT_TRUE(world.submit(1, 5, basalt::Side::Sell, 45, 1));
    const auto self = world.submit_protected(0, 1, 6, basalt::Side::Buy, 50, 1);
    ASSERT_TRUE(self); EXPECT_EQ(self.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_FALSE(self.value().stp_cancellations.empty());
    EXPECT_EQ(world.snapshot().accounts.at(1).reserved_cash, 0);
    ASSERT_TRUE(world.submit(2, 7, basalt::Side::Sell, 42, 1));
    const auto partial_self = world.submit_protected(0, 1, 8, basalt::Side::Buy, 50, 2);
    ASSERT_TRUE(partial_self);
    EXPECT_EQ(partial_self.value().filled_quantity, 1U);
    EXPECT_EQ(partial_self.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_FALSE(partial_self.value().stp_cancellations.empty());
    EXPECT_EQ(world.snapshot().accounts.at(1).reserved_cash, 0);
    EXPECT_TRUE(world.integrity().ledger_ok);
    EXPECT_TRUE(world.integrity().exchange_ok);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().accounts.at(1).cash, world.snapshot().accounts.at(1).cash);
    EXPECT_EQ(replayed.value()->accepted_order(1, 3)->command.kind, WorldCommandKind::SubmitProtected);
    const auto path = std::filesystem::temp_directory_path() /
        ("basalt-protected-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bcp");
    ASSERT_TRUE(save_checkpoint(world, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored) << restored.error().message;
    EXPECT_EQ(restored.value()->accepted_order(1, 3)->cumulative_filled, 2U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).reserved_cash, 0);
    basalt::persistence::CheckpointStore store(path);
    const auto stored = store.load();
    ASSERT_TRUE(stored);
    auto document = nlohmann::json::parse(stored.value().state_blob);
    EXPECT_EQ(document.at("schema_version"), 3);
    document["schema_version"] = 2;
    auto forged = stored.value(); forged.state_blob = document.dump();
    ASSERT_TRUE(store.save(forged));
    EXPECT_FALSE(load_checkpoint(path));
    ASSERT_TRUE(store.save(stored.value()));
    EXPECT_TRUE(load_checkpoint(path));
    EXPECT_TRUE(std::filesystem::remove(path));
}

TEST(EconomyRuntime, ProtectedSellHonorsMinimumAndReleasesUnfilledInventory) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(1, 1, basalt::Side::Buy, 60, 2));
    ASSERT_TRUE(world.submit(1, 2, basalt::Side::Buy, 40, 3));
    const auto sell = world.submit_protected(0, 2, 3, basalt::Side::Sell, 50, 4);
    ASSERT_TRUE(sell);
    EXPECT_EQ(sell.value().filled_quantity, 2U);
    EXPECT_EQ(sell.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(sell.value().remaining_quantity, 0U);
    const auto snapshot = world.snapshot();
    EXPECT_EQ(snapshot.accounts.at(1).cash, 880);
    EXPECT_EQ(snapshot.accounts.at(1).reserved_cash, 120);
    EXPECT_EQ(snapshot.accounts.at(2).cash, 120);
    EXPECT_EQ(snapshot.accounts.at(2).asset_quantity, 8U);
    EXPECT_EQ(snapshot.accounts.at(2).reserved_assets, 0U);
    ASSERT_EQ(snapshot.working_orders.size(), 1U);
    EXPECT_EQ(snapshot.working_orders[0].id, 2U);
    const auto revision = snapshot.revision;
    EXPECT_FALSE(world.submit_protected(0, 1, 4, basalt::Side::Buy, 500, 2));
    EXPECT_FALSE(world.submit_protected(0, 2, 5, basalt::Side::Sell, 50, 9));
    EXPECT_EQ(world.snapshot().revision, revision);
    EXPECT_TRUE(world.integrity().ledger_ok);
    EXPECT_TRUE(world.integrity().exchange_ok);
}

TEST(EconomyRuntime, ProtectedBuySettlesMultipleCounterpartiesAtRestingPrices) {
    auto config = valid_genesis();
    config.allocations = {{1, 1000, 0}, {2, 0, 5}, {3, 0, 5}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 40, 2));
    ASSERT_TRUE(world.submit(3, 2, basalt::Side::Sell, 45, 3));
    const auto buy = world.submit_protected(0, 1, 3, basalt::Side::Buy, 45, 6);
    ASSERT_TRUE(buy);
    EXPECT_EQ(buy.value().filled_quantity, 5U);
    EXPECT_EQ(buy.value().status, basalt::OrderStatus::Cancelled);
    ASSERT_EQ(buy.value().trades.size(), 2U);
    EXPECT_EQ(buy.value().trades[0].trade.price, 40);
    EXPECT_EQ(buy.value().trades[1].trade.price, 45);
    const auto state = world.snapshot();
    EXPECT_EQ(state.accounts.at(1).cash, 785);
    EXPECT_EQ(state.accounts.at(1).asset_quantity, 5U);
    EXPECT_EQ(state.accounts.at(1).reserved_cash, 0);
    EXPECT_EQ(state.accounts.at(2).cash, 80);
    EXPECT_EQ(state.accounts.at(3).cash, 135);
    EXPECT_TRUE(world.integrity().ledger_ok);
    EXPECT_TRUE(world.integrity().exchange_ok);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().accounts.at(3).cash, 135);
}

TEST(EconomyRuntime, ProtectedOrdersUseTheSelectedInstrumentAndItsTickSize) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 2));
    EXPECT_FALSE(world.submit_protected(2, 1, 2, basalt::Side::Buy, 41, 3));
    const auto buy = world.submit_protected(2, 1, 2, basalt::Side::Buy, 42, 3);
    ASSERT_TRUE(buy);
    EXPECT_EQ(buy.value().filled_quantity, 2U);
    EXPECT_EQ(buy.value().status, basalt::OrderStatus::Cancelled);
    const auto state = world.snapshot();
    EXPECT_EQ(state.accounts.at(1).asset_quantity, 0U);
    EXPECT_EQ(state.accounts.at(1).additional_assets.at(2).quantity, 7U);
    EXPECT_EQ(state.accounts.at(2).additional_assets.at(2).quantity, 13U);
    EXPECT_EQ(state.accounts.at(1).reserved_cash, 0);
    EXPECT_EQ(state.market_totals.execution_count, 0U);
    EXPECT_EQ(state.additional_markets.at(2).market_totals.execution_count, 1U);
    EXPECT_EQ(state.additional_markets.at(2).market_totals.volume, 2U);
    EXPECT_EQ(state.additional_markets.at(2).market_totals.notional_minor, 80U);
    EXPECT_TRUE(world.integrity().ledger_ok);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->accepted_order(1, 2)->command.instrument_id, 2U);
    EXPECT_EQ(replayed.value()->snapshot().accounts.at(1).additional_assets.at(2).quantity, 7U);
    EXPECT_EQ(replayed.value()->snapshot().additional_markets.at(2).market_totals.notional_minor, 80U);
}

TEST(EconomyGenesis, CompaniesReferenceUniqueIssuedInstruments) {
    auto config = default_genesis();
    ASSERT_EQ(config.companies.size(), 12U);
    std::set<std::string> sectors;
    for (const auto& company : config.companies) sectors.insert(company.sector);
    EXPECT_EQ(sectors.size(), 6U);
    ASSERT_TRUE(World::create(config));
    config.companies[1].instrument_id = config.companies[0].instrument_id;
    EXPECT_FALSE(World::create(config));
    config = default_genesis();
    config.companies[1].instrument_id = 123456;
    EXPECT_FALSE(World::create(config));
    config = default_genesis();
    config.companies[0].sector.clear();
    EXPECT_FALSE(World::create(config));
    config = default_genesis();
    config.version = 2;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyPortfolios, MarksHoldingsAtExecutionsAndReportsMissingPrices) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 4));
    ASSERT_TRUE(runtime.submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(runtime.submit(1, 3, basalt::Side::Buy, 10, 10));
    auto portfolios = observe_portfolios(runtime.snapshot());
    ASSERT_EQ(portfolios.size(), 2U);
    EXPECT_EQ(portfolios[0].available_cash, 820);
    ASSERT_TRUE(portfolios[0].asset_value);
    EXPECT_EQ(*portfolios[0].asset_value, 280U);
    ASSERT_TRUE(portfolios[0].total_value);
    EXPECT_EQ(*portfolios[0].total_value, 1200U);
    ASSERT_TRUE(portfolios[0].largest_position_instrument_id);
    EXPECT_EQ(*portfolios[0].largest_position_instrument_id, 2U);
    EXPECT_EQ(*portfolios[0].largest_position_value, 280U);
    EXPECT_EQ(portfolios[0].sector_values.at(""), 280U);
    EXPECT_TRUE(portfolios[1].sector_values.empty());
    EXPECT_FALSE(portfolios[1].total_value);
    EXPECT_FALSE(portfolios[1].largest_position_value);
    ASSERT_EQ(portfolios[1].unpriced_instruments.size(), 1U);
    EXPECT_EQ(portfolios[1].unpriced_instruments[0], 1U);
    auto overflow = runtime.snapshot();
    overflow.accounts.at(1).additional_assets.at(2).quantity = std::numeric_limits<std::uint64_t>::max();
    portfolios = observe_portfolios(overflow);
    EXPECT_TRUE(portfolios[0].overflow);
    EXPECT_FALSE(portfolios[0].total_value);
    EXPECT_FALSE(portfolios[0].largest_position_value);

    auto tie = runtime.snapshot();
    tie.accounts.at(1).asset_quantity = 7;
    tie.trades.push_back(tie.additional_markets.at(2).trades.back());
    tie.genesis.companies = {{1, "Iron", "Materials", 1, 10}, {2, "Copper", "Materials", 2, 10}};
    portfolios = observe_portfolios(tie);
    ASSERT_TRUE(portfolios[0].largest_position_instrument_id);
    EXPECT_EQ(*portfolios[0].largest_position_instrument_id, 1U);
    EXPECT_EQ(*portfolios[0].largest_position_value, 280U);
    EXPECT_EQ(portfolios[0].sector_values.at("Materials"), 560U);
    tie.accounts.at(1).asset_quantity = 0;
    tie.accounts.at(1).additional_assets.at(2).quantity = 0;
    portfolios = observe_portfolios(tie);
    EXPECT_EQ(*portfolios[0].asset_value, 0U);
    EXPECT_FALSE(portfolios[0].largest_position_instrument_id);
    EXPECT_FALSE(portfolios[0].largest_position_value);
}

TEST(EconomyCompanies, FreshnessUsesVirtualTimeAndIdentifiesStalePortfolioMarks) {
    auto config = valid_genesis();
    config.version = 3;
    config.companies = {{1, "Issuer", "Materials", 1, 50}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 1));
    auto snapshot = runtime.snapshot();
    auto company = observe_companies(snapshot);
    ASSERT_TRUE(company[0].price_age);
    EXPECT_EQ(*company[0].price_age, 0U);
    snapshot.virtual_time_ns += static_cast<std::int64_t>(price_stale_after_ns);
    EXPECT_TRUE(observe_portfolios(snapshot)[0].stale_instruments.empty());
    ++snapshot.virtual_time_ns;
    company = observe_companies(snapshot);
    EXPECT_EQ(*company[0].price_age, price_stale_after_ns + 1);
    EXPECT_EQ(observe_sectors(company)[0].stale_companies, 1U);
    EXPECT_EQ(observe_indices({{1, "Index", 100, {1}}}, company)[0].stale_companies, 1U);
    EXPECT_EQ(observe_portfolios(snapshot)[0].stale_instruments, (std::vector<std::uint64_t>{1}));
    snapshot.virtual_time_ns = 0;
    EXPECT_FALSE(observe_companies(snapshot)[0].price_age);
    EXPECT_EQ(observe_portfolios(snapshot)[0].unknown_age_instruments, (std::vector<std::uint64_t>{1}));
}

TEST(EconomyCompanies, IndexRoundsDownAndReportsOverflow) {
    const std::vector<IndexGenesis> indices{{1, "Test", 100, {1}}};
    std::vector<CompanyObservation> companies{{{1, "Issuer", "Sector", 1, 3}, 1, 3, 1, 1, false, {}}};
    auto result = observe_indices(indices, companies);
    ASSERT_TRUE(result[0].value);
    EXPECT_EQ(*result[0].value, 33U);
    companies[0].market_cap = std::numeric_limits<std::uint64_t>::max();
    result = observe_indices(indices, companies);
    EXPECT_FALSE(result[0].value);
    EXPECT_EQ(result[0].status, "OVERFLOW");
}

TEST(EconomyCompanies, IndexComputesLargeIntermediateProductsWithoutFalseOverflow) {
    auto config = valid_genesis();
    config.version = 4;
    config.issued_cash = 30'000'000'000LL;
    config.tick_size = 3;
    config.issued_assets = 1'000'000'001ULL;
    config.allocations = {{1, config.issued_cash, 0}, {2, 0, config.issued_assets}};
    config.additional_instruments = {{2, "COPPER", 7, 1'000'000'003ULL, {{2, 1'000'000'003ULL}}}};
    config.companies = {{1, "First", "Sector", 1, 3'000'000'001U}, {2, "Second", "Sector", 2, 1'300'000'001U}};
    config.indices = {{1, "Large index", 10000, {1, 2}}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial) << initial.error().message;
    WorldRuntime world(std::move(initial.value()));
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 9'000'000'006LL, 1));
    ASSERT_TRUE(world.submit(1, 2, basalt::Side::Buy, 9'000'000'006LL, 1));
    ASSERT_TRUE(world.submit_instrument(2, 2, 3, basalt::Side::Sell, 9'100'000'007LL, 1));
    ASSERT_TRUE(world.submit_instrument(2, 1, 4, basalt::Side::Buy, 9'100'000'007LL, 1));
    const auto snapshot = world.snapshot();
    const auto index = observe_indices(config.indices, observe_companies(snapshot));
    ASSERT_EQ(index.size(), 1U);
    EXPECT_EQ(index[0].status, "AVAILABLE");
    ASSERT_TRUE(index[0].value);
    EXPECT_EQ(*index[0].value, 10000U);
    EXPECT_TRUE(world.integrity().ledger_ok);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(observe_indices(config.indices, observe_companies(replayed.value()->snapshot()))[0].value, index[0].value);
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    EXPECT_EQ(detail::multiply_divide_floor(max, max, max), max);
    EXPECT_EQ(detail::multiply_divide_floor(max, 2, max), 2U);
    EXPECT_FALSE(detail::multiply_divide_floor(max, max, max - 1));
    EXPECT_FALSE(detail::multiply_divide_floor(1, 1, 0));
    // Expected values were calculated with arbitrary-precision integer arithmetic.
    const std::uint64_t cases[][4] = {
        {13452006007463192159ULL, 3396758712695604532ULL, 17905047085192307018ULL, 2551974222222127642ULL},
        {11779078857161681859ULL, 10736878703714320593ULL, 13092028272521791647ULL, 9660118226010374641ULL},
        {6525481354559065474ULL, 5621828027872811978ULL, 14751121906571634479ULL, 2486938566894925162ULL},
        {8210646622684721362ULL, 14051901005578343147ULL, 17793746984432387460ULL, 6484030240212628267ULL},
        {10241617500907633778ULL, 8528512954364335552ULL, 14363453501420738805ULL, 6081111866411206413ULL},
        {16896237134652740254ULL, 17105831518866046995ULL, 17858067615817547327ULL, 16184516261556678040ULL},
        {3237505378071700303ULL, 5472844253516858241ULL, 7253772735942898600ULL, 2442641002014583488ULL},
        {11110605534278714966ULL, 867325043464912521ULL, 17408327619438486000ULL, 553557276643821241ULL},
    };
    for (const auto& example : cases)
        EXPECT_EQ(detail::multiply_divide_floor(example[0], example[1], example[2]), example[3]);
    std::uint64_t state = 42;
    for (int i = 0; i < 2000; ++i) {
        state = state * 6364136223846793005ULL + 1;
        const auto a = state % 1'000'000'000ULL;
        state = state * 6364136223846793005ULL + 1;
        const auto b = state % 1'000'000'000ULL;
        state = state * 6364136223846793005ULL + 1;
        const auto divisor = state % 1'000'000'000ULL + 1;
        EXPECT_EQ(detail::multiply_divide_floor(a, b, divisor), a * b / divisor);
    }
}

TEST(EconomyCompanies, SectorTotalsRequireAllConstituentPricesAndCheckOverflow) {
    std::vector<CompanyObservation> companies{
        {{1, "First", "Materials", 1, 50}, 10, 50, 40, 400, false, {}},
        {{2, "Second", "Materials", 2, 50}, 20, 50, {}, {}, false, {}}};
    auto sectors = observe_sectors(companies);
    ASSERT_EQ(sectors.size(), 1U);
    EXPECT_EQ(sectors[0].company_count, 2U);
    EXPECT_EQ(sectors[0].priced_companies, 1U);
    EXPECT_FALSE(sectors[0].market_cap);
    companies[1].last_trade_price = 30;
    companies[1].market_cap = 600;
    sectors = observe_sectors(companies);
    ASSERT_TRUE(sectors[0].market_cap);
    EXPECT_EQ(*sectors[0].market_cap, 1000U);
    companies[1].market_cap = std::numeric_limits<std::uint64_t>::max();
    sectors = observe_sectors(companies);
    EXPECT_FALSE(sectors[0].market_cap);
    EXPECT_TRUE(sectors[0].market_cap_overflow);
}

TEST(EconomyCompanies, ValuationRequiresActualExecutionAndTracksEachMarket) {
    auto config = valid_genesis();
    config.version = 3;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    config.companies = {{1, "Ore Works", "Materials", 1, 75}, {2, "Copper Labs", "Technology", 2, 25}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    auto observations = observe_companies(runtime.snapshot());
    ASSERT_EQ(observations.size(), 2U);
    EXPECT_FALSE(observations[0].last_trade_price);
    EXPECT_FALSE(observations[0].market_cap);
    EXPECT_EQ(observations[0].fundamental_reference, 75);
    ASSERT_TRUE(runtime.submit_instrument(2, 2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(runtime.submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    observations = observe_companies(runtime.snapshot());
    EXPECT_FALSE(observations[0].market_cap);
    ASSERT_TRUE(observations[1].last_trade_price);
    EXPECT_EQ(*observations[1].last_trade_price, 40);
    ASSERT_TRUE(observations[1].market_cap);
    EXPECT_EQ(*observations[1].market_cap, 800U);
    EXPECT_EQ(observations[1].fundamental_reference, 50);
    auto overflow = runtime.snapshot();
    overflow.genesis.additional_instruments[0].issued_assets = std::numeric_limits<std::uint64_t>::max();
    observations = observe_companies(overflow);
    EXPECT_FALSE(observations[1].market_cap);
    EXPECT_TRUE(observations[1].market_cap_overflow);
}

TEST(EconomyCompanies, BreadthComparesCommittedExecutionsAndDisclosesMissingAndStalePrices) {
    auto config = valid_genesis();
    config.version = 3;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    config.companies = {{1, "Ore Works", "Materials", 1, 75}, {2, "Copper Labs", "Technology", 2, 25}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime world(std::move(initial.value()));
    EXPECT_EQ(observe_market_breadth(world.snapshot()).unavailable, 2U);
    ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(world.submit(1, 2, basalt::Side::Buy, 40, 1));
    EXPECT_EQ(observe_market_breadth(world.snapshot()).unavailable, 2U);
    ASSERT_TRUE(world.submit(2, 3, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(world.submit(1, 4, basalt::Side::Buy, 50, 1));
    auto snapshot = world.snapshot();
    auto breadth = observe_market_breadth(snapshot);
    const auto companies = observe_companies(snapshot);
    ASSERT_EQ(companies.size(), 2U);
    ASSERT_TRUE(companies[0].previous_trade_price);
    ASSERT_TRUE(companies[0].last_trade_change);
    EXPECT_EQ(*companies[0].previous_trade_price, 40);
    EXPECT_EQ(*companies[0].last_trade_change, 10);
    EXPECT_FALSE(companies[1].last_trade_change);
    EXPECT_EQ(breadth.rising, 1U);
    EXPECT_EQ(breadth.unavailable, 1U);
    snapshot.virtual_time_ns += 301'000'000'000LL;
    EXPECT_EQ(observe_market_breadth(snapshot).stale, 1U);
    snapshot.virtual_time_ns = 0;
    snapshot.trades.back().trade.timestamp_ns = 1;
    EXPECT_EQ(observe_market_breadth(snapshot).unknown_age, 1U);
    snapshot.trades.back().trade.price = 30;
    EXPECT_EQ(observe_market_breadth(snapshot).falling, 1U);
    snapshot.trades.back().trade.price = 40;
    EXPECT_EQ(observe_market_breadth(snapshot).unchanged, 1U);
    auto replayed = WorldRuntime::replay(world.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(observe_market_breadth(replayed.value()->snapshot()).rising, 1U);
}

TEST(EconomyGenesis, AdditionalAssetsRequireExplicitConservedAllocations) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto created = World::create(config);
    ASSERT_TRUE(created);
    EXPECT_EQ(created.value().accounts().at(1).additional_assets.at(2).quantity, 5U);
    EXPECT_TRUE(created.value().verify_invariants());
    config.additional_instruments[0].issued_assets = 21;
    EXPECT_FALSE(World::create(config));
    config.additional_instruments[0].issued_assets = 20;
    config.additional_instruments[0].allocations.push_back({1, 0});
    EXPECT_FALSE(World::create(config));
    config.additional_instruments[0].allocations.pop_back();
    config.version = 1;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomySettlement, AdditionalInstrumentUsesIndependentReservations) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto created = World::create(config);
    ASSERT_TRUE(created);
    auto& world = created.value();
    ASSERT_TRUE(world.reserve(10, {1, 200, 0, 2}));
    ASSERT_TRUE(world.reserve(11, {2, 0, 4, 2}));
    ASSERT_TRUE(world.reserve(12, {2, 0, 3, 1}));
    EXPECT_FALSE(world.settle(10, 12, 40, 1));
    ASSERT_TRUE(world.settle(10, 11, 40, 3));
    EXPECT_EQ(world.accounts().at(1).cash, 880);
    EXPECT_EQ(world.accounts().at(1).additional_assets.at(2).quantity, 8U);
    EXPECT_EQ(world.accounts().at(2).additional_assets.at(2).quantity, 12U);
    EXPECT_EQ(world.accounts().at(2).additional_assets.at(2).reserved, 1U);
    EXPECT_EQ(world.accounts().at(2).reserved_assets, 3U);
    ASSERT_TRUE(world.release(10, 80, 0));
    ASSERT_TRUE(world.release(11, 0, 1));
    ASSERT_TRUE(world.transfer_assets(2, 2, 1, 2));
    EXPECT_TRUE(world.verify_invariants());
}

TEST(EconomyParticipants, IdleStepsPreserveManualReservationsUntilScheduledDecision) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 5;
    config.participants = {{1, 10, 3, 50, 10, ParticipantStrategy::MarketMaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 25, 1));
    const auto before = serialize_exchange_state_json(runtime.capture_exchange_state());
    ASSERT_TRUE(before);
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.step());
    const auto idle = serialize_exchange_state_json(runtime.capture_exchange_state());
    ASSERT_TRUE(idle);
    EXPECT_EQ(idle.value(), before.value());
    EXPECT_EQ(runtime.status().revision, 3U);
    EXPECT_EQ(runtime.status().virtual_time_ns, config.start_time_ns + 2'000'000'000LL);
    ASSERT_TRUE(runtime.step());
    ASSERT_EQ(runtime.snapshot().trades.size(), 1U);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    const auto actual = serialize_exchange_state_json(runtime.capture_exchange_state());
    const auto recovered = serialize_exchange_state_json(replayed.value()->capture_exchange_state());
    ASSERT_TRUE(actual);
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value(), actual.value());
}

TEST(EconomyParticipants, DefaultPopulationRunsTwoThousandStepsWithConservation) {
    auto initial = World::create(default_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (int i = 0; i < 2000; ++i) ASSERT_TRUE(runtime.step()) << "step " << i;
    const auto state = runtime.snapshot();
    EXPECT_EQ(state.revision, 2000U);
    EXPECT_EQ(state.command_capacity, 100000U);
    EXPECT_EQ(state.accepted_order_capacity, 100000U);
    EXPECT_GT(state.accepted_order_count, 0U);
    std::int64_t cash = 0;
    std::uint64_t primary = 0;
    for (const auto& [id, account] : state.accounts) {
        cash += account.cash;
        primary += account.asset_quantity;
        EXPECT_LE(account.reserved_cash, account.cash);
        EXPECT_LE(account.reserved_assets, account.asset_quantity);
    }
    EXPECT_EQ(cash, state.genesis.issued_cash);
    EXPECT_EQ(primary, state.genesis.issued_assets);
    for (const auto& instrument : state.genesis.additional_instruments) {
        std::uint64_t supply = 0;
        for (const auto& [id, account] : state.accounts) {
            const auto& position = account.additional_assets.at(instrument.instrument_id);
            EXPECT_LE(position.reserved, position.quantity);
            supply += position.quantity;
        }
        EXPECT_EQ(supply, instrument.issued_assets);
    }
}

struct ScenarioStressCase {
    const char* label;
    const char* scenario;
    std::uint64_t seed;
    const char* revision_1000_sha256;
};

void PrintTo(const ScenarioStressCase& scenario, std::ostream* output) {
    *output << scenario.label << " seed " << scenario.seed;
}

class EconomyScenarioStress : public testing::TestWithParam<ScenarioStressCase> {};

TEST_P(EconomyScenarioStress, ConservesAndContinuesExactlyAfterRecovery) {
    const auto [label, scenario, seed, revision_1000_sha256] = GetParam();
    SCOPED_TRACE(label);
    auto config = scenario_genesis(scenario);
    ASSERT_TRUE(config);
    config->seed = seed;
    auto initial = World::create(std::move(*config));
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (int step = 1; step <= 1000; ++step) {
        ASSERT_TRUE(runtime.step()) << "Step " << step;
        if (step % 100 == 0) {
            const auto check = runtime.integrity();
            ASSERT_TRUE(check.ledger_ok) << "Step " << step;
            ASSERT_TRUE(check.exchange_ok) << "Step " << step;
        }
    }
    ASSERT_GT(runtime.status().accepted_order_count, 0U);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);

    const auto image = serialize_runtime_state_json(runtime.capture_state_image());
    ASSERT_TRUE(image);
    EXPECT_EQ(basalt::persistence::HistoryStore::sha256(image.value()), revision_1000_sha256);
    const auto replay_image = serialize_runtime_state_json(replayed.value()->capture_state_image());
    ASSERT_TRUE(replay_image);
    EXPECT_TRUE(image.value() == replay_image.value()) << "Journal replay diverged at revision 1000";

    const auto decoded = parse_runtime_state_json(image.value());
    ASSERT_TRUE(decoded);
    auto reopened = WorldRuntime::restore_state_image(decoded.value());
    ASSERT_TRUE(reopened);
    for (int i = 0; i < 10; ++i) {
        ASSERT_TRUE(runtime.step());
        ASSERT_TRUE(replayed.value()->step());
        ASSERT_TRUE(reopened.value()->step());
    }
    const auto continued = serialize_runtime_state_json(runtime.capture_state_image());
    const auto continued_from_journal = serialize_runtime_state_json(replayed.value()->capture_state_image());
    const auto continued_from_image = serialize_runtime_state_json(reopened.value()->capture_state_image());
    ASSERT_TRUE(continued);
    ASSERT_TRUE(continued_from_journal);
    ASSERT_TRUE(continued_from_image);
    EXPECT_TRUE(continued.value() == continued_from_journal.value()) << "Journal continuation diverged";
    EXPECT_TRUE(continued.value() == continued_from_image.value()) << "State image continuation diverged";
    for (const auto* world : {&runtime, replayed.value().get(), reopened.value().get()}) {
        const auto check = world->integrity();
        EXPECT_TRUE(check.ledger_ok);
        EXPECT_TRUE(check.exchange_ok);
    }
}

// SHA-256 of the canonical runtime image at revision 1000, with participant
// model 10 and the specified seed. All compiler/OS test jobs use these vectors.
INSTANTIATE_TEST_SUITE_P(Presets, EconomyScenarioStress, testing::Values(
    ScenarioStressCase{"Normal", "normal", 0,
        "6bebaedfb14d43b287085d70fa6157f6b5d2c0c3169706e02fa15abea9417946"},
    ScenarioStressCase{"PositiveSentiment", "positive-sentiment", 42,
        "5fdff435fc4ff4f0047e3773ee5a1e08d77e370d5a463a14bd2f02125a615951"},
    ScenarioStressCase{"SectorShock", "sector-shock", 42,
        "deb9ef95a51101a84447593976b3c24db8e07ea4e02fb6ad50a5219d3ae2b8ab"},
    ScenarioStressCase{"LiquidityContraction", "liquidity-contraction", 0,
        "dd193b7c4f52645d8c8fb80d908fe58f9f182271a941d285b2056e1943516598"},
    ScenarioStressCase{"HighVolatility", "high-volatility", std::numeric_limits<std::uint64_t>::max(),
        "806db14b54951212f8f354f18db6e63728414417fa26f0ec4f64db86a0e5071b"}),
    [](const testing::TestParamInfo<ScenarioStressCase>& scenario) { return scenario.param.label; });

TEST(EconomyRuntime, StateImageCapturesClockAndExchangeAtOneRevision) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 1));
    const auto image = runtime.capture_state_image();
    EXPECT_EQ(image.version, 1U);
    EXPECT_EQ(image.revision, 3U);
    EXPECT_EQ(image.virtual_time_ns, 1'000'000'100LL);
    EXPECT_EQ(image.exchange.receipts.size(), 2U);
    ASSERT_EQ(image.exchange.trades.at(1).size(), 1U);
    EXPECT_EQ(image.exchange.trades.at(1).front().trade.timestamp_ns, static_cast<std::uint64_t>(image.virtual_time_ns));
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(image.revision, 3U);
    EXPECT_EQ(image.virtual_time_ns, 1'000'000'100LL);
    EXPECT_EQ(runtime.status().revision, 4U);
}

TEST(EconomyRuntime, ConcurrentStateImagesKeepClockAndRevisionCoherent) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    std::atomic<bool> start{false};
    bool writer_ok = true;
    std::thread writer([&] {
        while (!start.load()) std::this_thread::yield();
        for (int i = 0; i < 5000; ++i) if (!runtime.step()) { writer_ok = false; break; }
    });
    start.store(true);
    for (int i = 0; i < 100; ++i) {
        const auto image = runtime.capture_state_image();
        EXPECT_EQ(image.virtual_time_ns, 100LL + static_cast<std::int64_t>(image.revision) * 1'000'000'000LL);
        EXPECT_TRUE(image.exchange.receipts.empty());
    }
    writer.join();
    EXPECT_TRUE(writer_ok);
    EXPECT_EQ(runtime.status().revision, 5000U);
}

TEST(EconomyRuntime, RestoresImageContinuesAndReplaysItsTail) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime original(std::move(initial.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(original.step());
    ASSERT_TRUE(original.submit(1, 2, basalt::Side::Buy, 50, 2));
    auto image = original.capture_state_image();
    auto duplicate_revision = image;
    duplicate_revision.exchange.receipts.at(2).accepted_revision = 1;
    EXPECT_FALSE(WorldRuntime::restore_state_image(duplicate_revision));
    auto restored = WorldRuntime::restore_state_image(image);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 3U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(2).reserved_assets, 2U);
    ASSERT_TRUE(restored.value()->accepted_order(1, 2));
    EXPECT_EQ(restored.value()->accepted_order(1, 2)->accepted_revision, 3U);
    const auto duplicate = restored.value()->submit(1, 2, basalt::Side::Buy, 50, 2);
    ASSERT_TRUE(duplicate);
    EXPECT_EQ(duplicate.value().filled_quantity, 2U);
    EXPECT_EQ(restored.value()->status().revision, 3U);
    EXPECT_FALSE(restored.value()->submit(1, 2, basalt::Side::Buy, 51, 2));
    image.exchange.ownership.accounts.at(1).cash = 0; // restored base is independently owned
    ASSERT_TRUE(original.step()); ASSERT_TRUE(restored.value()->step());
    const auto expected = original.submit(1, 3, basalt::Side::Buy, 50, 1);
    const auto actual = restored.value()->submit(1, 3, basalt::Side::Buy, 50, 1);
    ASSERT_TRUE(expected); ASSERT_TRUE(actual);
    ASSERT_EQ(expected.value().trades.size(), 1U); ASSERT_EQ(actual.value().trades.size(), 1U);
    EXPECT_EQ(actual.value().trades.front().trade, expected.value().trades.front().trade);
    const auto journal = restored.value()->journal();
    ASSERT_TRUE(journal.base);
    auto replayed = WorldRuntime::replay(journal);
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().revision, original.snapshot().revision);
    EXPECT_EQ(replayed.value()->snapshot().accounts.at(1).cash, original.snapshot().accounts.at(1).cash);
    EXPECT_TRUE(replayed.value()->integrity().exchange_ok);
    auto cloned = restored.value()->clone();
    EXPECT_TRUE(cloned->journal().base);
    EXPECT_EQ(cloned->snapshot().revision, restored.value()->snapshot().revision);
    auto mismatched = journal;
    mismatched.genesis.seed++;
    EXPECT_FALSE(WorldRuntime::replay(mismatched));
}

TEST(EconomyRuntime, SnapshotBaseAndCommandTailSurviveCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-image-guard-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime original(std::move(initial.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(original.step());
    ASSERT_TRUE(save_checkpoint(original, path));
    auto restored = WorldRuntime::restore_state_image(original.capture_state_image());
    ASSERT_TRUE(restored);
    ASSERT_TRUE(restored.value()->step());
    ASSERT_TRUE(restored.value()->submit(1, 2, basalt::Side::Buy, 50, 2));
    ASSERT_TRUE(save_checkpoint(*restored.value(), path));
    auto recovered = load_checkpoint(path);
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->snapshot().revision, restored.value()->snapshot().revision);
    EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).cash, restored.value()->snapshot().accounts.at(1).cash);
    EXPECT_TRUE(recovered.value()->journal().base);
    auto a = restored.value()->submit(1, 3, basalt::Side::Buy, 50, 2);
    auto b = recovered.value()->submit(1, 3, basalt::Side::Buy, 50, 2);
    ASSERT_TRUE(a); ASSERT_TRUE(b);
    ASSERT_EQ(a.value().trades.size(), 1U); ASSERT_EQ(b.value().trades.size(), 1U);
    EXPECT_EQ(a.value().trades[0].trade, b.value().trades[0].trade);
    basalt::persistence::CheckpointStore store(path);
    auto stored = store.load();
    ASSERT_TRUE(stored);
    auto document = nlohmann::json::parse(stored.value().state_blob);
    ASSERT_EQ(document["schema_version"], 4);
    document["base"]["virtual_time_ns"] = 101;
    auto tampered = stored.value();
    tampered.state_blob = document.dump();
    ASSERT_TRUE(store.save(tampered));
    EXPECT_FALSE(load_checkpoint(path));
    tampered = stored.value();
    ++tampered.event_sequence;
    ASSERT_TRUE(store.save(tampered));
    EXPECT_FALSE(load_checkpoint(path));
    tampered = stored.value();
    document = nlohmann::json::parse(tampered.state_blob);
    document["genesis"]["unexpected"] = true;
    tampered.state_blob = document.dump();
    ASSERT_TRUE(store.save(tampered));
    EXPECT_FALSE(load_checkpoint(path));
    ASSERT_TRUE(store.save(stored.value()));
    EXPECT_TRUE(load_checkpoint(path));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyCheckpoint, CachedImageWritesFollowEachImmutableBaseAndTail) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-image-cache-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto first_world = World::create(valid_genesis()); ASSERT_TRUE(first_world);
    WorldRuntime first(std::move(first_world.value()));
    ASSERT_TRUE(first.submit(2, 1, basalt::Side::Sell, 50, 4));
    auto first_base = WorldRuntime::restore_state_image(first.capture_state_image()); ASSERT_TRUE(first_base);
    CheckpointWriteCache cache;
    ASSERT_TRUE(save_checkpoint(*first_base.value(), path, cache));
    ASSERT_TRUE(first_base.value()->submit(1, 2, basalt::Side::Buy, 50, 2));
    ASSERT_TRUE(save_checkpoint(*first_base.value(), path, cache));
    auto restored = load_checkpoint(path); ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 2U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 900);
    auto second_world = World::create(valid_genesis()); ASSERT_TRUE(second_world);
    WorldRuntime second(std::move(second_world.value()));
    ASSERT_TRUE(second.step()); ASSERT_TRUE(second.step());
    auto second_base = WorldRuntime::restore_state_image(second.capture_state_image()); ASSERT_TRUE(second_base);
    ASSERT_TRUE(save_checkpoint(*second_base.value(), path, cache));
    restored = load_checkpoint(path); ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 2U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 1000);
    EXPECT_TRUE(restored.value()->snapshot().trades.empty());
    ASSERT_TRUE(save_checkpoint(*first_base.value(), path, cache));
    restored = load_checkpoint(path); ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 900);
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyRuntime, CompactedEpochContinuesPastOriginalTransitionLimit) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-epoch-limit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime original(std::move(initial.value()));
    for (std::uint64_t i = 0; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(original.step());
    EXPECT_FALSE(original.step());
    auto resumed = WorldRuntime::restore_state_image(original.capture_state_image()); ASSERT_TRUE(resumed);
    EXPECT_EQ(resumed.value()->status().command_capacity, 2 * WorldRuntime::max_commands);
    ASSERT_TRUE(resumed.value()->step());
    ASSERT_TRUE(resumed.value()->submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(resumed.value()->submit(1, 2, basalt::Side::Buy, 50, 1));
    ASSERT_TRUE(save_checkpoint(*resumed.value(), path));
    basalt::persistence::CheckpointStore store(path);
    auto stored = store.load(); ASSERT_TRUE(stored);
    auto excessive = stored.value();
    auto document = nlohmann::json::parse(excessive.state_blob);
    document["commands"] = nlohmann::json::array({nlohmann::json::array({static_cast<int>(WorldCommandKind::Step), WorldRuntime::max_commands + 1})});
    excessive.state_blob = document.dump();
    excessive.event_sequence = 2 * WorldRuntime::max_commands + 1;
    ASSERT_TRUE(store.save(excessive));
    EXPECT_FALSE(load_checkpoint(path));
    ASSERT_TRUE(store.save(stored.value()));
    auto recovered = load_checkpoint(path); ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->status().revision, WorldRuntime::max_commands + 3);
    EXPECT_EQ(recovered.value()->status().command_capacity, 2 * WorldRuntime::max_commands);
    EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).cash, 950);
    EXPECT_TRUE(recovered.value()->integrity().ledger_ok);
    ASSERT_TRUE(recovered.value()->step());
    for (std::uint64_t i = 4; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(recovered.value()->step());
    EXPECT_EQ(recovered.value()->status().revision, 2 * WorldRuntime::max_commands);
    EXPECT_FALSE(recovered.value()->step());
    auto second_epoch = WorldRuntime::restore_state_image(recovered.value()->capture_state_image()); ASSERT_TRUE(second_epoch);
    ASSERT_TRUE(second_epoch.value()->step());
    ASSERT_TRUE(save_checkpoint(*second_epoch.value(), path));
    auto second_recovery = load_checkpoint(path); ASSERT_TRUE(second_recovery);
    EXPECT_EQ(second_recovery.value()->status().revision, 2 * WorldRuntime::max_commands + 1);
    EXPECT_EQ(second_recovery.value()->snapshot().accounts.at(1).cash, 950);
    EXPECT_TRUE(second_recovery.value()->integrity().ledger_ok);
    auto bad = recovered.value()->capture_state_image();
    bad.revision = WorldRuntime::max_revision + 1;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    auto ceiling_image = recovered.value()->capture_state_image();
    ceiling_image.revision = WorldRuntime::max_revision;
    auto ceiling = WorldRuntime::restore_state_image(ceiling_image); ASSERT_TRUE(ceiling);
    EXPECT_EQ(ceiling.value()->status().command_capacity, WorldRuntime::max_revision);
    EXPECT_FALSE(ceiling.value()->step());
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyRuntime, AutonomousSchedulerContinuesAcrossCompactedEpoch) {
    auto initial = World::create(default_genesis()); ASSERT_TRUE(initial);
    WorldRuntime original(std::move(initial.value()));
    auto image = original.capture_state_image();
    image.revision = WorldRuntime::max_commands;
    image.virtual_time_ns += static_cast<std::int64_t>(WorldRuntime::max_commands) * 1'000'000'000LL;
    auto first = WorldRuntime::restore_state_image(image); ASSERT_TRUE(first);
    auto second = WorldRuntime::restore_state_image(image); ASSERT_TRUE(second);
    for (int i = 0; i < 20; ++i) { ASSERT_TRUE(first.value()->step()); ASSERT_TRUE(second.value()->step()); }
    const auto a = first.value()->snapshot(), b = second.value()->snapshot();
    EXPECT_EQ(a.revision, WorldRuntime::max_commands + 20);
    EXPECT_EQ(a.accepted_order_count, b.accepted_order_count);
    EXPECT_GT(a.accepted_order_count, 0U);
    EXPECT_EQ(a.working_orders.size(), b.working_orders.size());
    for (std::size_t i = 0; i < a.working_orders.size(); ++i) EXPECT_EQ(a.working_orders[i].id, b.working_orders[i].id);
    EXPECT_EQ(a.accounts.at(1).cash, b.accounts.at(1).cash);
    EXPECT_TRUE(first.value()->integrity().ledger_ok);
    EXPECT_TRUE(first.value()->integrity().exchange_ok);
}

TEST(EconomyRuntime, RejectsInvalidRuntimeImageTimeAndRevision) {
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(runtime.step());
    const auto good = runtime.capture_state_image();
    auto bad = good;
    bad.virtual_time_ns++;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    bad = good;
    bad.revision = 0;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    bad = good;
    bad.revision = 1; // one completed step and a distinct manual order require two revisions
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    bad = good;
    bad.exchange.receipts.at(1).autonomous = true;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    bad = good;
    bad.exchange.receipts.at(1).accepted_revision = 3;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    bad = good;
    bad.exchange.ownership.accounts.at(1).cash++;
    EXPECT_FALSE(WorldRuntime::restore_state_image(bad));
    EXPECT_TRUE(WorldRuntime::restore_state_image(good));
}

TEST(EconomyGenesis, CreatesFullyAllocatedIndependentAccounts) {
    auto result = World::create(valid_genesis());
    ASSERT_TRUE(result);
    EXPECT_EQ(result.value().environment(), Environment::Sandbox);
    EXPECT_EQ(result.value().accounts().at(1).cash, 1000);
    EXPECT_EQ(result.value().accounts().at(2).asset_quantity, 10U);
}

TEST(EconomyGenesis, RejectsUnallocatedSupplyDuplicateIdsAndOverflow) {
    auto config = valid_genesis();
    config.allocations[1].asset_quantity = 9;
    EXPECT_FALSE(World::create(config));
    config = valid_genesis();
    config.allocations[1].participant_id = 1;
    EXPECT_FALSE(World::create(config));
    config = valid_genesis();
    config.allocations[0].cash = std::numeric_limits<std::int64_t>::max();
    config.allocations[1].cash = 1;
    EXPECT_FALSE(World::create(config));
    config = valid_genesis();
    config.version = 7;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyOrders, LifecycleSurvivesPartialFillCancellationAndReplay) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 101, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(runtime.submit(1, 102, basalt::Side::Buy, 50, 2));
    auto seller = runtime.accepted_order(2, 101);
    ASSERT_TRUE(seller);
    EXPECT_EQ(seller->current_status, basalt::OrderStatus::PartiallyFilled);
    EXPECT_EQ(seller->cumulative_filled, 2U);
    EXPECT_EQ(seller->observed_revision, 2U);
    ASSERT_TRUE(runtime.cancel(2, 101));
    ASSERT_TRUE(runtime.cancel(2, 101));
    EXPECT_EQ(runtime.status().revision, 3U);
    EXPECT_FALSE(runtime.cancel(1, 101));
    seller = runtime.accepted_order(2, 101);
    ASSERT_TRUE(seller);
    EXPECT_EQ(seller->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(seller->cumulative_filled, 2U);
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    const auto replayed = restored.value()->accepted_order(2, 101);
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(replayed->cumulative_filled, 2U);
    EXPECT_EQ(replayed->observed_revision, 3U);
    ASSERT_TRUE(restored.value()->cancel(2, 101));
    EXPECT_EQ(restored.value()->status().revision, 3U);
    const auto buyer = restored.value()->accepted_order(1, 102);
    ASSERT_TRUE(buyer);
    EXPECT_EQ(buyer->current_status, basalt::OrderStatus::Filled);
    EXPECT_EQ(buyer->cumulative_filled, 2U);
}

TEST(EconomyOrders, CancellationRetryDoesNotConfuseAutomaticCancellations) {
    auto config = valid_genesis();
    config.allocations[0].cash = 500; config.allocations[1].cash = 500;
    auto initial = World::create(config); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 1));
    const auto prevented = runtime.submit(2, 2, basalt::Side::Buy, 50, 1);
    ASSERT_TRUE(prevented); ASSERT_FALSE(prevented.value().stp_cancellations.empty());
    EXPECT_FALSE(runtime.cancel(2, 2));
    const auto immediate = runtime.submit_protected(1, 1, 3, basalt::Side::Buy, 49, 1);
    ASSERT_TRUE(immediate); EXPECT_EQ(immediate.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_FALSE(runtime.cancel(1, 3));
    EXPECT_EQ(runtime.status().revision, 3U);
}

TEST(EconomyOwnership, TransfersAndReservationsPreserveSupply) {
    auto result = World::create(valid_genesis());
    ASSERT_TRUE(result);
    auto& world = result.value();
    ASSERT_TRUE(world.reserve(10, {1, 600, 0}));
    ASSERT_TRUE(world.reserve(11, {2, 0, 7}));
    EXPECT_FALSE(world.reserve(12, {1, 401, 0}));
    EXPECT_FALSE(world.reserve(10, {1, 1, 0}));
    EXPECT_FALSE(world.transfer_cash(1, 2, 401));
    EXPECT_FALSE(world.transfer_assets(2, 1, 4));
    ASSERT_TRUE(world.transfer_cash(1, 2, 400));
    ASSERT_TRUE(world.transfer_assets(2, 1, 3));
    ASSERT_TRUE(world.release(10, 250, 0));
    ASSERT_TRUE(world.release(11, 0, 2));
    EXPECT_EQ(world.accounts().at(1).available_cash(), 250);
    EXPECT_EQ(world.accounts().at(2).available_assets(), 2U);
    EXPECT_FALSE(world.release(10, 351, 0));
    ASSERT_TRUE(world.release(10, 350, 0));
    EXPECT_FALSE(world.release(10, 1, 0));
    EXPECT_TRUE(world.verify_invariants());
}

TEST(EconomyOwnership, InvalidTransfersLeaveStateUnchanged) {
    auto result = World::create(valid_genesis());
    ASSERT_TRUE(result);
    auto& world = result.value();
    EXPECT_FALSE(world.transfer_cash(1, 2, -1));
    EXPECT_FALSE(world.transfer_cash(1, 3, 1));
    EXPECT_FALSE(world.transfer_cash(1, 1, 1));
    EXPECT_FALSE(world.transfer_assets(2, 1, 11));
    EXPECT_FALSE(world.reserve(1, {3, 1, 0}));
    EXPECT_EQ(world.accounts().at(1).cash, 1000);
    EXPECT_EQ(world.accounts().at(2).asset_quantity, 10U);
    EXPECT_TRUE(world.verify_invariants());
}

TEST(EconomySettlement, PartialFillsTransferBothSidesAndRetainReservations) {
    auto result = World::create(valid_genesis());
    ASSERT_TRUE(result);
    auto& world = result.value();
    ASSERT_TRUE(world.reserve(1, {1, 800, 0}));
    ASSERT_TRUE(world.reserve(2, {2, 0, 8}));
    ASSERT_TRUE(world.settle(1, 2, 80, 3));
    EXPECT_EQ(world.accounts().at(1).cash, 760);
    EXPECT_EQ(world.accounts().at(1).asset_quantity, 3U);
    EXPECT_EQ(world.accounts().at(2).cash, 240);
    EXPECT_EQ(world.accounts().at(2).asset_quantity, 7U);
    EXPECT_EQ(world.reservations().at(1).cash, 560);
    EXPECT_EQ(world.reservations().at(2).assets, 5U);
    EXPECT_TRUE(world.verify_invariants());
    ASSERT_TRUE(world.settle(1, 2, 100, 5));
    ASSERT_TRUE(world.release(1, 60, 0));
    EXPECT_TRUE(world.reservations().empty());
    EXPECT_TRUE(world.verify_invariants());
}

TEST(EconomySettlement, RejectionCannotPartiallyMoveOwnership) {
    auto result = World::create(valid_genesis());
    ASSERT_TRUE(result);
    auto& world = result.value();
    ASSERT_TRUE(world.reserve(1, {1, 100, 0}));
    ASSERT_TRUE(world.reserve(2, {2, 0, 2}));
    EXPECT_FALSE(world.settle(1, 2, 101, 1));
    EXPECT_FALSE(world.settle(1, 2, std::numeric_limits<std::int64_t>::max(), 2));
    EXPECT_FALSE(world.settle(1, 2, 1, 3));
    EXPECT_EQ(world.accounts().at(1).cash, 1000);
    EXPECT_EQ(world.accounts().at(2).asset_quantity, 10U);
    EXPECT_EQ(world.reservations().at(1).cash, 100);
    EXPECT_TRUE(world.verify_invariants());
}

TEST(EconomyExchange, RetainsOrderIdentityBeyondTenThousandOrders) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld world(std::move(initial.value()));
    for (std::uint64_t id = 1; id <= 10001; ++id) {
        ASSERT_TRUE(world.submit(1, id, basalt::Side::Buy, 1, 1)) << id;
        ASSERT_TRUE(world.cancel(1, id)) << id;
    }
    EXPECT_EQ(world.accepted_order_count(), 10001U);
    EXPECT_FALSE(world.submit(1, 1, basalt::Side::Buy, 1, 1));
    ASSERT_NE(world.receipt(1), nullptr);
    ASSERT_NE(world.receipt(10001), nullptr);
    EXPECT_EQ(world.receipt(1)->participant, 1U);
    EXPECT_TRUE(world.ownership().verify_invariants());
    ExchangeWorld clone(world);
    ASSERT_TRUE(clone.submit(1, 10002, basalt::Side::Buy, 1, 1));
    EXPECT_EQ(world.receipt(10002), nullptr);
    ASSERT_NE(clone.receipt(10002), nullptr);
}

TEST(EconomyExchange, SharedReceiptShardIsIsolatedAcrossMultiFillAndCancellation) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld original(std::move(initial.value()));
    // These IDs share a receipt shard, exercising multiple updates and an insert
    // within the same transaction as well as isolation from a cloned world.
    for (const auto id : {79U, 96U, 99U})
        ASSERT_TRUE(original.submit(2, id, basalt::Side::Sell, 10, 1));
    ExchangeWorld branch(original);
    auto trade = branch.submit(1, 103, basalt::Side::Buy, 10, 2);
    ASSERT_TRUE(trade);
    EXPECT_EQ(trade.value().filled_quantity, 2U);
    EXPECT_EQ(branch.receipt(79)->current_status, basalt::OrderStatus::Filled);
    EXPECT_EQ(branch.receipt(96)->current_status, basalt::OrderStatus::Filled);
    EXPECT_EQ(original.receipt(79)->current_status, basalt::OrderStatus::New);
    EXPECT_EQ(original.receipt(96)->current_status, basalt::OrderStatus::New);
    EXPECT_EQ(original.receipt(103), nullptr);
    ASSERT_TRUE(branch.cancel(2, 99));
    EXPECT_EQ(branch.receipt(99)->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(original.receipt(99)->current_status, basalt::OrderStatus::New);
    EXPECT_TRUE(original.verify_invariants());
    EXPECT_TRUE(branch.verify_invariants());
}

TEST(EconomyExchange, TradesAndReservesMultipleInstrumentsIndependently) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto created = World::create(config);
    ASSERT_TRUE(created);
    ExchangeWorld exchange(std::move(created.value()));
    ASSERT_TRUE(exchange.submit(2, 1, basalt::Side::Sell, 50, 3));
    ASSERT_TRUE(exchange.submit_instrument(2, 2, 2, basalt::Side::Sell, 40, 4));
    EXPECT_FALSE(exchange.submit_instrument(2, 1, 3, basalt::Side::Buy, 41, 1));
    EXPECT_FALSE(exchange.submit_instrument(99, 1, 3, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(exchange.submit_instrument(2, 1, 3, basalt::Side::Buy, 42, 2));
    const auto& buyer = exchange.ownership().accounts().at(1);
    const auto& seller = exchange.ownership().accounts().at(2);
    EXPECT_EQ(buyer.cash, 920);
    EXPECT_EQ(buyer.asset_quantity, 0U);
    EXPECT_EQ(buyer.additional_assets.at(2).quantity, 7U);
    EXPECT_EQ(seller.reserved_assets, 3U);
    EXPECT_EQ(seller.additional_assets.at(2).reserved, 2U);
    ASSERT_EQ(exchange.book().asks.size(), 1U);
    ASSERT_EQ(exchange.book(2).asks.size(), 1U);
    EXPECT_TRUE(exchange.recent_trades().empty());
    ASSERT_EQ(exchange.recent_trades(2).size(), 1U);
    EXPECT_EQ(exchange.recent_trades(2)[0].trade.price, 40);
    EXPECT_TRUE(exchange.bars().empty());
    ASSERT_EQ(exchange.bars(2).size(), 1U);
    ASSERT_TRUE(exchange.cancel(2, 2));
    EXPECT_EQ(exchange.ownership().accounts().at(2).additional_assets.at(2).reserved, 0U);
    EXPECT_TRUE(exchange.ownership().verify_invariants());
}

TEST(EconomyExchange, MatchesAndSettlesPartialOrdersAndReleasesExcess) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(2, 10, basalt::Side::Sell, 80, 5));
    auto buy = exchange.submit(1, 11, basalt::Side::Buy, 100, 7);
    ASSERT_TRUE(buy);
    ASSERT_EQ(buy.value().trades.size(), 1U);
    ASSERT_EQ(exchange.recent_trades().size(), 1U);
    EXPECT_EQ(exchange.recent_trades().front().trade.quantity, 5U);
    EXPECT_EQ(buy.value().trades[0].trade.price, 80);
    EXPECT_EQ(exchange.ownership().accounts().at(1).cash, 600);
    EXPECT_EQ(exchange.ownership().accounts().at(1).asset_quantity, 5U);
    EXPECT_EQ(exchange.ownership().accounts().at(1).reserved_cash, 200);
    EXPECT_EQ(exchange.ownership().accounts().at(2).cash, 400);
    EXPECT_EQ(exchange.book().bids.front().total_volume, 2U);
    ASSERT_EQ(exchange.working_orders().size(), 1U);
    EXPECT_EQ(exchange.working_orders()[0].participant, 1U);
    EXPECT_EQ(exchange.working_orders()[0].initial_quantity, 7U);
    EXPECT_EQ(exchange.working_orders()[0].remaining_quantity, 2U);
    EXPECT_EQ(exchange.working_orders()[0].reserved_cash, 200);
    EXPECT_FALSE(exchange.cancel(2, 11));
    ASSERT_TRUE(exchange.cancel(1, 11));
    EXPECT_TRUE(exchange.working_orders().empty());
    EXPECT_EQ(exchange.ownership().accounts().at(1).reserved_cash, 0);
    EXPECT_TRUE(exchange.ownership().verify_invariants());
}

TEST(EconomyExchange, PostSettlementFailureDoesNotPublishAnyStagedState) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(2, 1, basalt::Side::Sell, 40, 1, 120'000'000'000ULL));
    ASSERT_TRUE(exchange.submit(1, 2, basalt::Side::Buy, 40, 1, 120'000'000'000ULL));
    ASSERT_TRUE(exchange.submit(2, 3, basalt::Side::Sell, 50, 2, 120'000'000'000ULL));
    const auto before = exchange.ownership().accounts();
    const auto failed = exchange.submit(1, 4, basalt::Side::Buy, 50, 2, 60'000'000'000ULL);
    EXPECT_FALSE(failed);
    EXPECT_EQ(exchange.ownership().accounts().at(1).cash, before.at(1).cash);
    EXPECT_EQ(exchange.ownership().accounts().at(1).asset_quantity, before.at(1).asset_quantity);
    EXPECT_EQ(exchange.ownership().accounts().at(2).cash, before.at(2).cash);
    EXPECT_EQ(exchange.ownership().accounts().at(2).reserved_assets, before.at(2).reserved_assets);
    EXPECT_EQ(exchange.recent_trades().size(), 1U);
    EXPECT_EQ(exchange.market_totals(1).execution_count, 1U);
    EXPECT_EQ(exchange.receipt(4), nullptr);
    ASSERT_NE(exchange.receipt(3), nullptr);
    EXPECT_EQ(exchange.receipt(3)->cumulative_filled, 0U);
    ASSERT_TRUE(exchange.verify_invariants());
    ASSERT_TRUE(exchange.submit(1, 4, basalt::Side::Buy, 50, 2, 120'000'000'000ULL));
    EXPECT_EQ(exchange.recent_trades().size(), 2U);
    EXPECT_TRUE(exchange.verify_invariants());
}

TEST(EconomyExchange, RejectsInsufficientAndSelfTradeWithoutLosingOwnership) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    EXPECT_FALSE(exchange.submit(1, 1, basalt::Side::Buy, 101, 10));
    ASSERT_TRUE(exchange.submit(2, 2, basalt::Side::Sell, 10, 5));
    ASSERT_TRUE(exchange.ownership().verify_invariants());
    // Give the seller cash while preserving the reserved asset position.
    // A crossing buy from the same participant is stopped before trading.
    auto fresh = valid_genesis();
    fresh.allocations = {{1, 500, 0}, {2, 500, 10}};
    auto other = World::create(fresh);
    ASSERT_TRUE(other);
    ExchangeWorld self(std::move(other.value()));
    ASSERT_TRUE(self.submit(2, 3, basalt::Side::Sell, 10, 5));
    auto rejected = self.submit(2, 4, basalt::Side::Buy, 10, 5);
    ASSERT_TRUE(rejected);
    EXPECT_TRUE(rejected.value().trades.empty());
    ASSERT_NE(self.receipt(4), nullptr);
    EXPECT_EQ(self.receipt(4)->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(self.receipt(4)->cumulative_filled, 0U);
    EXPECT_EQ(self.ownership().accounts().at(2).reserved_cash, 0);
    EXPECT_EQ(self.ownership().accounts().at(2).reserved_assets, 5U);
    EXPECT_TRUE(self.ownership().verify_invariants());
}

TEST(EconomyExchange, SelfTradePreventionAfterPartialFillRecordsCancellation) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 0}, {2, 500, 5}, {3, 0, 5}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(3, 1, basalt::Side::Sell, 9, 2));
    ASSERT_TRUE(exchange.submit(2, 2, basalt::Side::Sell, 10, 3));
    ASSERT_TRUE(exchange.submit(2, 3, basalt::Side::Buy, 10, 3));
    const auto* receipt = exchange.receipt(3);
    ASSERT_NE(receipt, nullptr);
    EXPECT_EQ(receipt->cumulative_filled, 2U);
    EXPECT_EQ(receipt->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_TRUE(exchange.verify_invariants());
}

TEST(EconomyExchange, SweepsMultipleCounterpartiesAndConservesSupply) {
    auto config = valid_genesis();
    config.allocations = {{1, 1000, 0}, {2, 0, 4}, {3, 0, 6}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(exchange.submit(3, 2, basalt::Side::Sell, 60, 6));
    auto result = exchange.submit(1, 3, basalt::Side::Buy, 70, 8);
    ASSERT_TRUE(result);
    ASSERT_EQ(result.value().trades.size(), 2U);
    EXPECT_EQ(exchange.ownership().accounts().at(1).cash, 560);
    EXPECT_EQ(exchange.ownership().accounts().at(1).asset_quantity, 8U);
    EXPECT_EQ(exchange.ownership().accounts().at(2).cash, 200);
    EXPECT_EQ(exchange.ownership().accounts().at(3).cash, 240);
    EXPECT_EQ(exchange.ownership().accounts().at(3).reserved_assets, 2U);
    EXPECT_TRUE(exchange.ownership().verify_invariants());
    EXPECT_FALSE(exchange.submit(1, 3, basalt::Side::Buy, 70, 1));
    EXPECT_EQ(exchange.recent_trades().size(), 2U);
    EXPECT_TRUE(exchange.ownership().verify_invariants());
}

TEST(EconomyExchange, ReportsTruncatedTradeHistoryWithoutTruncatingCandles) {
    auto config = valid_genesis();
    config.issued_assets = 1001;
    config.issued_cash = 2000;
    config.allocations = {{1, 2000, 0}, {2, 0, 1001}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    for (std::uint64_t id = 1; id <= 1001; ++id)
        ASSERT_TRUE(exchange.submit(2, id, basalt::Side::Sell, 1, 1));
    ASSERT_TRUE(exchange.submit(1, 1002, basalt::Side::Buy, 1, 1001));
    EXPECT_EQ(exchange.recent_trades().size(), 1000U);
    const auto prices = exchange.recent_trade_prices(config.instrument_id);
    ASSERT_TRUE(prices[0]); ASSERT_TRUE(prices[1]);
    EXPECT_EQ(*prices[0], 1); EXPECT_EQ(*prices[1], 1);
    EXPECT_FALSE(exchange.recent_trade_prices(999)[0]);
    EXPECT_TRUE(exchange.trades_truncated());
    const auto history = exchange.execution_history(config.instrument_id, 998, 3);
    ASSERT_EQ(history.executions.size(), 3U);
    EXPECT_EQ(history.executions[0].trade.trade_id, 999U);
    EXPECT_EQ(history.executions[2].trade.trade_id, 1001U);
    EXPECT_FALSE(history.next_after);
    ASSERT_EQ(exchange.bars().size(), 1U);
    EXPECT_EQ(exchange.bars()[0].volume, 1001U);
    EXPECT_FALSE(exchange.bars_truncated());
    EXPECT_TRUE(exchange.ownership().verify_invariants());
}

TEST(EconomyRuntime, ConcurrentAdmissionsSerializeAndSnapshotsAreValues) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    const auto before = runtime.snapshot();
    bool accepted1 = false, accepted2 = false;
    std::thread first([&] { accepted1 = static_cast<bool>(runtime.submit(1, 1, basalt::Side::Buy, 100, 7)); });
    std::thread second([&] { accepted2 = static_cast<bool>(runtime.submit(1, 2, basalt::Side::Buy, 100, 7)); });
    first.join();
    second.join();
    EXPECT_NE(accepted1, accepted2);
    const auto after = runtime.snapshot();
    EXPECT_EQ(after.revision, 1U);
    EXPECT_EQ(after.accounts.at(1).reserved_cash, 700);
    EXPECT_EQ(before.revision, 0U);
    EXPECT_EQ(before.accounts.at(1).reserved_cash, 0);
    ASSERT_TRUE(runtime.cancel(1, accepted1 ? 1 : 2));
    EXPECT_EQ(runtime.snapshot().revision, 2U);
    EXPECT_FALSE(runtime.cancel(1, 999));
    EXPECT_EQ(runtime.snapshot().revision, 2U);
}

TEST(EconomyPacing, DeadlineAccountsForWorkAndAvoidsCatchupBursts) {
    using namespace std::chrono_literals;
    const auto start = std::chrono::steady_clock::time_point{};
    EXPECT_EQ(detail::next_pacing_deadline(start, start + 30ms, 100ms), start + 100ms);
    EXPECT_EQ(detail::next_pacing_deadline(start, start + 120ms, 100ms), start + 121ms);
    EXPECT_EQ(detail::next_pacing_deadline(start, start + 99ms, 100ms), start + 100ms);
}

TEST(EconomyPacing, PlayPauseGenerationIsVisibleWithoutEconomicCommands) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    PacedWorld runtime(std::make_unique<WorldRuntime>(std::move(initial.value())));
    EXPECT_EQ(runtime.status().pacing_generation, 0U);
    ASSERT_TRUE(runtime.play(1));
    EXPECT_EQ(runtime.status().pacing_generation, 1U);
    ASSERT_TRUE(runtime.pause());
    EXPECT_EQ(runtime.status().pacing_generation, 2U);
    EXPECT_EQ(runtime.snapshot().pacing_generation, 2U);
}

TEST(EconomyPacing, PausingStopsStepsAndManualStepAdvancesOnce) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    PacedWorld runtime(std::make_unique<WorldRuntime>(std::move(initial.value())));
    EXPECT_FALSE(runtime.play(5));
    ASSERT_TRUE(runtime.play(100));
    for (int i = 0; i < 200 && runtime.snapshot().revision == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_GT(runtime.snapshot().revision, 0U);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    const auto measured = runtime.status();
    ASSERT_TRUE(measured.observed_speed_milli);
    EXPECT_GT(*measured.observed_speed_milli, 0U);
    EXPECT_FALSE(runtime.step());
    ASSERT_TRUE(runtime.pause());
    const auto paused = runtime.snapshot();
    EXPECT_FALSE(paused.running);
    EXPECT_TRUE(runtime.integrity().ledger_ok);
    EXPECT_TRUE(runtime.integrity().exchange_ok);
    EXPECT_FALSE(runtime.status().observed_speed_milli);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    EXPECT_EQ(runtime.snapshot().revision, paused.revision);
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.snapshot().virtual_time_ns, paused.virtual_time_ns + 1'000'000'000LL);
    EXPECT_EQ(runtime.snapshot().revision, paused.revision + 1);
}

TEST(EconomyPacing, FailedParticipantStepStopsPacing) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.tick_size = basalt::MAX_ORDER_PRICE;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    PacedWorld runtime(std::make_unique<WorldRuntime>(std::move(initial.value())));
    ASSERT_TRUE(runtime.play(100));
    for (int i = 0; i < 200 && runtime.snapshot().running; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto snapshot = runtime.snapshot();
    EXPECT_FALSE(snapshot.running);
    EXPECT_EQ(snapshot.pacing_error, "PARTICIPANT_CONFIG");
    EXPECT_EQ(snapshot.pacing_error_message, "Participant limit price is outside exchange bounds");
    EXPECT_EQ(runtime.status().pacing_error_message, snapshot.pacing_error_message);
    EXPECT_EQ(snapshot.revision, 0U);
}

TEST(EconomyPacing, SuccessfulManualStepClearsPriorPlaybackError) {
    struct FailOnceRuntime final : WorldRuntime {
        using WorldRuntime::WorldRuntime;
        bool fail_next{true};
        basalt::common::Result<void> step() override {
            if (fail_next) { fail_next = false; return basalt::common::Result<void>::failure({"TEST_FAILURE", "Injected step failure"}); }
            return WorldRuntime::step();
        }
    };
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    PacedWorld runtime(std::make_unique<FailOnceRuntime>(std::move(initial.value())));
    ASSERT_TRUE(runtime.play(100));
    for (int i = 0; i < 200 && runtime.status().running; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_EQ(runtime.status().pacing_error, "TEST_FAILURE");
    EXPECT_FALSE(runtime.step_if_revision(99));
    EXPECT_EQ(runtime.status().pacing_error, "TEST_FAILURE");
    ASSERT_TRUE(runtime.step_if_revision(0));
    EXPECT_TRUE(runtime.status().pacing_error.empty());
    EXPECT_TRUE(runtime.snapshot().pacing_error_message.empty());
}

TEST(EconomyRuntime, ManualClockStepsAndExecutionUsesVirtualTime) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    EXPECT_EQ(runtime.snapshot().virtual_time_ns, 100);
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 2));
    const auto snapshot = runtime.snapshot();
    EXPECT_EQ(snapshot.virtual_time_ns, 1'000'000'100LL);
    ASSERT_EQ(snapshot.trades.size(), 1U);
    EXPECT_EQ(snapshot.trades.front().trade.timestamp_ns, 1'000'000'100ULL);
    EXPECT_EQ(snapshot.revision, 3U);
    auto config = valid_genesis();
    config.start_time_ns = std::numeric_limits<std::int64_t>::max();
    auto at_limit = World::create(config);
    ASSERT_TRUE(at_limit);
    WorldRuntime overflow(std::move(at_limit.value()));
    EXPECT_FALSE(overflow.step());
    EXPECT_EQ(overflow.snapshot().revision, 0U);
}

TEST(EconomyRuntime, ConfiguredParticipantsTradeOnStepAndReplayDeterministically) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    auto snapshot = runtime.snapshot();
    EXPECT_EQ(snapshot.revision, 1U);
    EXPECT_EQ(snapshot.virtual_time_ns, 1'000'000'100LL);
    ASSERT_EQ(snapshot.trades.size(), 1U);
    EXPECT_EQ(snapshot.trades[0].trade.price, 50);
    EXPECT_EQ(snapshot.trades[0].trade.timestamp_ns, 1'000'000'100ULL);
    EXPECT_EQ(snapshot.accounts.at(1).cash, 950);
    EXPECT_EQ(snapshot.accounts.at(1).asset_quantity, 1U);
    EXPECT_EQ(snapshot.accounts.at(2).cash, 50);
    EXPECT_EQ(snapshot.accounts.at(2).asset_quantity, 9U);
    const auto buy_order = runtime.accepted_order(1, snapshot.trades[0].trade.buy_order_id);
    const auto sell_order = runtime.accepted_order(2, snapshot.trades[0].trade.sell_order_id);
    ASSERT_TRUE(buy_order); ASSERT_TRUE(sell_order);
    EXPECT_TRUE(buy_order->autonomous);
    EXPECT_EQ(buy_order->accepted_revision, 1U);
    EXPECT_EQ(sell_order->command.quantity, 1U);
    EXPECT_FALSE(runtime.accepted_order(2, snapshot.trades[0].trade.buy_order_id));
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    const auto replayed_order = restored.value()->accepted_order(1, snapshot.trades[0].trade.buy_order_id);
    ASSERT_TRUE(replayed_order);
    EXPECT_TRUE(replayed_order->autonomous);
    EXPECT_EQ(replayed_order->accepted_revision, 1U);
    ASSERT_TRUE(restored.value()->step());
    ASSERT_TRUE(runtime.step());
    const auto repeated = runtime.snapshot();
    const auto replayed = restored.value()->snapshot();
    EXPECT_EQ(repeated.accounts.at(1).cash, replayed.accounts.at(1).cash);
    ASSERT_EQ(repeated.trades.size(), 2U);
    ASSERT_EQ(replayed.trades.size(), 2U);
    EXPECT_EQ(repeated.trades[1].trade, replayed.trades[1].trade);
}

TEST(EconomyRuntime, InvalidParticipantPriceDoesNotAdvanceWorld) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.tick_size = basalt::MAX_ORDER_PRICE;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    EXPECT_FALSE(runtime.step());
    const auto state = runtime.snapshot();
    EXPECT_EQ(state.virtual_time_ns, 100);
    EXPECT_EQ(state.revision, 0U);
    EXPECT_TRUE(state.trades.empty());
    EXPECT_EQ(state.accounts.at(1).cash, 1000);
}

TEST(EconomyRuntime, VersionedParticipantsProduceRepeatableVariedOrderFlow) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 2;
    auto first = World::create(config), second = World::create(config);
    ASSERT_TRUE(first); ASSERT_TRUE(second);
    WorldRuntime left(std::move(first.value())), right(std::move(second.value()));
    for (int i = 0; i < 8; ++i) { ASSERT_TRUE(left.step()); ASSERT_TRUE(right.step()); }
    const auto a = left.snapshot(), b = right.snapshot();
    ASSERT_FALSE(a.trades.empty());
    ASSERT_EQ(a.trades.size(), b.trades.size());
    for (std::size_t i = 0; i < a.trades.size(); ++i) EXPECT_EQ(a.trades[i].trade, b.trades[i].trade);
    EXPECT_EQ(a.accounts.at(1).cash + a.accounts.at(2).cash, 1000);
    EXPECT_EQ(a.accounts.at(1).asset_quantity + a.accounts.at(2).asset_quantity, 10U);
    bool varied = false;
    for (const auto& trade : a.trades) if (trade.trade.price != a.trades.front().trade.price) varied = true;
    EXPECT_TRUE(varied);
    auto restored = WorldRuntime::replay(left.journal());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().genesis.participant_model_version, 2U);
    EXPECT_EQ(restored.value()->snapshot().trades.size(), a.trades.size());
    config.participant_model_version = 11;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyParticipants, PendingManualBuysCountAgainstModelTenInventoryLimit) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 10;
    config.participants = {{1, 1, 0, 50, 2, ParticipantStrategy::MarketMaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(1, 1, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(runtime.submit(2, 2, basalt::Side::Sell, 40, 1));
    ASSERT_EQ(runtime.snapshot().accounts.at(1).asset_quantity, 1U);
    ASSERT_TRUE(runtime.step());
    auto state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U); // the manual bid and an autonomous ask
    EXPECT_EQ(state.working_orders.front().id, 1U);
    EXPECT_EQ(state.working_orders.front().remaining_quantity, 1U);
    ASSERT_TRUE(runtime.cancel(1, 1));
    ASSERT_TRUE(runtime.step());
    state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U); // one autonomous bid and one ask
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().working_orders.size(), state.working_orders.size());
    EXPECT_TRUE(restored.value()->integrity().exchange_ok);

    // Old worlds retain their original model semantics when replayed.
    config.participant_model_version = 9;
    auto old_initial = World::create(config);
    ASSERT_TRUE(old_initial);
    WorldRuntime old(std::move(old_initial.value()));
    ASSERT_TRUE(old.submit(1, 1, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(old.submit(2, 2, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(old.step());
    EXPECT_EQ(old.snapshot().working_orders.size(), 3U);
    auto old_replayed = WorldRuntime::replay(old.journal());
    ASSERT_TRUE(old_replayed);
    EXPECT_EQ(old_replayed.value()->snapshot().working_orders.size(), 3U);
}

TEST(EconomyParticipants, PendingBuyLimitIsScopedToParticipantInstrument) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "SLATE", 1, 10, {{2, 10}}}};
    config.autonomous_demo = true;
    config.participant_model_version = 10;
    config.participants = {{1, 1, 0, 50, 1, ParticipantStrategy::MarketMaker, 2}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(1, 1, basalt::Side::Buy, 40, 1)); // primary market
    ASSERT_TRUE(runtime.step());
    auto state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U); // primary bid does not block SLATE
    EXPECT_EQ(state.working_orders.back().instrument_id, 2U);
    ASSERT_TRUE(runtime.submit_instrument(2, 1, 2, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(runtime.step());
    state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U); // only the two manual bids remain
    EXPECT_EQ(state.working_orders.back().id, 2U);
    ASSERT_TRUE(runtime.cancel(1, 2));
    ASSERT_TRUE(runtime.step());
    state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U);
    EXPECT_EQ(state.working_orders.back().instrument_id, 2U);
    EXPECT_TRUE(runtime.integrity().exchange_ok);
}

TEST(EconomyRuntime, ScheduledIndependentParticipantsReplayAndConserveOwnership) {
    auto config = valid_genesis();
    config.issued_cash = 3000;
    config.issued_assets = 30;
    config.allocations = {{1, 1000, 10}, {2, 1000, 10}, {3, 1000, 10}};
    config.autonomous_demo = true;
    config.participant_model_version = 3;
    // Input order does not dictate scheduling order.
    config.participants = {{3, 2, 0, 50, 20}, {1, 1, 0, 50, 20}, {2, 3, 1, 50, 20}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (int i = 0; i < 100; ++i) ASSERT_TRUE(runtime.step());
    const auto snapshot = runtime.snapshot();
    ASSERT_FALSE(snapshot.trades.empty());
    std::int64_t total_cash = 0;
    std::uint64_t total_assets = 0;
    for (const auto& [id, account] : snapshot.accounts) {
        total_cash += account.cash;
        total_assets += account.asset_quantity;
        EXPECT_LE(account.reserved_cash, account.cash);
        EXPECT_LE(account.reserved_assets, account.asset_quantity);
        EXPECT_LE(account.asset_quantity, 20U);
    }
    EXPECT_EQ(total_cash, config.issued_cash);
    EXPECT_EQ(total_assets, config.issued_assets);
    auto replay = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replay);
    const auto restored = replay.value()->snapshot();
    ASSERT_EQ(restored.trades.size(), snapshot.trades.size());
    for (std::size_t i = 0; i < snapshot.trades.size(); ++i)
        EXPECT_EQ(snapshot.trades[i].trade, restored.trades[i].trade);
    for (const auto& [id, account] : snapshot.accounts) {
        EXPECT_EQ(account.cash, restored.accounts.at(id).cash);
        EXPECT_EQ(account.asset_quantity, restored.accounts.at(id).asset_quantity);
        EXPECT_EQ(account.reserved_cash, restored.accounts.at(id).reserved_cash);
        EXPECT_EQ(account.reserved_assets, restored.accounts.at(id).reserved_assets);
    }
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(replay.value()->step());
    EXPECT_EQ(runtime.snapshot().accounts.at(1).cash, replay.value()->snapshot().accounts.at(1).cash);
}

TEST(EconomyParticipants, NoiseDecisionUsesOnlyOwnResourcesAndIsDeterministic) {
    const ParticipantConfig config{1, 1, 0, 50, 10};
    ParticipantObservation observation{1, 42, 1, 1000, 5, 5, 1, {}, {}, {}};
    bool saw_buy = false, saw_sell = false;
    for (std::uint64_t step = 1; step <= 20; ++step) {
        observation.step = step;
        const auto first = decide_noise(config, observation);
        ASSERT_TRUE(first);
        const auto second = decide_noise(config, observation);
        ASSERT_TRUE(second);
        EXPECT_EQ(first->side, second->side);
        EXPECT_EQ(first->limit, second->limit);
        EXPECT_GE(first->limit, 48);
        EXPECT_LE(first->limit, 52);
        auto blocked = observation;
        if (first->side == basalt::Side::Buy) {
            saw_buy = true;
            blocked.available_cash = 0;
        } else {
            saw_sell = true;
            blocked.available_assets = 0;
        }
        EXPECT_FALSE(decide_noise(config, blocked));
    }
    EXPECT_TRUE(saw_buy);
    EXPECT_TRUE(saw_sell);
}

TEST(EconomyParticipants, ValueStrategyUsesQuotesAndSettlesThroughExchange) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 4;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::Value}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    EXPECT_TRUE(runtime.snapshot().trades.empty());
    ASSERT_TRUE(runtime.submit(2, 10, basalt::Side::Sell, 45, 2));
    ASSERT_TRUE(runtime.step());
    const auto state = runtime.snapshot();
    ASSERT_EQ(state.trades.size(), 1U);
    EXPECT_EQ(state.trades[0].trade.price, 45);
    EXPECT_EQ(state.accounts.at(1).cash, 955);
    EXPECT_EQ(state.accounts.at(1).asset_quantity, 1U);
    EXPECT_EQ(state.accounts.at(2).cash, 45);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().trades[0].trade, state.trades[0].trade);
    ParticipantObservation seller{1, 42, 1, 0, 1, 1, 1, {}, 55, {}};
    const auto decision = decide_value(config.participants.front(), seller);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->side, basalt::Side::Sell);
    EXPECT_EQ(decision->limit, 50);
    seller.best_bid = 50;
    EXPECT_FALSE(decide_value(config.participants.front(), seller));
    config.participant_model_version = 3;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyParticipants, MarketMakerQuotesReplacesAndSettlesWithInventorySkew) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 5;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    auto state = runtime.snapshot();
    ASSERT_EQ(state.working_orders.size(), 2U);
    ASSERT_EQ(state.book.bids.size(), 1U);
    ASSERT_EQ(state.book.asks.size(), 1U);
    EXPECT_EQ(state.book.bids[0].price, 49);
    EXPECT_EQ(state.book.asks[0].price, 51);
    EXPECT_EQ(state.accounts.at(1).reserved_cash, 49);
    EXPECT_EQ(state.accounts.at(1).reserved_assets, 1U);
    ASSERT_TRUE(runtime.submit(2, 11, basalt::Side::Buy, 51, 1));
    state = runtime.snapshot();
    ASSERT_EQ(state.trades.size(), 1U);
    EXPECT_EQ(state.trades[0].trade.price, 51);
    EXPECT_EQ(state.accounts.at(1).asset_quantity, 4U);
    ASSERT_TRUE(runtime.step());
    state = runtime.snapshot();
    EXPECT_EQ(state.book.bids[0].price, 50);
    EXPECT_EQ(state.book.asks[0].price, 52);
    EXPECT_EQ(state.working_orders.size(), 2U);
    EXPECT_EQ(state.accounts.at(1).cash + state.accounts.at(2).cash, 1000);
    EXPECT_EQ(state.accounts.at(1).asset_quantity + state.accounts.at(2).asset_quantity, 10U);
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).reserved_cash, state.accounts.at(1).reserved_cash);
    ParticipantObservation empty{1, 42, 1, 0, 0, 0, 1, {}, {}, {}};
    auto quotes = decide_market_maker(config.participants[0], empty);
    EXPECT_FALSE(quotes[0]);
    EXPECT_FALSE(quotes[1]);
    empty.available_cash = 1000;
    empty.available_assets = 10;
    empty.total_assets = 10;
    quotes = decide_market_maker(config.participants[0], empty);
    EXPECT_FALSE(quotes[0]);
    ASSERT_TRUE(quotes[1]);
    config.participant_model_version = 4;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyParticipants, HistoricalStrategiesUseOnlyCompletedObservations) {
    ParticipantConfig config{3, 1, 0, 50, 10, ParticipantStrategy::Momentum};
    ParticipantObservation observation{3, 42, 1, 1000, 2, 2, 1, {}, {}, {}};
    EXPECT_FALSE(decide_momentum(config, observation));
    observation.last_trade = 45;
    observation.previous_trade = 40;
    observation.best_ask = 46;
    auto decision = decide_momentum(config, observation);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->side, basalt::Side::Buy);
    EXPECT_EQ(decision->limit, 46);
    observation.previous_trade = 48;
    observation.best_bid = 44;
    decision = decide_momentum(config, observation);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->side, basalt::Side::Sell);
    decision = decide_mean_reversion(config, observation);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->side, basalt::Side::Buy);
    observation.last_trade = 55;
    observation.best_bid = 54;
    decision = decide_mean_reversion(config, observation);
    ASSERT_TRUE(decision);
    EXPECT_EQ(decision->side, basalt::Side::Sell);
    observation.best_bid = 49;
    EXPECT_FALSE(decide_mean_reversion(config, observation));
}

TEST(EconomyParticipants, MomentumTradesOnEarlierExecutionsAndReplays) {
    auto config = valid_genesis();
    config.issued_cash = 2000;
    config.allocations = {{1, 1000, 0}, {2, 0, 10}, {3, 1000, 0}};
    config.autonomous_demo = true;
    config.participant_model_version = 6;
    config.participants = {{3, 1, 0, 50, 10, ParticipantStrategy::Momentum}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 40, 1));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(runtime.submit(2, 3, basalt::Side::Sell, 45, 1));
    ASSERT_TRUE(runtime.submit(1, 4, basalt::Side::Buy, 45, 1));
    ASSERT_TRUE(runtime.submit(2, 5, basalt::Side::Sell, 46, 1));
    ASSERT_TRUE(runtime.step());
    const auto state = runtime.snapshot();
    ASSERT_EQ(state.trades.size(), 3U);
    EXPECT_EQ(state.trades.back().trade.price, 46);
    EXPECT_EQ(state.accounts.at(3).cash, 954);
    EXPECT_EQ(state.accounts.at(3).asset_quantity, 1U);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().trades.back().trade, state.trades.back().trade);
    config.participant_model_version = 5;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyParticipants, LiquidityTakerCrossesBoundedQuoteAndReplays) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 7;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::LiquidityTaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Buy, 49, 1));
    ASSERT_TRUE(runtime.submit(2, 2, basalt::Side::Sell, 51, 1));
    ASSERT_TRUE(runtime.step());
    const auto state = runtime.snapshot();
    ASSERT_EQ(state.trades.size(), 1U);
    EXPECT_TRUE(state.trades[0].trade.price == 49 || state.trades[0].trade.price == 51);
    EXPECT_EQ(state.trades[0].trade.quantity, 1U);
    EXPECT_EQ(state.accounts.at(1).cash + state.accounts.at(2).cash, 1000);
    EXPECT_EQ(state.accounts.at(1).asset_quantity + state.accounts.at(2).asset_quantity, 10U);
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    EXPECT_EQ(replayed.value()->snapshot().trades[0].trade, state.trades[0].trade);
    ParticipantObservation blocked{1, 42, 1, 500, 5, 5, 1, {}, 47, 53};
    EXPECT_FALSE(decide_liquidity_taker(config.participants[0], blocked));
    config.participant_model_version = 6;
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyRuntime, CloneStagesAnIndependentWorldWithEquivalentFuture) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 7;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::Noise},
                           {2, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (int i = 0; i < 10; ++i) ASSERT_TRUE(runtime.step());
    const auto original = runtime.snapshot();
    auto cloned = runtime.clone();
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    ASSERT_TRUE(cloned->step());
    ASSERT_TRUE(replayed.value()->step());
    EXPECT_EQ(runtime.snapshot().revision, original.revision);
    EXPECT_EQ(runtime.snapshot().accounts.at(1).cash, original.accounts.at(1).cash);
    const auto a = cloned->snapshot(), b = replayed.value()->snapshot();
    EXPECT_EQ(a.revision, b.revision);
    EXPECT_EQ(a.accounts.at(1).cash, b.accounts.at(1).cash);
    EXPECT_EQ(a.accounts.at(2).reserved_assets, b.accounts.at(2).reserved_assets);
    ASSERT_EQ(a.trades.size(), b.trades.size());
    for (std::size_t i = 0; i < a.trades.size(); ++i) EXPECT_EQ(a.trades[i].trade, b.trades[i].trade);
}

TEST(EconomyExchangeState, RestoresTradesReceiptsAndContinuesSettlement) {
    auto config = valid_genesis();
    config.version = 6;
    config.allocations.push_back({3, 0, 0});
    config.additional_instruments = {{2, "COPPER", 1, 5, {{2, 5}}}};
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 3;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld original(std::move(initial.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 5, 1));
    ASSERT_TRUE(original.submit(1, 2, basalt::Side::Buy, 50, 3, 2));
    ASSERT_TRUE(original.submit_instrument(2, 2, 3, basalt::Side::Sell, 20, 3, 3));
    ASSERT_TRUE(original.submit_instrument(2, 1, 4, basalt::Side::Buy, 20, 1, 4));
    ASSERT_TRUE(original.submit(1, 5, basalt::Side::Buy, 10, 1, 5));
    ASSERT_TRUE(original.cancel(1, 5));
    const auto image = original.capture_state();
    auto other = World::create(valid_genesis());
    ASSERT_TRUE(other);
    ExchangeWorld restored(std::move(other.value()));
    ASSERT_TRUE(restored.restore_state(image));
    EXPECT_EQ(restored.ownership().accounts().at(1).cash, original.ownership().accounts().at(1).cash);
    EXPECT_EQ(restored.ownership().accounts().at(2).reserved_assets, 2U);
    EXPECT_EQ(restored.accepted_order_count(), 5U);
    ASSERT_TRUE(restored.receipt(5));
    EXPECT_EQ(restored.receipt(5)->current_status, basalt::OrderStatus::Cancelled);
    ASSERT_EQ(restored.recent_trades(2).size(), 1U);
    EXPECT_EQ(restored.recent_trades(2).front().trade, original.recent_trades(2).front().trade);
    EXPECT_EQ(restored.market_totals(1).buyer_fees_minor, original.market_totals(1).buyer_fees_minor);
    const auto first = original.submit(1, 6, basalt::Side::Buy, 50, 2, 6);
    const auto second = restored.submit(1, 6, basalt::Side::Buy, 50, 2, 6);
    ASSERT_TRUE(first); ASSERT_TRUE(second);
    ASSERT_EQ(first.value().trades.size(), 1U); ASSERT_EQ(second.value().trades.size(), 1U);
    EXPECT_EQ(second.value().trades.front().trade, first.value().trades.front().trade);
    EXPECT_EQ(restored.ownership().accounts().at(3).cash, original.ownership().accounts().at(3).cash);
    EXPECT_TRUE(restored.verify_invariants());
}

TEST(EconomyCheckpoint, ExchangeImageJsonPreservesSettlementAndRejectsTampering) {
    auto config = valid_genesis();
    config.version = 6;
    config.allocations.push_back({3, 0, 0});
    config.additional_instruments = {{2, "COPPER", 1, 5, {{2, 5}}}};
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 3;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld original(std::move(initial.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 5, 1));
    ASSERT_TRUE(original.submit(1, 2, basalt::Side::Buy, 50, 3, 2));
    ASSERT_TRUE(original.submit_instrument(2, 2, 3, basalt::Side::Sell, 20, 3, 3));
    ASSERT_TRUE(original.submit_instrument(2, 1, 4, basalt::Side::Buy, 20, 1, 4));
    auto encoded = serialize_exchange_state_json(original.capture_state());
    ASSERT_TRUE(encoded);
    auto decoded = parse_exchange_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    auto reencoded = serialize_exchange_state_json(decoded.value());
    ASSERT_TRUE(reencoded);
    EXPECT_EQ(reencoded.value(), encoded.value());
    auto fresh = World::create(config);
    ASSERT_TRUE(fresh);
    ExchangeWorld restored(std::move(fresh.value()));
    ASSERT_TRUE(restored.restore_state(decoded.value()));
    auto first = original.submit(1, 5, basalt::Side::Buy, 50, 2, 5);
    auto second = restored.submit(1, 5, basalt::Side::Buy, 50, 2, 5);
    ASSERT_TRUE(first); ASSERT_TRUE(second);
    ASSERT_EQ(first.value().trades.size(), 1U); ASSERT_EQ(second.value().trades.size(), 1U);
    EXPECT_EQ(first.value().trades[0].trade, second.value().trades[0].trade);
    EXPECT_TRUE(restored.verify_invariants());
    auto altered = nlohmann::json::parse(encoded.value());
    altered["receipts"][1][5][7][0][8] = 99;
    EXPECT_FALSE(parse_exchange_state_json(altered.dump()));
    altered = nlohmann::json::parse(encoded.value());
    altered["receipts"].push_back(altered["receipts"][0]);
    EXPECT_FALSE(parse_exchange_state_json(altered.dump()));
    altered = nlohmann::json::parse(encoded.value());
    altered["totals"][0][1] = 100;
    EXPECT_FALSE(parse_exchange_state_json(altered.dump()));
    EXPECT_FALSE(parse_exchange_state_json("{\"schema_version\":1,\"schema_version\":1}"));
}

TEST(EconomyCheckpoint, RuntimeImageJsonRestoresClockRevisionAndContinuation) {
    auto world = World::create(valid_genesis());
    ASSERT_TRUE(world);
    WorldRuntime original(std::move(world.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(original.step());
    ASSERT_TRUE(original.submit(1, 2, basalt::Side::Buy, 50, 2));
    auto encoded = serialize_runtime_state_json(original.capture_state_image());
    ASSERT_TRUE(encoded);
    auto decoded = parse_runtime_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    auto restored = WorldRuntime::restore_state_image(decoded.value());
    ASSERT_TRUE(restored);
    ASSERT_TRUE(original.step()); ASSERT_TRUE(restored.value()->step());
    auto a = original.submit(1, 3, basalt::Side::Buy, 50, 2);
    auto b = restored.value()->submit(1, 3, basalt::Side::Buy, 50, 2);
    ASSERT_TRUE(a); ASSERT_TRUE(b);
    ASSERT_EQ(a.value().trades.size(), 1U); ASSERT_EQ(b.value().trades.size(), 1U);
    EXPECT_EQ(a.value().trades[0].trade, b.value().trades[0].trade);
    EXPECT_EQ(original.snapshot().virtual_time_ns, restored.value()->snapshot().virtual_time_ns);
    EXPECT_EQ(original.snapshot().revision, restored.value()->snapshot().revision);
    auto altered = nlohmann::json::parse(encoded.value());
    altered["virtual_time_ns"] = 101;
    EXPECT_FALSE(parse_runtime_state_json(altered.dump()));
    altered = nlohmann::json::parse(encoded.value());
    altered["revision"] = 0;
    EXPECT_FALSE(parse_runtime_state_json(altered.dump()));
    altered = nlohmann::json::parse(encoded.value());
    altered["extra"] = true;
    EXPECT_FALSE(parse_runtime_state_json(altered.dump()));
}

TEST(EconomyExchangeState, RejectsTamperingWithoutChangingLiveExchange) {
    auto config = valid_genesis();
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld source(std::move(initial.value()));
    ASSERT_TRUE(source.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(source.submit(1, 2, basalt::Side::Buy, 50, 2));
    const auto good = source.capture_state();
    auto other = World::create(config);
    ASSERT_TRUE(other);
    ExchangeWorld target(std::move(other.value()));
    ASSERT_TRUE(target.submit(1, 9, basalt::Side::Buy, 10, 1));
    const auto unchanged = [&] { return target.accepted_order_count() == 1 && target.receipt(9) && target.verify_invariants(); };
    auto bad = good;
    bad.engine.resting_orders.front().request.account_id = "1";
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.receipts.at(2).cumulative_filled = 1;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.receipts.at(2).result.trades.front().trade.sequence = bad.receipts.at(2).result.sequence;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.trades.at(1).front().trade.price++;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.bars.at(1).front().volume++;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.totals.at(1).volume = 1;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.ownership.accounts.at(1).cash++;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    bad = good;
    bad.ownership.accounts.at(1).cash++;
    bad.ownership.accounts.at(2).cash--;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged()); // supply is unchanged but settlement is false
    bad = good;
    bad.ownership.accounts.at(1).asset_quantity++;
    bad.ownership.accounts.at(2).asset_quantity--;
    EXPECT_FALSE(target.restore_state(bad)); EXPECT_TRUE(unchanged());
    ASSERT_TRUE(target.restore_state(good));
    EXPECT_EQ(target.accepted_order_count(), 2U);
    EXPECT_TRUE(target.verify_invariants());
}

TEST(EconomyExchangeState, UsesOwnershipAtExchangeCreationAsOpeningBalance) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ASSERT_TRUE(initial.value().transfer_cash(1, 2, 100));
    ExchangeWorld source(std::move(initial.value()));
    ASSERT_TRUE(source.submit(2, 1, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(source.submit(1, 2, basalt::Side::Buy, 50, 1));
    const auto image = source.capture_state();
    auto empty = World::create(valid_genesis());
    ASSERT_TRUE(empty);
    ExchangeWorld restored(std::move(empty.value()));
    ASSERT_TRUE(restored.restore_state(image));
    EXPECT_EQ(restored.ownership().accounts().at(1).cash, 850);
    EXPECT_EQ(restored.ownership().accounts().at(2).cash, 150);
    EXPECT_TRUE(restored.verify_invariants());
}

TEST(EconomyExchangeState, RestoresImmediateAndSelfTradeCancellation) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 0}, {2, 500, 5}, {3, 0, 5}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld source(std::move(initial.value()));
    ASSERT_TRUE(source.submit(3, 1, basalt::Side::Sell, 9, 2));
    ASSERT_TRUE(source.submit(2, 2, basalt::Side::Sell, 10, 3));
    ASSERT_TRUE(source.submit(2, 3, basalt::Side::Buy, 10, 3));
    ASSERT_TRUE(source.submit_instrument(1, 1, 4, basalt::Side::Buy, 1, 1, 0, 0, false, true));
    const auto image = source.capture_state();
    auto target_initial = World::create(config);
    ASSERT_TRUE(target_initial);
    ExchangeWorld target(std::move(target_initial.value()));
    ASSERT_TRUE(target.restore_state(image));
    ASSERT_TRUE(target.receipt(3));
    EXPECT_EQ(target.receipt(3)->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(target.receipt(3)->cumulative_filled, 2U);
    ASSERT_TRUE(target.receipt(4));
    EXPECT_TRUE(target.receipt(4)->immediate);
    EXPECT_TRUE(target.verify_invariants());
}

TEST(EconomyExchangeState, RestoresTruncatedTradeAndBarHistory) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld source(std::move(initial.value()));
    for (std::uint64_t i = 0; i < 1001; ++i) {
        const auto seller = i % 2 == 0 ? 2 : 1;
        const auto buyer = i % 2 == 0 ? 1 : 2;
        const auto time = i * 60'000'000'000ULL;
        ASSERT_TRUE(source.submit(seller, 2 * i + 1, basalt::Side::Sell, 50, 1, time));
        ASSERT_TRUE(source.submit(buyer, 2 * i + 2, basalt::Side::Buy, 50, 1, time));
    }
    const auto image = source.capture_state();
    ASSERT_TRUE(source.trades_truncated()); ASSERT_TRUE(source.bars_truncated());
    auto target_initial = World::create(valid_genesis());
    ASSERT_TRUE(target_initial);
    ExchangeWorld target(std::move(target_initial.value()));
    ASSERT_TRUE(target.restore_state(image));
    EXPECT_TRUE(target.trades_truncated()); EXPECT_TRUE(target.bars_truncated());
    EXPECT_EQ(target.recent_trades().size(), 1000U);
    EXPECT_EQ(target.bars().size(), 1000U);
    EXPECT_EQ(target.market_totals(1).execution_count, 1001U);
    EXPECT_EQ(target.recent_trades().front().trade, source.recent_trades().front().trade);
    EXPECT_TRUE(target.verify_invariants());
    auto encoded = serialize_exchange_state_json(image);
    ASSERT_TRUE(encoded);
    auto decoded = parse_exchange_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    ASSERT_TRUE(target.restore_state(decoded.value()));
    EXPECT_TRUE(target.trades_truncated()); EXPECT_TRUE(target.bars_truncated());
    EXPECT_EQ(target.recent_trades().front().trade, source.recent_trades().front().trade);
    EXPECT_EQ(target.market_totals(1).execution_count, 1001U);
}

TEST(EconomyExchangeState, RestoresFeeRecipientsAndOverflowedTotals) {
    for (const std::uint64_t recipient : {1ULL, 2ULL}) {
        auto config = valid_genesis();
        config.version = 6; config.buyer_fee_bps = 100; config.fee_recipient_participant_id = recipient;
        auto initial = World::create(config); ASSERT_TRUE(initial);
        ExchangeWorld source(std::move(initial.value()));
        ASSERT_TRUE(source.submit(2, 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(source.submit(1, 2, basalt::Side::Buy, 50, 1));
        auto other = World::create(config); ASSERT_TRUE(other);
        ExchangeWorld restored(std::move(other.value()));
        ASSERT_TRUE(restored.restore_state(source.capture_state()));
        EXPECT_EQ(restored.ownership().accounts().at(1).cash, source.ownership().accounts().at(1).cash);
        EXPECT_EQ(restored.ownership().accounts().at(2).cash, source.ownership().accounts().at(2).cash);
    }
    auto config = valid_genesis();
    config.issued_cash = 1'000'000'000'000'000'000LL;
    config.issued_assets = 1'000'000;
    config.allocations = {{1, config.issued_cash, 0}, {2, 0, config.issued_assets}};
    auto initial = World::create(config); ASSERT_TRUE(initial);
    ExchangeWorld source(std::move(initial.value()));
    for (std::uint64_t i = 0; i < 19; ++i) {
        const auto seller = i % 2 == 0 ? 2 : 1, buyer = i % 2 == 0 ? 1 : 2;
        ASSERT_TRUE(source.submit(seller, 2 * i + 1, basalt::Side::Sell, 1'000'000'000'000LL, 1'000'000));
        ASSERT_TRUE(source.submit(buyer, 2 * i + 2, basalt::Side::Buy, 1'000'000'000'000LL, 1'000'000));
    }
    auto other = World::create(config); ASSERT_TRUE(other);
    ExchangeWorld restored(std::move(other.value()));
    ASSERT_TRUE(restored.restore_state(source.capture_state()));
    EXPECT_FALSE(restored.market_totals(1).notional_minor);
    EXPECT_EQ(restored.market_totals(1).execution_count, 19U);
    EXPECT_TRUE(restored.verify_invariants());
    auto encoded = serialize_exchange_state_json(source.capture_state());
    ASSERT_TRUE(encoded);
    auto decoded = parse_exchange_state_json(encoded.value());
    ASSERT_TRUE(decoded);
    ASSERT_TRUE(restored.restore_state(decoded.value()));
    EXPECT_FALSE(restored.market_totals(1).notional_minor);
    EXPECT_EQ(restored.market_totals(1).execution_count, 19U);
}

TEST(EconomyExchange, OwnershipPreflightMatchesSubmissionWithoutChangingState) {
    auto config = valid_genesis();
    config.version = 6;
    config.allocations.push_back({3, 0, 0});
    config.additional_instruments = {{2, "COPPER", 1, 5, {{2, 5}}}};
    config.buyer_fee_bps = 100;
    config.fee_recipient_participant_id = 3;
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    EXPECT_FALSE(exchange.validate_submission(1, 1, 1, basalt::Side::Buy, 50, 20)); // fee requires 1,020
    EXPECT_TRUE(exchange.validate_submission(1, 1, 1, basalt::Side::Buy, 50, 19));
    EXPECT_FALSE(exchange.validate_submission(2, 2, 2, basalt::Side::Sell, 50, 6));
    EXPECT_TRUE(exchange.working_orders().empty());
    EXPECT_EQ(exchange.ownership().accounts().at(1).reserved_cash, 0);
    ASSERT_TRUE(exchange.submit(1, 1, basalt::Side::Buy, 50, 19));
    EXPECT_FALSE(exchange.validate_submission(1, 1, 2, basalt::Side::Buy, 50, 1));
    EXPECT_FALSE(exchange.validate_submission(1, 1, 1, basalt::Side::Buy, 50, 19));
    EXPECT_TRUE(exchange.validate_submission(2, 2, 2, basalt::Side::Sell, 50, 5));
    EXPECT_EQ(exchange.ownership().accounts().at(1).reserved_cash, 969);
    EXPECT_TRUE(exchange.verify_invariants());
}

TEST(EconomyExchange, ParticipantWorkingIdsIncludeAllMarketsOnlyForOwner) {
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 1, 20, {{1, 10}, {2, 10}}}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(1, 10, basalt::Side::Buy, 10, 1));
    ASSERT_TRUE(exchange.submit_instrument(2, 1, 11, basalt::Side::Sell, 30, 1));
    ASSERT_TRUE(exchange.submit_instrument(2, 2, 12, basalt::Side::Sell, 31, 1));
    EXPECT_EQ(exchange.working_order_ids(1), (std::vector<basalt::OrderId>{10, 11}));
    EXPECT_EQ(exchange.working_order_ids(2), (std::vector<basalt::OrderId>{12}));
    ASSERT_TRUE(exchange.cancel(1, 11));
    EXPECT_EQ(exchange.working_order_ids(1), (std::vector<basalt::OrderId>{10}));
}

TEST(EconomyExchange, ParticipantWorkingIdsTrackFillsSelfTradeAndCopies) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    ExchangeWorld exchange(std::move(initial.value()));
    ASSERT_TRUE(exchange.submit(2, 12, basalt::Side::Sell, 50, 3));
    ASSERT_TRUE(exchange.submit(1, 10, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(exchange.submit(1, 11, basalt::Side::Buy, 41, 1));
    ASSERT_TRUE(exchange.submit(2, 13, basalt::Side::Sell, 40, 2));
    EXPECT_EQ(exchange.working_order_ids(1), (std::vector<basalt::OrderId>{10}));
    EXPECT_EQ(exchange.working_order_ids(2), (std::vector<basalt::OrderId>{12}));
    ASSERT_TRUE(exchange.submit(1, 14, basalt::Side::Sell, 55, 1));
    const auto ioc = exchange.submit_instrument(1, 1, 15, basalt::Side::Buy, 60, 5, 0, 0, false, true);
    ASSERT_TRUE(ioc);
    EXPECT_EQ(ioc.value().filled_quantity, 3U);
    EXPECT_FALSE(ioc.value().stp_cancellations.empty());
    EXPECT_EQ(exchange.working_order_ids(1), (std::vector<basalt::OrderId>{10, 14}));
    EXPECT_TRUE(exchange.working_order_ids(2).empty());
    EXPECT_TRUE(exchange.verify_invariants());
    ExchangeWorld copied(exchange);
    ASSERT_TRUE(copied.cancel(1, 14));
    EXPECT_EQ(copied.working_order_ids(1), (std::vector<basalt::OrderId>{10}));
    EXPECT_EQ(exchange.working_order_ids(1), (std::vector<basalt::OrderId>{10, 14}));
    EXPECT_TRUE(copied.verify_invariants());
}

TEST(EconomyRuntime, ScheduledParticipantSkipsOrdersFilledEarlierInSameCycle) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 0}, {2, 500, 10}};
    config.autonomous_demo = true;
    config.participant_model_version = 10;
    config.participants = {{1, 2, 0, 54, 10, ParticipantStrategy::MarketMaker},
                           {2, 1, 0, 50, 20, ParticipantStrategy::MarketMaker}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.step());
    const auto first = runtime.snapshot();
    ASSERT_EQ(first.working_orders.size(), 2U);
    ASSERT_TRUE(runtime.step());
    const auto second = runtime.snapshot();
    ASSERT_FALSE(second.trades.empty());
    EXPECT_EQ(second.trades.front().buyer_account_id, "1");
    EXPECT_EQ(second.trades.front().seller_account_id, "2");
    EXPECT_TRUE(runtime.integrity().exchange_ok);
    const auto replay = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replay);
    EXPECT_EQ(replay.value()->snapshot().trades.front().trade, second.trades.front().trade);
    EXPECT_TRUE(replay.value()->integrity().exchange_ok);
}

TEST(EconomyRuntime, ParticipantScheduleDoesNotReplaceManualOrders) {
    auto config = valid_genesis();
    config.allocations = {{1, 500, 5}, {2, 500, 5}};
    config.autonomous_demo = true;
    config.participant_model_version = 3;
    config.participants = {{1, 3, 2, 50, 10}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(1, 7, basalt::Side::Sell, 80, 1));
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.snapshot().working_orders.size(), 1U);
    ASSERT_TRUE(runtime.step());
    const auto generated = runtime.accepted_order(1, 9'000'000'000'000'000ULL - 2 * 10001);
    ASSERT_TRUE(generated);
    EXPECT_TRUE(generated->autonomous);
    EXPECT_EQ(generated->accepted_revision, 3U);
    const auto manual = runtime.accepted_order(1, 7);
    ASSERT_TRUE(manual); EXPECT_FALSE(manual->autonomous); EXPECT_EQ(manual->accepted_revision, 1U);
    auto cloned = runtime.clone();
    auto replayed = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(replayed);
    for (auto* copy : {cloned.get(), replayed.value().get()}) {
        const auto copied_manual = copy->accepted_order(1, 7);
        const auto copied_auto = copy->accepted_order(1, 9'000'000'000'000'000ULL - 2 * 10001);
        ASSERT_TRUE(copied_manual); ASSERT_TRUE(copied_auto);
        EXPECT_FALSE(copied_manual->autonomous); EXPECT_EQ(copied_manual->accepted_revision, 1U);
        EXPECT_TRUE(copied_auto->autonomous); EXPECT_EQ(copied_auto->accepted_revision, 3U);
    }
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(runtime.step());
    const auto orders = runtime.snapshot().working_orders;
    EXPECT_TRUE(std::any_of(orders.begin(), orders.end(), [](const auto& order) { return order.id == 7; }));
}

TEST(EconomyGenesis, RejectsInvalidScheduledParticipants) {
    auto config = valid_genesis();
    config.participant_model_version = 3;
    config.participants = {{1, 0, 0, 50, 10}};
    EXPECT_FALSE(World::create(config));
    config.participants = {{1, 2, 2, 50, 10}};
    EXPECT_FALSE(World::create(config));
    config.participants = {{1, 1, 0, 50, 10}, {1, 1, 0, 50, 10}};
    EXPECT_FALSE(World::create(config));
    config.participants = {{99, 1, 0, 50, 10}};
    EXPECT_FALSE(World::create(config));
    config.participant_model_version = 8;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::Noise, 99}};
    EXPECT_FALSE(World::create(config));
}

TEST(EconomyHistory, ExportsFinalizedExecutionsAtExactResearchScale) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 2));
    EXPECT_FALSE(export_history(runtime.snapshot(), 1));
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(runtime.step());
    auto snapshot = runtime.snapshot();
    auto exported = export_history(snapshot, 1);
    ASSERT_TRUE(exported);
    EXPECT_EQ(exported.value().bar_count, 1U);
    auto parsed = basalt::persistence::HistoryStore::parse_csv(exported.value().csv);
    ASSERT_TRUE(parsed);
    ASSERT_EQ(parsed.value().size(), 1U);
    EXPECT_EQ(parsed.value()[0].open_time_ns, 2);
    EXPECT_EQ(parsed.value()[0].open_micro, 5000);
    EXPECT_EQ(parsed.value()[0].volume, 2U);
    EXPECT_FALSE(export_history(snapshot, 999));
    snapshot.genesis.currency_decimals = 9;
    const auto imprecise = export_history(snapshot, 1);
    ASSERT_FALSE(imprecise);
    EXPECT_EQ(imprecise.error().code, "HISTORY_PRECISION");
    snapshot.genesis.currency_decimals = 0;
    const auto whole = export_history(snapshot, 1);
    ASSERT_TRUE(whole);
    const auto whole_bars = basalt::persistence::HistoryStore::parse_csv(whole.value().csv);
    ASSERT_TRUE(whole_bars);
    EXPECT_EQ(whole_bars.value()[0].open_micro, 500000);
}

TEST(EconomyRuntime, BarsAggregateOnlyCommittedTradesByVirtualMinute) {
    auto config = valid_genesis();
    config.allocations = {{1, 1000, 0}, {2, 0, 10}};
    auto initial = World::create(config);
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 40, 2));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 40, 2));
    ASSERT_TRUE(runtime.submit(2, 3, basalt::Side::Sell, 60, 3));
    ASSERT_TRUE(runtime.submit(1, 4, basalt::Side::Buy, 60, 3));
    for (int i = 0; i < 60; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(2, 5, basalt::Side::Sell, 50, 1));
    ASSERT_TRUE(runtime.submit(1, 6, basalt::Side::Buy, 50, 1));
    auto snapshot = runtime.snapshot();
    ASSERT_EQ(snapshot.bars.size(), 2U);
    EXPECT_EQ(snapshot.bars[0].open, 40);
    EXPECT_EQ(snapshot.bars[0].high, 60);
    EXPECT_EQ(snapshot.bars[0].low, 40);
    EXPECT_EQ(snapshot.bars[0].close, 60);
    EXPECT_EQ(snapshot.bars[0].volume, 5U);
    EXPECT_EQ(snapshot.bars[0].trade_count, 2U);
    EXPECT_EQ(snapshot.bars[1].start_ns, 60'000'000'000ULL);
    EXPECT_EQ(snapshot.bars[1].volume, 1U);
    EXPECT_EQ(snapshot.bars[1].trade_count, 1U);
    EXPECT_FALSE(snapshot.bars_truncated);
    EXPECT_TRUE(runtime.submit(1, 6, basalt::Side::Buy, 50, 1));
    EXPECT_EQ(runtime.snapshot().bars.size(), 2U);
}

TEST(EconomyRuntime, JournalReplaysOwnershipBookTimeAndHistory) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 8));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 60, 4));
    ASSERT_TRUE(runtime.submit(1, 3, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(runtime.cancel(1, 3));
    EXPECT_FALSE(runtime.submit(1, 2, basalt::Side::Buy, 1, 1));
    auto journal = runtime.journal();
    EXPECT_EQ(journal.commands.size(), 5U);
    auto restored = WorldRuntime::replay(journal);
    ASSERT_TRUE(restored);
    const auto expected = runtime.snapshot();
    const auto actual = restored.value()->snapshot();
    EXPECT_EQ(actual.revision, expected.revision);
    EXPECT_EQ(actual.virtual_time_ns, expected.virtual_time_ns);
    EXPECT_EQ(actual.accounts.at(1).cash, expected.accounts.at(1).cash);
    EXPECT_EQ(actual.accounts.at(2).reserved_assets, expected.accounts.at(2).reserved_assets);
    EXPECT_EQ(actual.book.asks.front().total_volume, expected.book.asks.front().total_volume);
    ASSERT_EQ(actual.working_orders.size(), 1U);
    EXPECT_EQ(actual.working_orders[0].participant, 2U);
    EXPECT_EQ(actual.working_orders[0].reserved_assets, 4U);
    ASSERT_EQ(actual.trades.size(), 1U);
    EXPECT_EQ(actual.trades[0].trade, expected.trades[0].trade);
    ASSERT_EQ(actual.bars.size(), 1U);
    EXPECT_EQ(actual.bars[0].volume, expected.bars[0].volume);
    EXPECT_EQ(actual.bars[0].trade_count, expected.bars[0].trade_count);
    auto duplicated = journal;
    duplicated.commands.push_back(journal.commands.front());
    EXPECT_FALSE(WorldRuntime::replay(duplicated));
    journal.commands.push_back({WorldCommandKind::Cancel, 1, 999});
    EXPECT_FALSE(WorldRuntime::replay(journal));
}

TEST(EconomyRuntime, VolatileCompactionRenewsWindowAndReplaysSettlement) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 60, 2));
    const auto before = runtime.status();
    ASSERT_TRUE(runtime.compact_checkpoint());
    EXPECT_EQ(runtime.status().revision, before.revision);
    EXPECT_EQ(runtime.status().command_capacity, before.command_capacity + 2);
    EXPECT_TRUE(runtime.journal().commands.empty());
    ASSERT_TRUE(runtime.cancel(2, 1));
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    auto retry = restored.value()->submit(1, 2, basalt::Side::Buy, 60, 2);
    ASSERT_TRUE(retry);
    EXPECT_EQ(retry.value().trades.size(), 1U);
    EXPECT_EQ(restored.value()->status().revision, 3U);
    EXPECT_TRUE(restored.value()->snapshot().working_orders.empty());
    EXPECT_EQ(restored.value()->snapshot().trades.size(), 1U);
}

TEST(EconomyRuntime, OrderRetryReturnsOriginalOutcomeWithoutRepeatingTrade) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 4));
    auto first = runtime.submit(1, 2, basalt::Side::Buy, 60, 4);
    ASSERT_TRUE(first);
    auto retry = runtime.submit(1, 2, basalt::Side::Buy, 60, 4);
    ASSERT_TRUE(retry);
    EXPECT_EQ(retry.value().trades[0].trade, first.value().trades[0].trade);
    EXPECT_EQ(runtime.snapshot().revision, 2U);
    EXPECT_EQ(runtime.snapshot().trades.size(), 1U);
    EXPECT_FALSE(runtime.submit(1, 2, basalt::Side::Buy, 61, 4));
    auto restored = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(restored);
    auto after_restart = restored.value()->submit(1, 2, basalt::Side::Buy, 60, 4);
    ASSERT_TRUE(after_restart);
    EXPECT_EQ(after_restart.value().trades[0].trade, first.value().trades[0].trade);
    EXPECT_EQ(restored.value()->snapshot().revision, 2U);
}

TEST(EconomyRuntime, LifetimeOrderCeilingPreservesReceiptsAndAllowsCancellation) {
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.participant_model_version = 5;
    config.participants = {{1, 1, 0, 50, 10, ParticipantStrategy::MarketMaker}};
    auto opening = World::create(config);
    ASSERT_TRUE(opening);
    WorldRuntime original(std::move(opening.value()));
    ASSERT_TRUE(original.submit(2, 1, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(original.submit_protected(0, 1, 2, basalt::Side::Buy, 1, 1));

    constexpr auto capacity = ExchangeWorld::accepted_order_capacity;
    auto image = original.capture_state_image();
    const auto unmatched = image.exchange.receipts.at(2);
    // Extend a genuine unfilled IOC receipt with the counters each equivalent
    // command would advance. The orders leave the settled ledger and book intact.
    for (basalt::OrderId id = 3; id < capacity; ++id) {
        auto receipt = unmatched;
        receipt.accepted_revision = ++image.revision;
        receipt.result.order_id = id;
        receipt.result.sequence = ++image.exchange.engine.next_sequence;
        image.exchange.receipts.emplace(id, std::move(receipt));
    }
    auto result = WorldRuntime::restore_state_image(image);
    ASSERT_TRUE(result);
    auto& runtime = *result.value();
    ASSERT_EQ(runtime.status().accepted_order_count, capacity - 1);
    const auto final_order = runtime.submit_protected(0, 1, capacity, basalt::Side::Buy, 50, 1);
    ASSERT_TRUE(final_order);
    ASSERT_EQ(final_order.value().trades.size(), 1U);
    ASSERT_TRUE(runtime.submit_protected(0, 1, 2, basalt::Side::Buy, 1, 1));
    ASSERT_TRUE(runtime.submit_protected(0, 1, capacity, basalt::Side::Buy, 50, 1));
    const auto rejection = runtime.submit(1, capacity + 1, basalt::Side::Buy, 1, 1);
    ASSERT_FALSE(rejection);
    EXPECT_EQ(rejection.error().code, "ORDER_CAPACITY");
    const auto step = runtime.step();
    ASSERT_FALSE(step);
    EXPECT_EQ(step.error().code, "ORDER_CAPACITY");
    ASSERT_EQ(runtime.status().revision, capacity);
    ASSERT_EQ(runtime.snapshot().accounts.at(2).reserved_assets, 1U);
    ASSERT_TRUE(runtime.cancel(2, 1));

    ASSERT_TRUE(runtime.compact_checkpoint());
    auto reopened = WorldRuntime::replay(runtime.journal());
    ASSERT_TRUE(reopened);
    const auto recovered = reopened.value()->snapshot();
    EXPECT_EQ(recovered.revision, capacity + 1);
    EXPECT_EQ(recovered.virtual_time_ns, config.start_time_ns);
    EXPECT_EQ(recovered.accepted_order_count, capacity);
    ASSERT_EQ(recovered.trades.size(), 1U);
    EXPECT_EQ(recovered.accounts.at(1).cash, 950);
    EXPECT_EQ(recovered.accounts.at(2).cash, 50);
    EXPECT_EQ(recovered.accounts.at(2).reserved_assets, 0U);
    EXPECT_TRUE(reopened.value()->integrity().exchange_ok);
    const auto receipt = reopened.value()->accepted_order(1, capacity);
    ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->cumulative_filled, 1U);

    const auto path = std::filesystem::temp_directory_path() /
        ("basalt-capacity-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bcp");
    ASSERT_TRUE(save_checkpoint(runtime, path));
    {
        auto durable = DurableWorld::open_existing(path, config.world_id);
        ASSERT_TRUE(durable);
        ASSERT_EQ(durable.value()->status().accepted_order_count, capacity);
        const auto retry = durable.value()->submit_protected(0, 1, capacity, basalt::Side::Buy, 50, 1);
        ASSERT_TRUE(retry);
        ASSERT_EQ(retry.value().trades.size(), 1U);
        EXPECT_EQ(retry.value().trades.front().trade, final_order.value().trades.front().trade);
        EXPECT_EQ(durable.value()->status().revision, capacity + 1);
        EXPECT_TRUE(durable.value()->integrity().ledger_ok);
        EXPECT_TRUE(durable.value()->integrity().exchange_ok);
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path;
    lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
}

TEST(EconomyRuntime, ConsecutiveStepsUseBoundedJournalAndRetainOrderRevisions) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 2));
    for (int i = 0; i < 20001; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 1));
    const auto journal = runtime.journal();
    ASSERT_EQ(journal.commands.size(), 3U);
    EXPECT_EQ(journal.commands[1].repeat, 20001U);
    EXPECT_EQ(runtime.status().revision, 20003U);
    EXPECT_EQ(runtime.status().journal_entry_count, 3U);
    ASSERT_TRUE(runtime.accepted_order(1, 2));
    EXPECT_EQ(runtime.accepted_order(1, 2)->accepted_revision, 20003U);
    auto restored = WorldRuntime::replay(journal);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 20003U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, runtime.snapshot().accounts.at(1).cash);
    ASSERT_TRUE(restored.value()->accepted_order(1, 2));
    EXPECT_EQ(restored.value()->accepted_order(1, 2)->accepted_revision, 20003U);
    const auto path = std::filesystem::temp_directory_path() / ("basalt-runs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bcp");
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto loaded = load_checkpoint(path);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value()->snapshot().revision, 20003U);
    EXPECT_EQ(loaded.value()->journal().commands.size(), 3U);
    auto invalid = journal;
    invalid.commands.front().repeat = 2;
    EXPECT_FALSE(WorldRuntime::replay(invalid));
    invalid = journal;
    invalid.commands[1].repeat = 0;
    EXPECT_FALSE(WorldRuntime::replay(invalid));
    for (std::size_t i = 20003; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(runtime.step());
    const auto full = runtime.step();
    ASSERT_FALSE(full);
    EXPECT_EQ(full.error().message, "World transition limit reached");
    const auto preflight = runtime.validate_step();
    ASSERT_FALSE(preflight);
    EXPECT_EQ(preflight.error().message, full.error().message);
    const auto order_capacity = runtime.validate_new_order_capacity();
    ASSERT_FALSE(order_capacity);
    EXPECT_EQ(order_capacity.error().message, full.error().message);
    EXPECT_EQ(runtime.status().revision, WorldRuntime::max_commands);
    EXPECT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 1));
    EXPECT_TRUE(std::filesystem::remove(path));
}

TEST(EconomyRuntime, AlternatingCommandsRespectJournalEntryLimit) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (std::uint64_t id = 1; id <= WorldRuntime::max_journal_entries / 2; ++id) {
        ASSERT_TRUE(runtime.submit(1, id, basalt::Side::Buy, 1, 1));
        ASSERT_TRUE(runtime.cancel(1, id));
    }
    EXPECT_EQ(runtime.status().journal_entry_count, WorldRuntime::max_journal_entries);
    EXPECT_EQ(runtime.status().revision, WorldRuntime::max_journal_entries);
    const auto full = runtime.step();
    ASSERT_FALSE(full);
    EXPECT_EQ(full.error().message, "World journal entry limit reached");
    const auto preflight = runtime.validate_step();
    ASSERT_FALSE(preflight);
    EXPECT_EQ(preflight.error().message, full.error().message);
    const auto order_capacity = runtime.validate_new_order_capacity();
    ASSERT_FALSE(order_capacity);
    EXPECT_EQ(order_capacity.error().message, full.error().message);
    EXPECT_TRUE(runtime.submit(1, 1, basalt::Side::Buy, 1, 1));
    const auto invalid_cancel = runtime.cancel(1, 999999);
    ASSERT_FALSE(invalid_cancel);
    EXPECT_EQ(invalid_cancel.error().code, "JOURNAL_FULL");
    EXPECT_EQ(invalid_cancel.error().message, "World journal entry limit reached");
    EXPECT_EQ(runtime.status().revision, WorldRuntime::max_journal_entries);
}

TEST(EconomyRuntime, FullJournalCanExtendAnExistingStepRun) {
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (std::uint64_t id = 1; id < WorldRuntime::max_journal_entries / 2; ++id) {
        ASSERT_TRUE(runtime.submit(1, id, basalt::Side::Buy, 1, 1));
        ASSERT_TRUE(runtime.cancel(1, id));
    }
    ASSERT_TRUE(runtime.submit(1, WorldRuntime::max_journal_entries / 2, basalt::Side::Buy, 1, 1));
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.status().journal_entry_count, WorldRuntime::max_journal_entries);
    EXPECT_TRUE(runtime.validate_step());
    EXPECT_FALSE(runtime.validate_new_order_capacity());
    ASSERT_TRUE(runtime.step());
    EXPECT_EQ(runtime.status().journal_entry_count, WorldRuntime::max_journal_entries);
    EXPECT_EQ(runtime.journal().commands.back().repeat, 2U);
}

TEST(EconomyCheckpoint, RejectsAmbiguousOrExcessivelyNestedChecksummedJson) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("basalt-checkpoint-json-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto path = directory / "world.bcp";
    const auto genesis = serialize_genesis_json(valid_genesis());
    const auto save = [&](const std::string& blob) {
        return basalt::persistence::CheckpointStore(path).save({0, "basalt-world-journal-v1", blob});
    };
    const auto valid = "{\"schema_version\":2,\"genesis\":" + genesis + ",\"commands\":[]}";
    ASSERT_TRUE(save(valid));
    ASSERT_TRUE(load_checkpoint(path));
    const auto duplicate = "{\"schema_version\":1,\"schema_vers\\u0069on\":2,\"genesis\":" + genesis + ",\"commands\":[]}";
    ASSERT_TRUE(save(duplicate));
    auto loaded = load_checkpoint(path);
    ASSERT_FALSE(loaded); EXPECT_EQ(loaded.error().code, "WORLD_CHECKPOINT_INVALID");
    auto bad_genesis = genesis;
    bad_genesis.insert(1, "\"world_id\":\"another\",");
    ASSERT_TRUE(save("{\"schema_version\":2,\"genesis\":" + bad_genesis + ",\"commands\":[]}"));
    loaded = load_checkpoint(path);
    ASSERT_FALSE(loaded); EXPECT_EQ(loaded.error().code, "WORLD_CHECKPOINT_INVALID");
    const auto boundary = "{\"schema_version\":2,\"genesis\":" + genesis + ",\"commands\":[],\"extra\":" +
        std::string(63, '[') + "0" + std::string(63, ']') + "}";
    ASSERT_TRUE(save(boundary));
    EXPECT_TRUE(load_checkpoint(path));
    const auto deep = "{\"schema_version\":2,\"genesis\":" + genesis + ",\"commands\":[],\"extra\":" +
        std::string(100, '[') + "0" + std::string(100, ']') + "}";
    ASSERT_TRUE(save(deep));
    const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
    const auto original = read();
    loaded = load_checkpoint(path);
    ASSERT_FALSE(loaded); EXPECT_EQ(loaded.error().code, "WORLD_CHECKPOINT_INVALID");
    EXPECT_EQ(read(), original);
    ASSERT_TRUE(save(valid));
    EXPECT_TRUE(load_checkpoint(path));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(directory));
}

TEST(EconomyCheckpoint, RestoresAndDetectsCorruption) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("basalt-economy-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto path = directory / "world.bcp";
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 5));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 3));
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    const auto state = restored.value()->snapshot();
    EXPECT_EQ(state.revision, 3U);
    EXPECT_EQ(state.virtual_time_ns, 1'000'000'100LL);
    EXPECT_EQ(state.accounts.at(1).cash, 850);
    EXPECT_EQ(state.accounts.at(2).reserved_assets, 2U);
    ASSERT_EQ(state.trades.size(), 1U);
    ASSERT_EQ(state.bars.size(), 1U);
    EXPECT_EQ(state.book.asks.front().total_volume, 2U);
    const auto partial = restored.value()->accepted_order(2, 1);
    ASSERT_TRUE(partial);
    EXPECT_EQ(partial->current_status, basalt::OrderStatus::PartiallyFilled);
    EXPECT_EQ(partial->cumulative_filled, 3U);
    ASSERT_TRUE(restored.value()->cancel(2, 1));
    ASSERT_TRUE(save_checkpoint(*restored.value(), path));
    auto after_cancel = load_checkpoint(path);
    ASSERT_TRUE(after_cancel);
    const auto cancelled = after_cancel.value()->accepted_order(2, 1);
    ASSERT_TRUE(cancelled);
    EXPECT_EQ(cancelled->current_status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(cancelled->cumulative_filled, 3U);
    EXPECT_TRUE(after_cancel.value()->integrity().exchange_ok);
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(file);
    file.seekp(-1, std::ios::end);
    file.put('!');
    file.close();
    EXPECT_FALSE(load_checkpoint(path));
    std::filesystem::remove(path);
    std::filesystem::remove(directory);
}

TEST(EconomyCheckpoint, CompactStepRunsPreserveSequenceAndReadVersionOne) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-compact-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 5));
    for (int i = 0; i < 100; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(runtime.submit(1, 2, basalt::Side::Buy, 50, 3));
    ASSERT_TRUE(save_checkpoint(runtime, path));
    basalt::persistence::CheckpointStore store(path);
    auto stored = store.load();
    ASSERT_TRUE(stored);
    auto document = nlohmann::json::parse(stored.value().state_blob);
    ASSERT_EQ(document.at("schema_version"), 2);
    ASSERT_EQ(document.at("commands").size(), 3U);
    EXPECT_EQ(document.at("commands").at(1), (nlohmann::json::array({2, 100})));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 102U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 850);
    ASSERT_TRUE(restored.value()->accepted_order(1, 2));
    EXPECT_EQ(restored.value()->accepted_order(1, 2)->accepted_revision, 102U);
    auto legacy = document;
    legacy["schema_version"] = 1;
    auto old_steps = nlohmann::json::array();
    old_steps.push_back(document["commands"][0]);
    for (int i = 0; i < 100; ++i) old_steps.push_back({2, 0, 0, 0, 0, 0});
    old_steps.push_back(document["commands"][2]);
    legacy["commands"] = old_steps;
    auto record = stored.value();
    record.state_blob = legacy.dump();
    ASSERT_TRUE(store.save(record));
    ASSERT_TRUE(load_checkpoint(path));
    auto duplicated = document;
    duplicated["commands"].push_back(document["commands"][2]);
    record.event_sequence = 103;
    record.state_blob = duplicated.dump();
    ASSERT_TRUE(store.save(record));
    EXPECT_FALSE(load_checkpoint(path));
    record.event_sequence = 102;
    document["commands"][1][1] = 0;
    record.state_blob = document.dump();
    ASSERT_TRUE(store.save(record));
    EXPECT_FALSE(load_checkpoint(path));
    document["commands"][1][1] = 100001;
    record.state_blob = document.dump();
    ASSERT_TRUE(store.save(record));
    EXPECT_FALSE(load_checkpoint(path));
    document["commands"][1][1] = 99;
    record.state_blob = document.dump();
    ASSERT_TRUE(store.save(record));
    EXPECT_FALSE(load_checkpoint(path));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyCheckpoint, RestoresAdditionalAssetGenesis) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-assets-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    auto world = World::create(config);
    ASSERT_TRUE(world);
    WorldRuntime runtime(std::move(world.value()));
    ASSERT_TRUE(runtime.submit(2, 7, basalt::Side::Sell, 50, 2));
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().genesis.additional_instruments.at(0).symbol, "COPPER");
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).additional_assets.at(2).quantity, 5U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(2).reserved_assets, 2U);
    config.version = 3;
    config.companies = {{1, "Ore Works", "Materials", 1, 50}, {2, "Copper Labs", "Technology", 2, 25}};
    auto with_companies = World::create(config);
    ASSERT_TRUE(with_companies);
    WorldRuntime companies(std::move(with_companies.value()));
    ASSERT_TRUE(save_checkpoint(companies, path));
    auto loaded_companies = load_checkpoint(path);
    ASSERT_TRUE(loaded_companies);
    EXPECT_EQ(loaded_companies.value()->snapshot().genesis.companies.at(1).name, "Copper Labs");
    EXPECT_EQ(loaded_companies.value()->snapshot().genesis.companies.at(1).fundamental_ticks, 25U);
    config.version = 4;
    config.indices = {{1, "Both", 10000, {1, 2}}};
    auto indexed = World::create(config);
    ASSERT_TRUE(indexed);
    WorldRuntime indexed_runtime(std::move(indexed.value()));
    ASSERT_TRUE(save_checkpoint(indexed_runtime, path));
    auto indexed_restored = load_checkpoint(path);
    ASSERT_TRUE(indexed_restored);
    EXPECT_EQ(indexed_restored.value()->snapshot().genesis.indices.at(0).company_ids.size(), 2U);
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyCheckpoint, RestoresConfiguredParticipantCycle) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-cycle-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.autonomous_demo = true;
    auto world = World::create(config);
    ASSERT_TRUE(world);
    WorldRuntime runtime(std::move(world.value()));
    ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto restored = load_checkpoint(path);
    ASSERT_TRUE(restored);
    EXPECT_TRUE(restored.value()->snapshot().genesis.autonomous_demo);
    ASSERT_EQ(restored.value()->snapshot().trades.size(), 1U);
    const auto restored_order = restored.value()->accepted_order(1, restored.value()->snapshot().trades[0].trade.buy_order_id);
    ASSERT_TRUE(restored_order);
    EXPECT_TRUE(restored_order->autonomous);
    ASSERT_TRUE(restored.value()->step());
    EXPECT_EQ(restored.value()->snapshot().trades.size(), 2U);
    config.participant_model_version = 2;
    auto varied_world = World::create(config);
    ASSERT_TRUE(varied_world);
    WorldRuntime varied(std::move(varied_world.value()));
    for (int i = 0; i < 8; ++i) ASSERT_TRUE(varied.step());
    ASSERT_TRUE(save_checkpoint(varied, path));
    auto varied_restored = load_checkpoint(path);
    ASSERT_TRUE(varied_restored);
    EXPECT_EQ(varied_restored.value()->snapshot().genesis.participant_model_version, 2U);
    EXPECT_EQ(varied_restored.value()->snapshot().trades.size(), varied.snapshot().trades.size());
    EXPECT_EQ(varied_restored.value()->snapshot().accounts.at(1).cash, varied.snapshot().accounts.at(1).cash);
    config.participant_model_version = 3;
    config.participants = {{1, 1, 0, 50, 10}, {2, 2, 1, 50, 10}};
    auto scheduled_world = World::create(config);
    ASSERT_TRUE(scheduled_world);
    WorldRuntime scheduled(std::move(scheduled_world.value()));
    for (int i = 0; i < 20; ++i) ASSERT_TRUE(scheduled.step());
    ASSERT_TRUE(save_checkpoint(scheduled, path));
    auto scheduled_restored = load_checkpoint(path);
    ASSERT_TRUE(scheduled_restored);
    EXPECT_EQ(scheduled_restored.value()->snapshot().genesis.participants.size(), 2U);
    ASSERT_TRUE(scheduled.step());
    ASSERT_TRUE(scheduled_restored.value()->step());
    EXPECT_EQ(scheduled_restored.value()->snapshot().accounts.at(1).cash, scheduled.snapshot().accounts.at(1).cash);
    EXPECT_EQ(scheduled_restored.value()->snapshot().trades.size(), scheduled.snapshot().trades.size());
    config.participant_model_version = 4;
    config.participants[0].strategy = ParticipantStrategy::Value;
    auto value_world = World::create(config);
    ASSERT_TRUE(value_world);
    WorldRuntime value_runtime(std::move(value_world.value()));
    ASSERT_TRUE(value_runtime.submit(2, 10, basalt::Side::Sell, 45, 1));
    ASSERT_TRUE(value_runtime.step());
    ASSERT_TRUE(save_checkpoint(value_runtime, path));
    auto value_restored = load_checkpoint(path);
    ASSERT_TRUE(value_restored);
    EXPECT_EQ(value_restored.value()->snapshot().genesis.participants[0].strategy, ParticipantStrategy::Value);
    ASSERT_EQ(value_restored.value()->snapshot().trades.size(), 1U);
    EXPECT_EQ(value_restored.value()->snapshot().trades[0].trade.price, 45);
    config.participant_model_version = 5;
    config.participants[0].strategy = ParticipantStrategy::MarketMaker;
    auto maker_world = World::create(config);
    ASSERT_TRUE(maker_world);
    WorldRuntime maker(std::move(maker_world.value()));
    ASSERT_TRUE(maker.step());
    ASSERT_TRUE(save_checkpoint(maker, path));
    auto maker_restored = load_checkpoint(path);
    ASSERT_TRUE(maker_restored);
    EXPECT_EQ(maker_restored.value()->snapshot().genesis.participants[0].strategy, ParticipantStrategy::MarketMaker);
    EXPECT_EQ(maker_restored.value()->snapshot().accounts.at(1).reserved_cash, maker.snapshot().accounts.at(1).reserved_cash);
    config.participant_model_version = 6;
    config.participants[0].strategy = ParticipantStrategy::MeanReversion;
    auto mean_world = World::create(config);
    ASSERT_TRUE(mean_world);
    WorldRuntime mean_runtime(std::move(mean_world.value()));
    ASSERT_TRUE(mean_runtime.submit(2, 1, basalt::Side::Sell, 40, 2));
    ASSERT_TRUE(mean_runtime.submit(1, 2, basalt::Side::Buy, 40, 1));
    ASSERT_TRUE(mean_runtime.step());
    ASSERT_EQ(mean_runtime.snapshot().trades.size(), 2U);
    ASSERT_TRUE(save_checkpoint(mean_runtime, path));
    auto mean_restored = load_checkpoint(path);
    ASSERT_TRUE(mean_restored);
    EXPECT_EQ(mean_restored.value()->snapshot().genesis.participants[0].strategy, ParticipantStrategy::MeanReversion);
    ASSERT_EQ(mean_restored.value()->snapshot().trades.size(), 2U);
    EXPECT_EQ(mean_restored.value()->snapshot().trades.back().trade, mean_runtime.snapshot().trades.back().trade);
    config.participant_model_version = 7;
    config.participants[0].strategy = ParticipantStrategy::LiquidityTaker;
    auto taker_world = World::create(config);
    ASSERT_TRUE(taker_world);
    WorldRuntime taker(std::move(taker_world.value()));
    ASSERT_TRUE(taker.step());
    ASSERT_TRUE(save_checkpoint(taker, path));
    auto taker_restored = load_checkpoint(path);
    ASSERT_TRUE(taker_restored);
    EXPECT_EQ(taker_restored.value()->snapshot().genesis.participants[0].strategy, ParticipantStrategy::LiquidityTaker);
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyWarmup, NewWorldWarmsOnceAndRecoveryDoesNotRepeatIt) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-warmup-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = default_genesis();
    WarmupReport report;
    RuntimeSnapshot first;
    {
        auto world = DurableWorld::open(path, config, 20, &report);
        ASSERT_TRUE(world);
        EXPECT_EQ(report.steps, 20U);
        EXPECT_TRUE(world.value()->status().durable);
        EXPECT_EQ(world.value()->status().revision, 20U);
        first = world.value()->snapshot();
        EXPECT_EQ(first.revision, 20U);
        EXPECT_FALSE(first.trades.empty());
        EXPECT_FALSE(first.additional_markets.at(9002).trades.empty());
        for (const auto& [instrument, market] : first.additional_markets) {
            EXPECT_FALSE(market.trades.empty()) << "instrument " << instrument;
            EXPECT_FALSE(market.bars.empty()) << "instrument " << instrument;
        }
        const auto indices = observe_indices(first.genesis.indices, observe_companies(first));
        ASSERT_EQ(indices.size(), 3U);
        for (const auto& index : indices) EXPECT_EQ(index.status, "AVAILABLE");
    }
    {
        auto world = DurableWorld::open(path, config, 20, &report);
        ASSERT_TRUE(world);
        EXPECT_EQ(report.steps, 0U);
        const auto restored = world.value()->snapshot();
        EXPECT_EQ(restored.revision, first.revision);
        ASSERT_EQ(restored.trades.size(), first.trades.size());
        EXPECT_EQ(restored.trades.back().trade, first.trades.back().trade);
    }
    EXPECT_FALSE(DurableWorld::open(path, config, 201));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyWarmup, FailedWarmupDoesNotPublishCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-warmup-failure-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.autonomous_demo = true;
    config.tick_size = basalt::MAX_ORDER_PRICE;
    EXPECT_FALSE(DurableWorld::open(path, config, 1));
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, UnfundedOrdersLeaveCheckpointAndReservationsUnchanged) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-admission-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(1, 1, basalt::Side::Buy, 50, 19));
    const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
    const auto before = read();
    const auto unfunded = opened.value()->submit(1, 2, basalt::Side::Buy, 50, 2);
    ASSERT_FALSE(unfunded); EXPECT_EQ(unfunded.error().message, "Insufficient available ownership");
    const auto protected_order = opened.value()->submit_protected(1, 1, 3, basalt::Side::Buy, 50, 2);
    ASSERT_FALSE(protected_order); EXPECT_EQ(protected_order.error().message, "Insufficient available ownership");
    const auto uncovered = opened.value()->submit(2, 4, basalt::Side::Sell, 50, 11);
    ASSERT_FALSE(uncovered); EXPECT_EQ(uncovered.error().message, "Insufficient available ownership");
    EXPECT_EQ(opened.value()->status().revision, 1U);
    EXPECT_EQ(opened.value()->snapshot().accounts.at(1).reserved_cash, 950);
    EXPECT_EQ(read(), before);
    opened.value().reset();
    auto restored = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).reserved_cash, 950);
    EXPECT_TRUE(restored.value()->integrity().exchange_ok);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, ConditionalStepsRemainProtectedAcrossRecoveryAndCompaction) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-conditional-step-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    {
        PacedWorld paced(std::move(opened.value()));
        ASSERT_TRUE(paced.step_if_revision(0));
        auto stale = paced.step_if_revision(0);
        ASSERT_FALSE(stale); EXPECT_EQ(stale.error().code, "REVISION_MISMATCH");
        ASSERT_TRUE(paced.compact_checkpoint());
        ASSERT_TRUE(paced.play(1));
        auto running = paced.step_if_revision(1);
        ASSERT_FALSE(running); EXPECT_EQ(running.error().code, "WORLD_RUNNING");
        ASSERT_TRUE(paced.pause());
    }
    auto restored = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(restored);
    const auto stale = restored.value()->step_if_revision(0);
    ASSERT_FALSE(stale); EXPECT_EQ(stale.error().code, "REVISION_MISMATCH");
    EXPECT_EQ(restored.value()->status().revision, 1U);
    ASSERT_TRUE(restored.value()->step_if_revision(1));
    EXPECT_EQ(restored.value()->status().revision, 2U);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, RejectsClockOverflowWithoutChangingCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-clock-limit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.start_time_ns = std::numeric_limits<std::int64_t>::max();
    auto opened = DurableWorld::open(path, config);
    ASSERT_TRUE(opened);
    const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
    const auto before = read();
    ASSERT_FALSE(before.empty());
    const auto result = opened.value()->step();
    ASSERT_FALSE(result);
    EXPECT_EQ(opened.value()->status().revision, 0U);
    EXPECT_EQ(read(), before);
    opened.value().reset();
    auto restored = DurableWorld::open(path, config);
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->status().virtual_time_ns, config.start_time_ns);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, FullCheckpointStillRecognizesRetriesBeforeCapacityRejection) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-full-checkpoint-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis());
    ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(1, 1, basalt::Side::Buy, 1, 1));
    for (std::size_t i = 1; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(1, 1, basalt::Side::Buy, 1, 1));
    const auto conflicting = opened.value()->submit(1, 1, basalt::Side::Buy, 2, 1);
    ASSERT_FALSE(conflicting); EXPECT_EQ(conflicting.error().code, "ORDER_REJECTED");
    const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
    const auto before = read();
    for (const auto point : {basalt::persistence::detail::StorageFailurePoint::Write, basalt::persistence::detail::StorageFailurePoint::Rename}) {
        basalt::persistence::detail::ScopedStorageFailure failure(point);
        const auto rejected = opened.value()->step_if_revision(WorldRuntime::max_commands);
        ASSERT_FALSE(rejected);
        EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_commands);
        EXPECT_EQ(read(), before);
    }
    const auto step = opened.value()->step_if_revision(WorldRuntime::max_commands);
    ASSERT_TRUE(step);
    EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_commands + 1);
    EXPECT_EQ(opened.value()->status().command_capacity, 2 * WorldRuntime::max_commands);
    EXPECT_FALSE(opened.value()->step_if_revision(WorldRuntime::max_commands));
    opened.value().reset();
    auto restored = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->status().revision, WorldRuntime::max_commands + 1);
    EXPECT_TRUE(restored.value()->accepted_order(1, 1));
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, EntryLimitRollsOverAndPreservesReceipts) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-entry-rollover-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (std::uint64_t id = 1; id <= WorldRuntime::max_journal_entries / 2; ++id) {
        ASSERT_TRUE(runtime.submit(1, id, basalt::Side::Buy, 1, 1));
        ASSERT_TRUE(runtime.cancel(1, id));
    }
    ASSERT_EQ(runtime.status().journal_entry_count, WorldRuntime::max_journal_entries);
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto opened = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->step());
    EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_journal_entries + 1);
    EXPECT_EQ(opened.value()->status().journal_entry_count, 1U);
    const auto receipt = opened.value()->accepted_order(1, 1); ASSERT_TRUE(receipt);
    EXPECT_EQ(receipt->current_status, basalt::OrderStatus::Cancelled);
    opened.value().reset();
    auto recovered = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->status().revision, WorldRuntime::max_journal_entries + 1);
    EXPECT_TRUE(recovered.value()->submit(1, 1, basalt::Side::Buy, 1, 1));
    EXPECT_EQ(recovered.value()->status().revision, WorldRuntime::max_journal_entries + 1);
    EXPECT_TRUE(recovered.value()->integrity().exchange_ok);
    recovered.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, AbsoluteRevisionCeilingRejectsWithoutReplacingCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-revision-ceiling-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    auto image = runtime.capture_state_image(); image.revision = WorldRuntime::max_revision;
    auto ceiling = WorldRuntime::restore_state_image(image); ASSERT_TRUE(ceiling);
    ASSERT_TRUE(save_checkpoint(*ceiling.value(), path));
    auto opened = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(opened);
    const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
    const auto before = read();
    const auto step = opened.value()->step();
    ASSERT_FALSE(step); EXPECT_EQ(step.error().code, "JOURNAL_FULL");
    const auto order = opened.value()->submit(1, 1, basalt::Side::Buy, 50, 1);
    ASSERT_FALSE(order); EXPECT_EQ(order.error().code, "JOURNAL_FULL");
    EXPECT_EQ(read(), before);
    EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_revision);
    opened.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, UncertainRolloverBlocksCommandsUntilRecovery) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-uncertain-rollover-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    for (std::size_t i = 0; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(runtime.step());
    ASSERT_TRUE(save_checkpoint(runtime, path));
    auto opened = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(opened);
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
        const auto result = opened.value()->submit(1, 1, basalt::Side::Buy, 50, 1);
        ASSERT_FALSE(result); EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
    }
    EXPECT_TRUE(opened.value()->status().storage_uncertain);
    EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_commands + 1);
    EXPECT_EQ(opened.value()->snapshot().accounts.at(1).reserved_cash, 50);
    EXPECT_FALSE(opened.value()->step());
    opened.value().reset();
    auto restored = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(restored);
    EXPECT_FALSE(restored.value()->status().storage_uncertain);
    EXPECT_EQ(restored.value()->status().revision, WorldRuntime::max_commands + 1);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).reserved_cash, 50);
    ASSERT_TRUE(restored.value()->cancel(1, 1));
    EXPECT_TRUE(restored.value()->integrity().ledger_ok);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, FullJournalRollsOverAtomicallyForOrderCommands) {
    auto initial = World::create(valid_genesis()); ASSERT_TRUE(initial);
    WorldRuntime runtime(std::move(initial.value()));
    ASSERT_TRUE(runtime.submit(2, 1, basalt::Side::Sell, 50, 2));
    for (std::size_t i = 1; i < WorldRuntime::max_commands; ++i) ASSERT_TRUE(runtime.step());
    for (int operation = 0; operation < 3; ++operation) {
        const auto dir = std::filesystem::temp_directory_path() /
            ("basalt-order-rollover-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        ASSERT_TRUE(std::filesystem::create_directory(dir));
        const auto path = dir / "world.bcp";
        ASSERT_TRUE(save_checkpoint(runtime, path));
        auto opened = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(opened);
        const auto read = [&] { std::ifstream file(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(file), {}); };
        const auto before = read();
        const auto invalid_cancel = opened.value()->cancel(1, 1);
        ASSERT_FALSE(invalid_cancel); EXPECT_EQ(invalid_cancel.error().code, "ORDER_REJECTED");
        const auto invalid_order = opened.value()->submit(1, 77, basalt::Side::Buy, 1000, 2);
        ASSERT_FALSE(invalid_order); EXPECT_EQ(invalid_order.error().code, "ORDER_REJECTED");
        const auto invalid_protected = opened.value()->submit_protected(1, 1, 78, basalt::Side::Buy, 1000, 2);
        ASSERT_FALSE(invalid_protected); EXPECT_EQ(invalid_protected.error().code, "ORDER_REJECTED");
        EXPECT_EQ(read(), before);
        const auto perform = [&]() -> bool {
            if (operation == 0) return static_cast<bool>(opened.value()->submit(1, 2, basalt::Side::Buy, 50, 1));
            if (operation == 1) return static_cast<bool>(opened.value()->submit_protected(1, 1, 2, basalt::Side::Buy, 50, 1));
            return static_cast<bool>(opened.value()->cancel(2, 1));
        };
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::Rename);
            EXPECT_FALSE(perform());
        }
        EXPECT_EQ(opened.value()->status().revision, WorldRuntime::max_commands);
        EXPECT_EQ(read(), before);
        ASSERT_TRUE(perform());
        const auto committed = opened.value()->snapshot();
        EXPECT_EQ(committed.revision, WorldRuntime::max_commands + 1);
        EXPECT_EQ(committed.accounts.at(2).reserved_assets, operation == 2 ? 0U : 1U);
        EXPECT_EQ(committed.accounts.at(1).asset_quantity, operation == 2 ? 0U : 1U);
        opened.value().reset();
        auto restored = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(restored);
        const auto recovered = restored.value()->snapshot();
        for (const auto& [id, account] : committed.accounts) {
            EXPECT_EQ(recovered.accounts.at(id).cash, account.cash);
            EXPECT_EQ(recovered.accounts.at(id).asset_quantity, account.asset_quantity);
            EXPECT_EQ(recovered.accounts.at(id).reserved_cash, account.reserved_cash);
            EXPECT_EQ(recovered.accounts.at(id).reserved_assets, account.reserved_assets);
        }
        EXPECT_EQ(restored.value()->status().revision, committed.revision);
        EXPECT_TRUE(restored.value()->integrity().ledger_ok);
        EXPECT_TRUE(restored.value()->integrity().exchange_ok);
        restored.value().reset();
        EXPECT_TRUE(std::filesystem::remove(path));
        EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
        EXPECT_TRUE(std::filesystem::remove(dir));
    }
}

TEST(EconomyDurableWorld, RejectsLinkedCheckpointLockWithoutChangingItsTarget) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-lock-link-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    const auto lock_path = dir / "world.bcp.lock";
    const auto target = dir / "unrelated.txt";
    { std::ofstream file(target, std::ios::binary); file << "preserve this data"; ASSERT_TRUE(file.good()); }
    std::error_code ec;
    std::filesystem::create_hard_link(target, lock_path, ec);
    if (ec) {
        std::filesystem::remove(target);
        std::filesystem::remove(dir);
        GTEST_SKIP() << "Hard links unavailable: " << ec.message();
    }
    const auto opened = DurableWorld::open(path, valid_genesis());
    EXPECT_FALSE(opened);
    if (!opened) EXPECT_EQ(opened.error().code, "WORLD_LOCK_PATH");
    EXPECT_FALSE(std::filesystem::exists(path));
    std::ifstream input(target, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    EXPECT_EQ(content, "preserve this data");
    input.close();
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    ec.clear();
    std::filesystem::create_symlink(target, lock_path, ec);
    if (!ec) {
        const auto symlinked = DurableWorld::open(path, valid_genesis());
        EXPECT_FALSE(symlinked);
        EXPECT_FALSE(std::filesystem::exists(path));
        EXPECT_TRUE(std::filesystem::is_symlink(std::filesystem::symlink_status(lock_path)));
        EXPECT_TRUE(std::filesystem::remove(lock_path));
    }
    { auto normal = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(normal); }
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(target));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, SecondaryInstrumentTradesSurviveRestart) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-multi-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto config = valid_genesis();
    config.version = 2;
    config.additional_instruments = {{2, "COPPER", 2, 20, {{1, 5}, {2, 15}}}};
    {
        auto opened = DurableWorld::open(path, config);
        ASSERT_TRUE(opened);
        auto& world = *opened.value();
        ASSERT_TRUE(world.submit(2, 1, basalt::Side::Sell, 50, 1));
        ASSERT_TRUE(world.submit_instrument(2, 2, 2, basalt::Side::Sell, 40, 4));
        const auto first = world.submit_instrument(2, 1, 3, basalt::Side::Buy, 42, 2);
        ASSERT_TRUE(first);
        const auto retry = world.submit_instrument(2, 1, 3, basalt::Side::Buy, 42, 2);
        ASSERT_TRUE(retry);
        ASSERT_EQ(retry.value().trades.size(), 1U);
        EXPECT_EQ(retry.value().trades[0].trade, first.value().trades[0].trade);
        EXPECT_EQ(world.status().revision, 3U);
        EXPECT_FALSE(world.submit_instrument(2, 2, 3, basalt::Side::Buy, 42, 2));
        EXPECT_FALSE(world.submit_instrument(1, 1, 3, basalt::Side::Buy, 42, 2));
        const auto state = world.snapshot();
        EXPECT_EQ(state.accounts.at(1).additional_assets.at(2).quantity, 7U);
        EXPECT_EQ(state.accounts.at(2).additional_assets.at(2).reserved, 2U);
        ASSERT_EQ(state.additional_markets.at(2).trades.size(), 1U);
        EXPECT_TRUE(state.trades.empty());
    }
    {
        auto restored = DurableWorld::open(path, config);
        ASSERT_TRUE(restored);
        const auto state = restored.value()->snapshot();
        EXPECT_EQ(state.accounts.at(1).additional_assets.at(2).quantity, 7U);
        EXPECT_EQ(state.accounts.at(2).additional_assets.at(2).reserved, 2U);
        ASSERT_EQ(state.additional_markets.at(2).trades.size(), 1U);
        EXPECT_EQ(state.additional_markets.at(2).trades[0].trade.price, 40);
        ASSERT_TRUE(restored.value()->cancel(2, 2));
        EXPECT_EQ(restored.value()->snapshot().accounts.at(2).additional_assets.at(2).reserved, 0U);
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, ExplicitCreateAndRecoveryNeverChangeExistingCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-mode-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    const auto missing = DurableWorld::open_existing(path, valid_genesis().world_id);
    ASSERT_FALSE(missing); EXPECT_EQ(missing.error().code, "WORLD_NOT_FOUND");
    EXPECT_FALSE(std::filesystem::exists(path));
    {
        auto created = DurableWorld::create_new(path, valid_genesis());
        ASSERT_TRUE(created);
        ASSERT_TRUE(created.value()->submit(2, 1, basalt::Side::Sell, 50, 3));
        ASSERT_TRUE(created.value()->submit(1, 2, basalt::Side::Buy, 50, 2));
    }
    const auto duplicate = DurableWorld::create_new(path, valid_genesis());
    ASSERT_FALSE(duplicate); EXPECT_EQ(duplicate.error().code, "WORLD_EXISTS");
    const auto wrong = DurableWorld::open_existing(path, "another-world");
    ASSERT_FALSE(wrong); EXPECT_EQ(wrong.error().code, "WORLD_MISMATCH");
    {
        auto recovered = DurableWorld::open_existing(path, valid_genesis().world_id);
        ASSERT_TRUE(recovered);
        EXPECT_EQ(recovered.value()->snapshot().revision, 2U);
        EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).cash, 900);
        EXPECT_TRUE(recovered.value()->integrity().ledger_ok);
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, FailedCreateWarmupDoesNotPublishCheckpoint) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-warmup-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto genesis = valid_genesis();
    genesis.start_time_ns = std::numeric_limits<std::int64_t>::max();
    const auto result = DurableWorld::create_new(path, genesis, 1);
    ASSERT_FALSE(result);
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, PersistsAcceptedCommandsAndDoesNotPublishFailedWrite) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    auto competing = DurableWorld::open(path, valid_genesis());
    ASSERT_FALSE(competing);
    EXPECT_EQ(competing.error().code, "WORLD_LOCKED");
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 50, 5));
    ASSERT_TRUE(opened.value()->step());
    ASSERT_TRUE(opened.value()->submit(1, 2, basalt::Side::Buy, 50, 3));
    EXPECT_EQ(opened.value()->snapshot().revision, 3U);
    EXPECT_TRUE(opened.value()->integrity().ledger_ok);
    EXPECT_TRUE(opened.value()->integrity().exchange_ok);
    auto temp = path; temp += ".tmp";
    ASSERT_TRUE(std::filesystem::create_directory(temp));
    const auto retry = opened.value()->submit(1, 2, basalt::Side::Buy, 50, 3);
    ASSERT_TRUE(retry);
    EXPECT_EQ(retry.value().filled_quantity, 3U);
    EXPECT_FALSE(opened.value()->submit(1, 2, basalt::Side::Buy, 51, 3));
    const auto wrong_owner = opened.value()->cancel(1, 1);
    ASSERT_FALSE(wrong_owner);
    EXPECT_EQ(wrong_owner.error().code, "ORDER_REJECTED");
    EXPECT_EQ(wrong_owner.error().message, "Order not owned or not working");
    EXPECT_FALSE(opened.value()->cancel(2, 1));
    EXPECT_EQ(opened.value()->snapshot().revision, 3U);
    EXPECT_EQ(opened.value()->snapshot().accounts.at(2).reserved_assets, 2U);
    ASSERT_TRUE(std::filesystem::remove(temp));
    opened.value().reset();
    auto restored = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().revision, 3U);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 850);
    ASSERT_TRUE(restored.value()->cancel(2, 1));
    EXPECT_EQ(restored.value()->snapshot().accounts.at(2).reserved_assets, 0U);
    ASSERT_TRUE(restored.value()->compact_checkpoint());
    auto retry_block = path; retry_block += ".tmp";
    ASSERT_TRUE(std::filesystem::create_directory(retry_block));
    ASSERT_TRUE(restored.value()->cancel(2, 1));
    EXPECT_EQ(restored.value()->status().revision, 4U);
    EXPECT_FALSE(restored.value()->cancel(1, 1));
    ASSERT_TRUE(std::filesystem::remove(retry_block));
    restored.value().reset();
    auto reopened = DurableWorld::open(path, valid_genesis()); ASSERT_TRUE(reopened);
    ASSERT_TRUE(reopened.value()->cancel(2, 1));
    EXPECT_EQ(reopened.value()->status().revision, 4U);
    EXPECT_EQ(reopened.value()->snapshot().accounts.at(2).reserved_assets, 0U);
    reopened.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, CompactsAndRecoversWithAtomicFailureHandling) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-compact-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 50, 4));
    ASSERT_TRUE(opened.value()->submit(1, 2, basalt::Side::Buy, 50, 2));
    using basalt::persistence::detail::StorageFailurePoint;
    for (const auto point : {StorageFailurePoint::Write, StorageFailurePoint::Flush, StorageFailurePoint::Close, StorageFailurePoint::Rename}) {
        basalt::persistence::detail::ScopedStorageFailure failure(point);
        EXPECT_FALSE(opened.value()->compact_checkpoint());
        EXPECT_EQ(opened.value()->snapshot().revision, 2U);
        auto disk = load_checkpoint(path);
        ASSERT_TRUE(disk);
        EXPECT_FALSE(disk.value()->journal().base);
    }
    ASSERT_TRUE(opened.value()->compact_checkpoint());
    auto disk = load_checkpoint(path);
    ASSERT_TRUE(disk);
    EXPECT_TRUE(disk.value()->journal().base);
    EXPECT_TRUE(disk.value()->journal().commands.empty());
    ASSERT_TRUE(opened.value()->step());
    {
        basalt::persistence::detail::ScopedStorageFailure failure(StorageFailurePoint::Rename);
        EXPECT_FALSE(opened.value()->submit(1, 3, basalt::Side::Buy, 50, 2));
    }
    EXPECT_EQ(opened.value()->snapshot().revision, 3U);
    EXPECT_FALSE(opened.value()->accepted_order(1, 3));
    disk = load_checkpoint(path); ASSERT_TRUE(disk);
    EXPECT_EQ(disk.value()->snapshot().revision, 3U);
    ASSERT_TRUE(opened.value()->submit(1, 3, basalt::Side::Buy, 50, 2));
    {
        basalt::persistence::detail::ScopedStorageFailure failure(StorageFailurePoint::Rename);
        EXPECT_FALSE(opened.value()->compact_checkpoint());
    }
    EXPECT_EQ(opened.value()->snapshot().revision, 4U);
    ASSERT_TRUE(opened.value()->step());
    ASSERT_TRUE(opened.value()->compact_checkpoint());
    ASSERT_TRUE(opened.value()->step());
    opened.value().reset();
    auto recovered = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->snapshot().revision, 6U);
    EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).cash, 800);
    EXPECT_TRUE(recovered.value()->integrity().ledger_ok);
    EXPECT_TRUE(recovered.value()->integrity().exchange_ok);
    ASSERT_TRUE(recovered.value()->submit(1, 3, basalt::Side::Buy, 50, 2));
    EXPECT_EQ(recovered.value()->snapshot().revision, 6U);
    {
        basalt::persistence::detail::ScopedStorageFailure failure(StorageFailurePoint::DirectorySync);
        auto result = recovered.value()->compact_checkpoint();
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
    }
    EXPECT_TRUE(recovered.value()->status().storage_uncertain);
    EXPECT_FALSE(recovered.value()->step());
    recovered.value().reset();
    auto reopened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(reopened);
    EXPECT_EQ(reopened.value()->snapshot().revision, 6U);
    EXPECT_FALSE(reopened.value()->status().storage_uncertain);
    reopened.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, PacedCompactionRequiresPauseAndPersists) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-paced-compact-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    {
        PacedWorld paced(std::move(opened.value()));
        EXPECT_TRUE(paced.checkpoint_compaction_supported());
        ASSERT_TRUE(paced.submit(2, 1, basalt::Side::Sell, 50, 2));
        ASSERT_TRUE(paced.play(1));
        auto running = paced.compact_checkpoint();
        ASSERT_FALSE(running);
        EXPECT_EQ(running.error().code, "WORLD_RUNNING");
        ASSERT_TRUE(paced.pause());
        ASSERT_TRUE(paced.compact_checkpoint());
        auto disk = load_checkpoint(path);
        ASSERT_TRUE(disk);
        EXPECT_TRUE(disk.value()->journal().base);
        EXPECT_EQ(disk.value()->snapshot().revision, paced.snapshot().revision);
    }
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir / "world.bcp.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, RejectsDirectoryAsCheckpointWithoutReplacingIt) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-invalid-checkpoint-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    ASSERT_TRUE(std::filesystem::create_directory(path));
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_FALSE(opened);
    EXPECT_EQ(opened.error().code, "STORAGE_PATH");
    EXPECT_TRUE(std::filesystem::is_directory(path));
    auto lock = path; lock += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock));
    EXPECT_TRUE(std::filesystem::remove(path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, ProtectedOrderPublishesOnlyAfterCheckpointAndSurvivesRecovery) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-protected-durable-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 40, 2));
    const auto before = opened.value()->snapshot();
    auto temp = path; temp += ".tmp";
    ASSERT_TRUE(std::filesystem::create_directory(temp));
    EXPECT_FALSE(opened.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 50, 4));
    EXPECT_EQ(opened.value()->snapshot().revision, before.revision);
    EXPECT_EQ(opened.value()->snapshot().accounts.at(1).cash, 1000);
    EXPECT_FALSE(opened.value()->accepted_order(1, 2));
    ASSERT_TRUE(std::filesystem::remove(temp));
    const auto accepted = opened.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 50, 4);
    ASSERT_TRUE(accepted); EXPECT_EQ(accepted.value().filled_quantity, 2U);
    EXPECT_EQ(accepted.value().status, basalt::OrderStatus::Cancelled);
    opened.value().reset();
    auto restored = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).cash, 920);
    EXPECT_EQ(restored.value()->snapshot().accounts.at(1).reserved_cash, 0);
    const auto receipt = restored.value()->accepted_order(1, 2);
    ASSERT_TRUE(receipt); EXPECT_EQ(receipt->command.kind, WorldCommandKind::SubmitProtected);
    EXPECT_EQ(receipt->cumulative_filled, 2U);
    const auto replayed_order = restored.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 50, 4);
    ASSERT_TRUE(replayed_order);
    EXPECT_EQ(replayed_order.value().status, basalt::OrderStatus::Cancelled);
    EXPECT_EQ(replayed_order.value().filled_quantity, 2U);
    EXPECT_EQ(restored.value()->status().revision, 2U);
    EXPECT_FALSE(restored.value()->submit(1, 2, basalt::Side::Buy, 50, 4));
    EXPECT_TRUE(restored.value()->integrity().ledger_ok);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, FailedCheckpointDoesNotPublishFeesOrSettlement) {
    auto config = valid_genesis();
    config.version = 6; config.buyer_fee_bps = 100; config.fee_recipient_participant_id = 3;
    config.allocations.push_back({3, 0, 0});
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-fee-durable-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, config);
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 40, 2));
    auto temporary = path; temporary += ".tmp";
    ASSERT_TRUE(std::filesystem::create_directory(temporary));
    EXPECT_FALSE(opened.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 50, 3));
    auto state = opened.value()->snapshot();
    EXPECT_EQ(state.revision, 1U);
    EXPECT_EQ(state.accounts.at(1).cash, 1000);
    EXPECT_EQ(state.accounts.at(2).reserved_assets, 2U);
    EXPECT_EQ(state.accounts.at(3).cash, 0);
    EXPECT_TRUE(state.trades.empty());
    ASSERT_TRUE(std::filesystem::remove(temporary));
    ASSERT_TRUE(opened.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 50, 3));
    opened.value().reset();
    auto restored = DurableWorld::open(path, config);
    ASSERT_TRUE(restored);
    state = restored.value()->snapshot();
    EXPECT_EQ(state.accounts.at(1).cash, 919);
    EXPECT_EQ(state.accounts.at(2).cash, 80);
    EXPECT_EQ(state.accounts.at(3).cash, 1);
    EXPECT_EQ(state.trades.at(0).buyer_fee_minor, 1);
    EXPECT_TRUE(restored.value()->integrity().ledger_ok);
    restored.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, StorageFailuresNeverPublishStagedSettlement) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-failpoints-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 40, 2));
    using basalt::persistence::detail::StorageFailurePoint;
    for (const auto point : {StorageFailurePoint::Write, StorageFailurePoint::Flush,
                             StorageFailurePoint::Close, StorageFailurePoint::Rename}) {
        {
            basalt::persistence::detail::ScopedStorageFailure failure(point);
            EXPECT_FALSE(opened.value()->submit(1, 2, basalt::Side::Buy, 40, 2));
        }
        const auto live = opened.value()->snapshot();
        EXPECT_EQ(live.revision, 1U);
        EXPECT_EQ(live.accounts.at(1).cash, 1000);
        EXPECT_EQ(live.accounts.at(2).reserved_assets, 2U);
        EXPECT_TRUE(live.trades.empty());
        EXPECT_FALSE(opened.value()->accepted_order(1, 2));
        auto disk = load_checkpoint(path);
        ASSERT_TRUE(disk);
        EXPECT_EQ(disk.value()->snapshot().revision, 1U);
        EXPECT_TRUE(disk.value()->snapshot().trades.empty());
    }
    ASSERT_TRUE(opened.value()->submit(1, 2, basalt::Side::Buy, 40, 2));
    opened.value().reset();
    auto recovered = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value()->snapshot().revision, 2U);
    EXPECT_EQ(recovered.value()->snapshot().accounts.at(1).cash, 920);
    EXPECT_TRUE(recovered.value()->integrity().exchange_ok);
    recovered.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, UncertainReplacementPublishesVisibleStateAndBlocksCommandsUntilReopen) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-durable-uncertain-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto path = dir / "world.bcp";
    auto opened = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 40, 2));
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
        const auto result = opened.value()->submit(1, 2, basalt::Side::Buy, 40, 2);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
    }
    const auto live = opened.value()->snapshot();
    EXPECT_TRUE(live.storage_uncertain);
    EXPECT_TRUE(opened.value()->status().storage_uncertain);
    EXPECT_EQ(live.revision, 2U);
    EXPECT_EQ(live.accounts.at(1).cash, 920);
    ASSERT_TRUE(opened.value()->accepted_order(1, 2));
    const auto retry = opened.value()->submit(1, 2, basalt::Side::Buy, 40, 2);
    const auto protected_order = opened.value()->submit_protected(0, 1, 3, basalt::Side::Buy, 40, 1);
    const auto cancel = opened.value()->cancel(2, 1);
    const auto step = opened.value()->step();
    ASSERT_FALSE(retry); ASSERT_FALSE(protected_order); ASSERT_FALSE(cancel); ASSERT_FALSE(step);
    EXPECT_EQ(retry.error().code, "STORAGE_COMMIT_UNCERTAIN");
    EXPECT_EQ(protected_order.error().code, "STORAGE_COMMIT_UNCERTAIN");
    EXPECT_EQ(cancel.error().code, "STORAGE_COMMIT_UNCERTAIN");
    EXPECT_EQ(step.error().code, "STORAGE_COMMIT_UNCERTAIN");
    EXPECT_EQ(opened.value()->snapshot().revision, 2U);
    opened.value().reset();
    {
        basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
        const auto not_ready = DurableWorld::open(path, valid_genesis());
        ASSERT_FALSE(not_ready);
        EXPECT_EQ(not_ready.error().code, "STORAGE_DIRECTORY_SYNC");
    }
    auto recovered = DurableWorld::open(path, valid_genesis());
    ASSERT_TRUE(recovered);
    EXPECT_FALSE(recovered.value()->status().storage_uncertain);
    EXPECT_EQ(recovered.value()->snapshot().revision, 2U);
    EXPECT_TRUE(recovered.value()->submit(1, 2, basalt::Side::Buy, 40, 2));
    EXPECT_TRUE(recovered.value()->integrity().exchange_ok);
    recovered.value().reset();
    EXPECT_TRUE(std::filesystem::remove(path));
    auto lock_path = path; lock_path += ".lock";
    EXPECT_TRUE(std::filesystem::remove(lock_path));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyDurableWorld, UncertainReplacementIsHandledForEveryCommandKind) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-uncertain-commands-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    for (int operation = 0; operation < 3; ++operation) {
        const auto path = dir / ("world-" + std::to_string(operation) + ".bcp");
        auto opened = DurableWorld::open(path, valid_genesis());
        ASSERT_TRUE(opened);
        if (operation != 2) ASSERT_TRUE(opened.value()->submit(2, 1, basalt::Side::Sell, 40, 2));
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::DirectorySync);
            if (operation == 0) {
                const auto result = opened.value()->submit_protected(0, 1, 2, basalt::Side::Buy, 40, 2);
                ASSERT_FALSE(result); EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
            } else {
                const auto result = operation == 1 ? opened.value()->cancel(2, 1) : opened.value()->step();
                ASSERT_FALSE(result); EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
            }
        }
        const auto expected_revision = operation == 2 ? 1U : 2U;
        const auto live = opened.value()->snapshot();
        EXPECT_TRUE(live.storage_uncertain);
        EXPECT_EQ(live.revision, expected_revision);
        if (operation == 0) EXPECT_EQ(live.accounts.at(1).cash, 920);
        if (operation == 1) EXPECT_EQ(live.accounts.at(2).reserved_assets, 0U);
        if (operation == 2) EXPECT_EQ(live.virtual_time_ns, valid_genesis().start_time_ns + 1'000'000'000LL);
        opened.value().reset();
        auto recovered = DurableWorld::open(path, valid_genesis());
        ASSERT_TRUE(recovered);
        EXPECT_EQ(recovered.value()->snapshot().revision, expected_revision);
        EXPECT_TRUE(recovered.value()->integrity().exchange_ok);
        recovered.value().reset();
        EXPECT_TRUE(std::filesystem::remove(path));
        auto lock_path = path; lock_path += ".lock";
        EXPECT_TRUE(std::filesystem::remove(lock_path));
    }
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(EconomyPrivateStorage, CreatesAndReopensDedicatedPrivateChild) {
    const auto parent = std::filesystem::temp_directory_path() /
        ("basalt-private-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(parent));
    const auto created = private_world_directory(parent);
    ASSERT_TRUE(created) << created.error().message;
    EXPECT_EQ(created.value(), parent / "BasaltGenesis");
    EXPECT_TRUE(private_world_directory(parent));
    EXPECT_FALSE(private_world_directory(std::filesystem::path("relative")));
    EXPECT_TRUE(std::filesystem::remove(created.value()));
    EXPECT_TRUE(std::filesystem::remove(parent));
}

TEST(EconomyPrivateStorage, RefusesExistingNonDirectoryWithoutChangingIt) {
    const auto parent = std::filesystem::temp_directory_path() /
        ("basalt-private-invalid-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(parent));
    const auto child = parent / "BasaltGenesis";
    { std::ofstream file(child); file << "keep"; }
    EXPECT_FALSE(private_world_directory(parent));
    std::ifstream file(child); std::string content; file >> content;
    EXPECT_EQ(content, "keep");
    file.close();
    EXPECT_TRUE(std::filesystem::remove(child));
    EXPECT_TRUE(std::filesystem::remove(parent));
}

#ifdef _WIN32
TEST(EconomyPrivateStorage, RefusesExistingBroadAclWithoutModifyingIt) {
    const auto parent = std::filesystem::temp_directory_path() /
        ("basalt-private-acl-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(parent));
    const auto child = parent / "BasaltGenesis";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    ASSERT_TRUE(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;WD)", SDDL_REVISION_1, &descriptor, nullptr));
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    const auto created = CreateDirectoryW(child.c_str(), &attributes);
    LocalFree(descriptor);
    ASSERT_TRUE(created);
    EXPECT_FALSE(private_world_directory(parent));
    EXPECT_TRUE(std::filesystem::is_directory(child));
    EXPECT_TRUE(std::filesystem::remove(child));
    EXPECT_TRUE(std::filesystem::remove(parent));
}
#endif
