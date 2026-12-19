// Explicit long-running regression for experiments/axiom/capacity.json.
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/persistence/history.hpp"
#include <iostream>
#include <stdexcept>

using namespace basalt::economy;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

std::string image(WorldRuntime& runtime) {
    const auto integrity = runtime.integrity();
    require(integrity.exchange_ok && integrity.ledger_ok, "ledger or exchange invariant failure");
    auto bytes = serialize_runtime_state_json(runtime.capture_state_image());
    require(static_cast<bool>(bytes), "encoding failed");
    return std::move(bytes.value());
}

void reject(WorldRuntime& runtime, const std::string& before) {
    const auto result = runtime.step();
    require(!result && result.error().code == "ORDER_CAPACITY", "unexpected transition");
    require(before == image(runtime), "rejection changed the complete runtime image");
}
}

int main() try {
    auto config = operating_genesis("equilibrium", 96).value();
    config.seed = 42;
    auto world = World::create(config);
    require(static_cast<bool>(world), "invalid preset");
    WorldRuntime runtime(std::move(world.value()));
    for (int i = 0; i < 20107; ++i)
        require(static_cast<bool>(runtime.step()), "premature failure");
    const auto before = image(runtime);
    const auto snapshot = runtime.snapshot();
    std::cout << "revision=" << snapshot.revision << " ns=" << snapshot.virtual_time_ns
              << " receipts=" << snapshot.accepted_order_count
              << " working=" << snapshot.working_orders.size()
              << " journal_entries=" << snapshot.journal_entry_count
              << " periods=" << snapshot.operations.periods
              << " bytes=" << before.size()
              << " sha256=" << basalt::persistence::HistoryStore::sha256(before) << std::endl;
    reject(runtime, before);
    const auto after = runtime.snapshot();
    require(after.journal_entry_count == snapshot.journal_entry_count, "journal changed");
    auto decoded = parse_runtime_state_json(before);
    require(static_cast<bool>(decoded), "cannot parse pre-failure image");
    auto restored = WorldRuntime::restore_state_image(decoded.value());
    require(restored && image(*restored.value()) == before, "restore changed image");
    reject(*restored.value(), before);
    std::cout << "ORDER_CAPACITY at 20108, image stable before and after restore\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
