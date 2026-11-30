#pragma once

#include "basalt/economy/runtime.hpp"
#include <chrono>

namespace basalt::economy {

struct WarmupReport {
    unsigned steps{};
    std::uint64_t elapsed_ms{};
};

// Used only before a new world is published. Recovery never calls this function.
[[nodiscard]] inline common::Result<WarmupReport> warm_up(WorldRuntime& world, unsigned steps) {
    if (steps > 200) return common::Result<WarmupReport>::failure({"WARMUP_LIMIT", "Warm-up exceeds 200 steps"});
    const auto started = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < steps; ++i) {
        const auto result = world.step();
        if (!result) return common::Result<WarmupReport>::failure(result.error());
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    return common::Result<WarmupReport>::success({steps, static_cast<std::uint64_t>(elapsed.count())});
}

} // namespace basalt::economy
