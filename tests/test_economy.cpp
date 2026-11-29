#include "basalt/economy/world.hpp"
#include <gtest/gtest.h>
#include <limits>

using namespace basalt::economy;

static GenesisConfig valid_genesis() {
    return {1, "world-1", 42, 100, "BSC", 2, 1000, 1, "ORE", 1, 10,
            {{1, 1000, 0}, {2, 0, 10}}};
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
    config.version = 2;
    EXPECT_FALSE(World::create(config));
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
