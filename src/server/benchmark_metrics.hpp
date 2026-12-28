#pragma once

#include "basalt/bench/benchmark_runner.hpp"

#include <nlohmann/json.hpp>

namespace basalt::server::detail {

// HTTP and MCP have different profile keys but report the same measurements.
inline nlohmann::json benchmark_metrics(const bench::BenchmarkResult& item) {
    return {
        {"implementation", item.implementation},
        {"orders_processed", item.orders_processed}, {"trades_executed", item.trades_executed},
        {"cancellations_executed", item.cancellations_executed},
        {"events_accepted", item.events_accepted}, {"events_dropped", item.events_dropped},
        {"queue_high_water", item.queue_high_water}, {"pool_exhaustions", item.pool_exhaustions},
        {"pool_allocations", item.pool_allocations}, {"pool_capacity", item.pool_capacity},
        {"total_time_ms", item.total_time_ms}, {"throughput_ops_per_sec", item.throughput_ops_per_sec},
        {"avg_latency_ns", item.avg_latency_ns}, {"p50_latency_ns", item.p50_latency_ns},
        {"p90_latency_ns", item.p90_latency_ns}, {"p95_latency_ns", item.p95_latency_ns},
        {"p99_latency_ns", item.p99_latency_ns}, {"p999_latency_ns", item.p999_latency_ns}
    };
}

} // namespace basalt::server::detail
