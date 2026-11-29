#include "basalt/economy/world.hpp"
#include <limits>
#include <utility>

namespace basalt::economy {

common::Result<World> World::create(GenesisConfig config) {
    const auto fail = [](const char* message) {
        return common::Result<World>::failure({"INVALID_GENESIS", message});
    };
    if (config.version != 1 || config.world_id.empty() || config.start_time_ns < 0 ||
        config.currency.empty() || config.currency_decimals > 9 || config.issued_cash < 0 ||
        config.instrument_id == 0 || config.asset_symbol.empty() || config.tick_size <= 0 ||
        config.allocations.empty()) return fail("Invalid genesis metadata");
    World world;
    std::int64_t cash = 0;
    std::uint64_t assets = 0;
    for (const auto& allocation : config.allocations) {
        if (allocation.participant_id == 0 || allocation.cash < 0 ||
            !world.accounts_.emplace(allocation.participant_id, allocation).second)
            return fail("Invalid or duplicate participant allocation");
        const auto sum = common::checked_add(cash, allocation.cash);
        if (!sum || allocation.asset_quantity > std::numeric_limits<std::uint64_t>::max() - assets)
            return fail("Allocation overflow");
        cash = sum.value();
        assets += allocation.asset_quantity;
    }
    if (cash != config.issued_cash || assets != config.issued_assets)
        return fail("Allocations must equal issued supply");
    world.genesis_ = std::move(config);
    return common::Result<World>::success(std::move(world));
}

} // namespace basalt::economy
