#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/runtime.hpp"
#include "equilibrium.hpp"
#include "basalt/core/multi_instrument_engine.hpp"
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr std::uint64_t warmup = 20;

bool parse_count(const char* text, std::uint64_t maximum, std::uint64_t& value) {
    const std::string_view input(text);
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
    return error == std::errc{} && end == input.data() + input.size() && value > 0 && value <= maximum;
}

std::int64_t elapsed_ns(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

int benchmark_scheduler(std::uint64_t steps) {
    using basalt::economy::World;
    using basalt::economy::WorldRuntime;

    auto genesis = basalt::economy::default_genesis();
    genesis.issued_cash = 0;
    genesis.issued_assets = 0;
    for (auto& allocation : genesis.allocations) {
        allocation.cash = 0;
        allocation.asset_quantity = 0;
    }
    for (auto& instrument : genesis.additional_instruments) {
        instrument.issued_assets = 0;
        for (auto& allocation : instrument.allocations) allocation.quantity = 0;
    }

    auto scheduled_world = World::create(genesis);
    genesis.autonomous_demo = false;
    auto baseline_world = World::create(std::move(genesis));
    if (!scheduled_world || !baseline_world) {
        std::cerr << "Scheduler benchmark world creation failed\n";
        return 1;
    }
    WorldRuntime scheduled(std::move(scheduled_world.value()));
    WorldRuntime baseline(std::move(baseline_world.value()));

    const auto measure = [steps](WorldRuntime& world) -> std::optional<std::int64_t> {
        for (std::uint64_t i = 0; i < warmup; ++i)
            if (!world.step()) return std::nullopt;
        const auto start = Clock::now();
        for (std::uint64_t i = 0; i < steps; ++i)
            if (!world.step()) return std::nullopt;
        const auto elapsed = elapsed_ns(start);
        const auto status = world.status();
        const auto integrity = world.integrity();
        if (status.revision != warmup + steps || status.accepted_order_count != 0 ||
            !integrity.ledger_ok || !integrity.exchange_ok) return std::nullopt;
        return elapsed;
    };
    const auto scheduled_ns = measure(scheduled);
    const auto baseline_ns = measure(baseline);
    if (!scheduled_ns || !baseline_ns) {
        std::cerr << "Scheduler benchmark failed to advance intact worlds without orders\n";
        return 1;
    }

    const auto status = scheduled.status();
    std::cout << "Sandbox scheduler benchmark (steady-clock wall time, single thread, volatile worlds)\n"
              << "Unfunded worlds: " << status.participant_count << " participants, " << status.instrument_count
              << " instruments; " << warmup << " unmeasured warm-up steps per world\n"
              << "Steps per workload: " << steps << '\n'
              << "Scheduling enabled: " << *scheduled_ns << " ns\n"
              << "Scheduling disabled: " << *baseline_ns << " ns\n"
              << "Both worlds advanced with zero accepted orders. Scheduling includes observation, staging and decisions.\n";
    return 0;
}

std::optional<std::int64_t> benchmark_matching(std::uint64_t pairs) {
    std::vector<basalt::AdvancedOrderRequest> commands;
    commands.reserve(static_cast<std::size_t>((warmup + pairs) * 2));
    constexpr auto limit = basalt::AdvancedOrderType::Limit;
    for (std::uint64_t i = 0; i < warmup + pairs; ++i) {
        const std::string seller = i % 2 == 0 ? "2" : "1";
        const std::string buyer = i % 2 == 0 ? "1" : "2";
        commands.push_back({i * 2 + 1, 1, basalt::Side::Sell, limit, 50, 0, 1, seller, seller});
        commands.push_back({i * 2 + 2, 1, basalt::Side::Buy, limit, 50, 0, 1, buyer, buyer});
    }

    basalt::MultiInstrumentEngine engine;
    const auto match = [&](std::uint64_t pair) {
        const auto index = static_cast<std::size_t>(pair * 2);
        const auto& sell = commands[index];
        const auto& buy = commands[index + 1];
        const auto resting = engine.submit_order(sell);
        if (resting.status != basalt::OrderStatus::New || resting.remaining_quantity != 1) return false;
        const auto filled = engine.submit_order(buy);
        if (filled.trades.size() != 1 || filled.status != basalt::OrderStatus::Filled) return false;
        const auto& trade = filled.trades.front().trade;
        return trade.buy_order_id == buy.id && trade.sell_order_id == sell.id && trade.price == 50 && trade.quantity == 1;
    };
    for (std::uint64_t i = 0; i < warmup; ++i)
        if (!match(i)) return std::nullopt;
    const auto start = Clock::now();
    for (std::uint64_t i = warmup; i < warmup + pairs; ++i)
        if (!match(i)) return std::nullopt;
    const auto elapsed = elapsed_ns(start);
    if (engine.active_order_count() != 0 || !engine.verify_invariants()) return std::nullopt;
    return elapsed;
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
    if (argc > 1 && std::string_view(argv[1]) == "--economy") {
        std::uint64_t seed{}, count{}, steps{};
        if (argc != 6 || (std::string_view(argv[3]) != "0" && !parse_count(argv[3], UINT64_MAX, seed)) ||
            !parse_count(argv[4], 2000, count) || count < 12 || !parse_count(argv[5], 100000, steps)) {
            std::cerr << "Usage: basalt_world_bench --economy equilibrium|steady SEED TRADERS STEPS\n";
            return 2;
        }
        return basalt::economy::experiment::run(argv[2], seed, static_cast<std::uint32_t>(count), steps);
    }
    if (argc > 1 && std::string_view(argv[1]) == "--scheduler") {
        std::uint64_t steps = 2000;
        if (argc > 3 || (argc == 3 && !parse_count(argv[2], 10000, steps))) {
            std::cerr << "Usage: basalt_world_bench --scheduler [steps:1..10000]\n";
            return 2;
        }
        return benchmark_scheduler(steps);
    }
    std::uint64_t steps = 200, pairs = 1000, snapshots = 100, durable_steps = 0, dense_orders = 0;
    if (argc > 6 || (argc > 1 && !parse_count(argv[1], 10000, steps)) ||
        (argc > 2 && !parse_count(argv[2], 20000, pairs)) ||
        (argc > 3 && !parse_count(argv[3], 10000, snapshots)) ||
        (argc > 4 && !parse_count(argv[4], 200, durable_steps)) ||
        (argc > 5 && !parse_count(argv[5], 2000, dense_orders))) {
        std::cerr << "Usage: basalt_world_bench [steps:1..10000] [settled_pairs:1..20000] [snapshots:1..10000] [durable_steps:1..200] [dense_orders:1..2000]\n"
                  << "       basalt_world_bench --scheduler [steps:1..10000]\n";
        return 2;
    }
    auto population = basalt::economy::World::create(basalt::economy::default_genesis());
    if (!population) { std::cerr << "Default world creation failed\n"; return 1; }
    basalt::economy::WorldRuntime world(std::move(population.value()));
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

    const auto matching_ns = benchmark_matching(pairs);
    if (!matching_ns) { std::cerr << "Matching-only workload failed\n"; return 1; }

    basalt::economy::GenesisConfig genesis{1, "bench", 42, 100, "BSC", 2, 1000000, 1, "ORE", 1, 1000,
        {{1, 500000, 500}, {2, 500000, 500}}};
    auto small = basalt::economy::World::create(genesis);
    if (!small) { std::cerr << "Settlement world creation failed\n"; return 1; }
    basalt::economy::WorldRuntime exchange(std::move(small.value()));
    // A pair uses two distinct journal entries. Renew the window only between
    // complete pairs, retaining all balances, receipts and cumulative revisions.
    constexpr auto pairs_per_window = basalt::economy::WorldRuntime::max_journal_entries / 2;
    static_assert(pairs_per_window > 0);
    std::uint64_t compactions = 0;
    start = Clock::now();
    for (std::uint64_t i = 0; i < pairs; ++i) {
        if (i != 0 && i % pairs_per_window == 0) {
            if (!exchange.compact_checkpoint()) {
                std::cerr << "Settlement compaction failed before pair " << i + 1 << '\n';
                return 1;
            }
            ++compactions;
        }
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
    if (exchange.status().revision != 2 * pairs) {
        std::cerr << "Settlement revision count mismatch\n";
        return 1;
    }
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
              << "Full world steps: " << steps << ", elapsed ns: " << steps_ns << '\n'
              << "After steps: " << final_snapshot.working_orders.size() << " working orders, " << retained_executions << " retained executions\n"
              << "World snapshots: " << snapshots << ", elapsed ns: " << snapshot_ns << ", revision sum: " << snapshot_revision_sum << '\n'
              << "Advanced-engine matched pairs: " << pairs << ", elapsed ns: " << *matching_ns << '\n'
              << "Engine-only workload excludes ownership and journals and uses " << warmup << " unmeasured warm-up pairs.\n"
              << "Settled order pairs: " << pairs << ", submissions: " << pairs * 2 << ", elapsed ns: " << settlement_ns << '\n'
              << "Settlement includes reservations, matching, bilateral settlement, invariant checks and journal updates.\n"
              << "Journal compactions included in settlement time: " << compactions << '\n'
              << "Above measurements exclude persistence, HTTP, serialization and browser time. Results are not exchange latency claims.\n";
    if (dense_orders != 0) {
        auto dense_world = basalt::economy::World::create(basalt::economy::default_genesis());
        if (!dense_world) { std::cerr << "Dense world creation failed\n"; return 1; }
        basalt::economy::ExchangeWorld dense(std::move(dense_world.value()));
        for (std::uint64_t i = 0; i < dense_orders; ++i) {
            const auto participant = i % 99 == 0 ? 1 : i % 99 + 2; // Account 2 has no initial cash.
            if (!dense.submit(participant, i + 1, basalt::Side::Buy, 1, 1)) {
                std::cerr << "Dense order creation failed at " << i << '\n'; return 1;
            }
        }
        using Groups = std::map<std::uint64_t, std::vector<basalt::OrderId>>;
        const auto group_snapshot = [&] {
            Groups groups;
            for (const auto& order : dense.working_orders()) groups[order.participant].push_back(order.id);
            return groups;
        };
        const auto grouped = dense.working_order_ids_by_participant();
        if (grouped != group_snapshot()) {
            std::cerr << "Direct groups differ from the working order snapshot\n"; return 1;
        }
        for (std::uint64_t id = 1; id <= 100; ++id) {
            const auto found = grouped.find(id);
            const auto reference = dense.working_order_ids(id);
            if ((found == grouped.end() && !reference.empty()) ||
                (found != grouped.end() && found->second != reference)) {
                std::cerr << "Dense lookup results differ\n"; return 1;
            }
        }
        constexpr std::uint64_t repetitions = 100;
        std::uint64_t scan_count = 0, snapshot_count = 0, group_count = 0;
        start = Clock::now();
        for (std::uint64_t repeat = 0; repeat < repetitions; ++repeat)
            for (std::uint64_t id = 1; id <= 100; ++id) scan_count += dense.working_order_ids(id).size();
        const auto scans_ns = elapsed_ns(start);
        start = Clock::now();
        for (std::uint64_t repeat = 0; repeat < repetitions; ++repeat) {
            const auto groups = group_snapshot();
            for (const auto& [id, orders] : groups) { static_cast<void>(id); snapshot_count += orders.size(); }
        }
        const auto snapshot_groups_ns = elapsed_ns(start);
        start = Clock::now();
        for (std::uint64_t repeat = 0; repeat < repetitions; ++repeat) {
            const auto groups = dense.working_order_ids_by_participant();
            for (const auto& [id, orders] : groups) { static_cast<void>(id); group_count += orders.size(); }
        }
        const auto groups_ns = elapsed_ns(start);
        if (scan_count != group_count || snapshot_count != group_count || scan_count != dense_orders * repetitions || !dense.verify_invariants()) {
            std::cerr << "Dense lookup integrity failed\n"; return 1;
        }
        std::cout << "Dense order lookup: " << dense_orders << " resting orders, 100 participants, " << repetitions << " repetitions\n"
                  << "Repeated scans ns: " << scans_ns << "; snapshot grouping ns: " << snapshot_groups_ns
                  << "; direct grouping ns: " << groups_ns << '\n'
                  << "Lookup-only comparison excludes order creation and scheduler execution.\n";
    }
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
        constexpr std::uint64_t retry_count = 1000, retry_id = 123456;
        const auto accepted = durable->submit(1, retry_id, basalt::Side::Buy, 1, 1);
        if (!accepted) { std::cerr << "Retry benchmark order failed\n"; return 1; }
        const auto revision = durable->status().revision;
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i)
            if (!durable->submit(1, retry_id, basalt::Side::Buy, 1, 1)) { std::cerr << "Order retry failed\n"; return 1; }
        const auto retries_ns = elapsed_ns(start);
        if (durable->status().revision != revision) { std::cerr << "Order retry changed the world\n"; return 1; }
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i)
            if (durable->cancel(2, retry_id)) { std::cerr << "Invalid cancellation was accepted\n"; return 1; }
        const auto rejected_cancel_ns = elapsed_ns(start);
        if (durable->status().revision != revision) { std::cerr << "Invalid cancellation changed the world\n"; return 1; }
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i) {
            const auto rejected = durable->submit(1, retry_id + 1, basalt::Side::Buy, 100'000, 100);
            if (rejected || rejected.error().message != "Insufficient available ownership") { std::cerr << "Unfunded order was not rejected\n"; return 1; }
        }
        const auto rejected_order_ns = elapsed_ns(start);
        if (durable->status().revision != revision) { std::cerr << "Unfunded order changed the world\n"; return 1; }
        // Reproduce the former clone-before-retry work on an equivalent volatile
        // world; no persistence was performed for retries in either path.
        auto reference_initial = basalt::economy::World::create(basalt::economy::default_genesis());
        if (!reference_initial) { std::cerr << "Retry reference creation failed\n"; return 1; }
        basalt::economy::WorldRuntime reference(std::move(reference_initial.value()));
        for (std::uint64_t i = 0; i < warmup + durable_steps; ++i)
            if (!reference.step()) { std::cerr << "Retry reference warm-up failed\n"; return 1; }
        if (!reference.submit(1, retry_id, basalt::Side::Buy, 1, 1)) { std::cerr << "Retry reference order failed\n"; return 1; }
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i) {
            auto staged = reference.clone();
            if (!staged->submit(1, retry_id, basalt::Side::Buy, 1, 1)) { std::cerr << "Retry reference failed\n"; return 1; }
        }
        const auto reference_ns = elapsed_ns(start);
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i) {
            auto staged = reference.clone();
            if (staged->cancel(2, retry_id)) { std::cerr << "Invalid reference cancellation was accepted\n"; return 1; }
        }
        const auto cancel_reference_ns = elapsed_ns(start);
        start = Clock::now();
        for (std::uint64_t i = 0; i < retry_count; ++i) {
            auto staged = reference.clone();
            const auto rejected = staged->submit(1, retry_id + 1, basalt::Side::Buy, 100'000, 100);
            if (rejected || rejected.error().message != "Insufficient available ownership") { std::cerr << "Unfunded reference order was not rejected\n"; return 1; }
        }
        const auto order_reference_ns = elapsed_ns(start);
        durable.reset();
        start = Clock::now();
        auto recovered = basalt::economy::DurableWorld::open(path, basalt::economy::default_genesis());
        const auto recovery_ns = elapsed_ns(start);
        if (!recovered || recovered.value()->status().revision != revision ||
            !recovered.value()->integrity().ledger_ok || !recovered.value()->integrity().exchange_ok) {
            std::cerr << "Durable recovery or integrity failed\n"; return 1;
        }
        recovered.value().reset();
        auto image_runtime = basalt::economy::WorldRuntime::restore_state_image(reference.capture_state_image());
        if (!image_runtime) { std::cerr << "Image benchmark restore failed\n"; return 1; }
        constexpr std::uint64_t image_writes = 5;
        start = Clock::now();
        for (std::uint64_t i = 0; i < image_writes; ++i)
            if (!basalt::economy::save_checkpoint(*image_runtime.value(), path)) { std::cerr << "Uncached image write failed\n"; return 1; }
        const auto uncached_image_ns = elapsed_ns(start);
        basalt::economy::CheckpointWriteCache cache;
        if (!basalt::economy::save_checkpoint(*image_runtime.value(), path, cache)) { std::cerr << "Cache warm-up failed\n"; return 1; }
        start = Clock::now();
        for (std::uint64_t i = 0; i < image_writes; ++i)
            if (!basalt::economy::save_checkpoint(*image_runtime.value(), path, cache)) { std::cerr << "Cached image write failed\n"; return 1; }
        const auto cached_image_ns = elapsed_ns(start);
        auto image_recovered = basalt::economy::load_checkpoint(path);
        if (!image_recovered || image_recovered.value()->status().revision != revision ||
            !image_recovered.value()->integrity().ledger_ok || !image_recovered.value()->integrity().exchange_ok) {
            std::cerr << "Image benchmark recovery failed\n"; return 1;
        }
        std::cout << "Durable scheduled steps: " << durable_steps << ", elapsed ns: " << durable_ns
                  << "; checkpoint reopening and replay ns: " << recovery_ns << "; recovered revision: " << revision << '\n'
                  << "Idempotent durable order retries: " << retry_count << ", elapsed ns: " << retries_ns << '\n'
                  << "Clone-before-retry reference: " << retry_count << ", elapsed ns: " << reference_ns << '\n'
                  << "Rejected durable cancellations: " << retry_count << ", elapsed ns: " << rejected_cancel_ns << '\n'
                  << "Clone-before-cancellation reference: " << retry_count << ", elapsed ns: " << cancel_reference_ns << '\n'
                  << "Rejected unfunded durable orders: " << retry_count << ", elapsed ns: " << rejected_order_ns << '\n'
                  << "Clone-before-unfunded-order reference: " << retry_count << ", elapsed ns: " << order_reference_ns << '\n';
        std::cout << "Image-backed checkpoint rewrites: " << image_writes << "; uncached ns: " << uncached_image_ns
                  << "; warmed cache ns: " << cached_image_ns << " (both include durable file replacement)\n";
    }
}
