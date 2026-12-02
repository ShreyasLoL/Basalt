#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/runtime.hpp"
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string_view>

namespace {
using Clock = std::chrono::steady_clock;

bool parse_count(const char* text, std::uint64_t maximum, std::uint64_t& value) {
    const std::string_view input(text);
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
    return error == std::errc{} && end == input.data() + input.size() && value > 0 && value <= maximum;
}

std::int64_t elapsed_ns(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

struct TemporaryCheckpoint {
    std::filesystem::path directory;
    ~TemporaryCheckpoint() {
        if (directory.empty()) return;
        std::error_code error;
        std::filesystem::remove(directory / "world.bcp.tmp", error);
        std::filesystem::remove(directory / "world.bcp", error);
        std::filesystem::remove(directory / "world.bcp.lock", error);
        std::filesystem::remove(directory, error);
    }
};
}

int main(int argc, char** argv) {
    std::uint64_t steps = 200, pairs = 1000, snapshots = 100, durable_steps = 0;
    if (argc > 5 || (argc > 1 && !parse_count(argv[1], 10000, steps)) ||
        (argc > 2 && !parse_count(argv[2], 20000, pairs)) ||
        (argc > 3 && !parse_count(argv[3], 10000, snapshots)) ||
        (argc > 4 && !parse_count(argv[4], 200, durable_steps))) {
        std::cerr << "Usage: basalt_world_bench [steps:1..10000] [settled_pairs:1..20000] [snapshots:1..10000] [durable_steps:1..200]\n";
        return 2;
    }
    auto population = basalt::economy::World::create(basalt::economy::default_genesis());
    if (!population) { std::cerr << "Default world creation failed\n"; return 1; }
    basalt::economy::WorldRuntime world(std::move(population.value()));
    constexpr std::uint64_t warmup = 20;
    for (std::uint64_t i = 0; i < warmup; ++i)
        if (!world.step()) { std::cerr << "Warm-up failed\n"; return 1; }
    auto start = Clock::now();
    for (std::uint64_t i = 0; i < steps; ++i)
        if (!world.step()) { std::cerr << "World step failed at " << i << '\n'; return 1; }
    const auto steps_ns = elapsed_ns(start);
    start = Clock::now();
    std::uint64_t snapshot_revision_sum = 0;
    for (std::uint64_t i = 0; i < snapshots; ++i) snapshot_revision_sum += world.snapshot().revision;
    const auto snapshot_ns = elapsed_ns(start);

    basalt::economy::GenesisConfig genesis{1, "bench", 42, 100, "BSC", 2, 1000000, 1, "ORE", 1, 1000,
        {{1, 500000, 500}, {2, 500000, 500}}};
    auto small = basalt::economy::World::create(genesis);
    if (!small) { std::cerr << "Settlement world creation failed\n"; return 1; }
    basalt::economy::WorldRuntime exchange(std::move(small.value()));
    start = Clock::now();
    for (std::uint64_t i = 0; i < pairs; ++i) {
        const std::uint64_t seller = i % 2 == 0 ? 2 : 1, buyer = i % 2 == 0 ? 1 : 2;
        if (!exchange.submit(seller, i * 2 + 1, basalt::Side::Sell, 50, 1)) {
            std::cerr << "Sell submission failed at " << i << '\n'; return 1;
        }
        const auto buy = exchange.submit(buyer, i * 2 + 2, basalt::Side::Buy, 50, 1);
        if (!buy || buy.value().trades.size() != 1) {
            std::cerr << "Settlement failed at " << i << '\n'; return 1;
        }
    }
    const auto settlement_ns = elapsed_ns(start);
    const auto status = world.status();
    const auto integrity = exchange.integrity();
    if (!integrity.ledger_ok || !integrity.exchange_ok) { std::cerr << "Settlement integrity failed\n"; return 1; }
    const auto world_integrity = world.integrity();
    if (!world_integrity.ledger_ok || !world_integrity.exchange_ok) { std::cerr << "Population integrity failed\n"; return 1; }
    const auto final_snapshot = world.snapshot();
    std::size_t retained_executions = final_snapshot.trades.size();
    for (const auto& [id, market] : final_snapshot.additional_markets) {
        static_cast<void>(id);
        retained_executions += market.trades.size();
    }
    std::cout << "Sandbox local benchmark (steady-clock wall time, single thread, volatile worlds)\n"
              << "Default world: " << status.participant_count << " participants, " << status.instrument_count
              << " instruments; " << warmup << " unmeasured warm-up steps\n"
              << "Scheduled steps: " << steps << ", elapsed ns: " << steps_ns << '\n'
              << "After steps: " << final_snapshot.working_orders.size() << " working orders, " << retained_executions << " retained executions\n"
              << "World snapshots: " << snapshots << ", elapsed ns: " << snapshot_ns << ", revision sum: " << snapshot_revision_sum << '\n'
              << "Settled order pairs: " << pairs << ", submissions: " << pairs * 2 << ", elapsed ns: " << settlement_ns << '\n'
              << "Settlement includes reservations, matching, bilateral settlement, invariant checks and journal updates.\n"
              << "Above measurements exclude persistence, HTTP, serialization and browser time. Results are not exchange latency claims.\n";
    if (durable_steps != 0) {
        TemporaryCheckpoint temporary;
        std::error_code error;
        const auto root = std::filesystem::temp_directory_path(error);
        if (error) { std::cerr << "Temporary directory unavailable\n"; return 1; }
        const auto nonce = static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = root / ("basalt-world-bench-" + std::to_string(nonce) + "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate, error)) { temporary.directory = candidate; break; }
            if (error && error != std::errc::file_exists) break;
            error.clear();
        }
        if (temporary.directory.empty()) { std::cerr << "Could not create isolated benchmark directory\n"; return 1; }
        const auto path = temporary.directory / "world.bcp";
        auto opened = basalt::economy::DurableWorld::open(path, basalt::economy::default_genesis(), 20);
        if (!opened) { std::cerr << "Durable world creation failed\n"; return 1; }
        auto durable = std::move(opened.value());
        start = Clock::now();
        for (std::uint64_t i = 0; i < durable_steps; ++i)
            if (!durable->step()) { std::cerr << "Durable step failed at " << i << '\n'; return 1; }
        const auto durable_ns = elapsed_ns(start);
        const auto revision = durable->status().revision;
        durable.reset();
        start = Clock::now();
        auto recovered = basalt::economy::DurableWorld::open(path, basalt::economy::default_genesis());
        const auto recovery_ns = elapsed_ns(start);
        if (!recovered || recovered.value()->status().revision != revision ||
            !recovered.value()->integrity().ledger_ok || !recovered.value()->integrity().exchange_ok) {
            std::cerr << "Durable recovery or integrity failed\n"; return 1;
        }
        std::cout << "Durable scheduled steps: " << durable_steps << ", elapsed ns: " << durable_ns
                  << "; checkpoint reopening and replay ns: " << recovery_ns << "; recovered revision: " << revision << '\n';
    }
}
