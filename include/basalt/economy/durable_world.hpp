#pragma once
#include "basalt/economy/checkpoint.hpp"
#include <filesystem>
#include <mutex>

namespace basalt::economy {
// Serializes commands and publishes a staged world only after checkpoint replacement.
// Holds an exclusive OS lock for its checkpoint path for the lifetime of the instance.
class DurableWorld {
public:
    ~DurableWorld();
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> open(
        const std::filesystem::path& path, GenesisConfig initial);
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity);
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id);
    [[nodiscard]] common::Result<void> step();
    [[nodiscard]] RuntimeSnapshot snapshot() const;
private:
    struct PathLock;
    DurableWorld(std::filesystem::path path, std::unique_ptr<WorldRuntime> world, std::unique_ptr<PathLock> lock);
    std::filesystem::path path_;
    mutable std::mutex mutex_;
    std::unique_ptr<WorldRuntime> world_;
    std::unique_ptr<PathLock> path_lock_;
};
}
