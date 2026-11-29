#pragma once
#include "basalt/economy/checkpoint.hpp"
#include <filesystem>
#include <mutex>

namespace basalt::economy {
// Serializes commands and publishes a staged world only after checkpoint replacement.
// Requires exclusive ownership of its checkpoint path; no interprocess locking is provided.
class DurableWorld {
public:
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> open(
        const std::filesystem::path& path, GenesisConfig initial);
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity);
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id);
    [[nodiscard]] common::Result<void> step();
    [[nodiscard]] RuntimeSnapshot snapshot() const;
private:
    DurableWorld(std::filesystem::path path, std::unique_ptr<WorldRuntime> world)
        : path_(std::move(path)), world_(std::move(world)) {}
    std::filesystem::path path_;
    mutable std::mutex mutex_;
    std::unique_ptr<WorldRuntime> world_;
};
}
