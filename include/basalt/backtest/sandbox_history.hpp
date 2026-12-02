#pragma once
#include "basalt/backtest/backtest.hpp"
#include "basalt/economy/runtime.hpp"

namespace basalt::backtest {
struct SandboxDataset {
    std::string world_id;
    std::uint64_t world_revision{};
    std::uint64_t seed{};
    std::uint64_t instrument_id{};
    std::string currency;
    bool history_truncated{};
    std::string csv_sha256;
    std::string csv;
    std::uint64_t empty_intervals_between_bars{};
    std::vector<BacktestEvent> events;
};

// Uses finalized committed Sandbox bars only. Times remain virtual (+2 ns for
// compatibility); callers must configure their own splits, fees and risk policy.
[[nodiscard]] common::Result<SandboxDataset> sandbox_dataset(const economy::RuntimeSnapshot& snapshot,
                                                             std::uint64_t instrument_id);
// Reconstruct the identical synthetic events from a retained CSV and provenance.
[[nodiscard]] common::Result<SandboxDataset> sandbox_dataset_from_csv(
    std::string world_id, std::uint64_t revision, std::uint64_t seed, std::uint64_t instrument_id,
    std::string currency, bool history_truncated, std::string csv);

struct SandboxBaseline {
    SandboxDataset dataset;
    BacktestResult result;
    DatasetSplits splits;
};
[[nodiscard]] common::Result<SandboxBaseline> run_sandbox_baseline_dataset(
    SandboxDataset dataset, std::string symbol, std::int64_t tick_size_research_units,
    std::uint32_t fast_period = 1, std::uint32_t slow_period = 2, std::uint32_t order_quantity = 1,
    std::uint32_t slippage_ticks = 0, std::uint32_t fee_basis_points = 0, std::uint32_t initial_cash_units = 1000);
// Illustrative SMA experiment; it never mutates the Sandbox world.
[[nodiscard]] common::Result<SandboxBaseline> run_sandbox_baseline(const economy::RuntimeSnapshot& snapshot,
                                                                   std::uint64_t instrument_id,
                                                                   std::uint32_t fast_period = 1, std::uint32_t slow_period = 2,
                                                                   std::uint32_t order_quantity = 1, std::uint32_t slippage_ticks = 0,
                                                                   std::uint32_t fee_basis_points = 0, std::uint32_t initial_cash_units = 1000);
}
