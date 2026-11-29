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
