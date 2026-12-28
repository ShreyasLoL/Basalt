#pragma once
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/warmup.hpp"
#include <filesystem>
#include <mutex>

namespace basalt::persistence::detail { class ExclusiveFileLock; }

namespace basalt::economy {
// Serializes commands and publishes a staged world only after checkpoint replacement.
// Holds an exclusive OS lock for its checkpoint path for the lifetime of the instance.
class DurableWorld : public SandboxRuntime {
public:
    ~DurableWorld() override;
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> open(
        const std::filesystem::path& path, GenesisConfig initial, unsigned warmup_steps = 0, WarmupReport* report = nullptr);
    // Create and recover are distinct operations: neither may silently do the other.
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> create_new(
        const std::filesystem::path& path, GenesisConfig initial, unsigned warmup_steps = 0, WarmupReport* report = nullptr);
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> open_existing(
        const std::filesystem::path& path, const std::string& expected_world_id);
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> restore_download(const std::filesystem::path& path);
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t participant,
        OrderId id, Side side, Price limit, Quantity quantity) override;
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_instrument(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) override;
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_protected(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) override;
    [[nodiscard]] common::Result<void> cancel(std::uint64_t participant, OrderId id) override;
    [[nodiscard]] common::Result<void> step() override;
    [[nodiscard]] common::Result<void> step_if_revision(std::uint64_t expected) override;
    // Atomically replace the replay journal with a validated image of the current state.
    [[nodiscard]] common::Result<void> compact_checkpoint() override;
    [[nodiscard]] common::Result<CheckpointExport> export_checkpoint() const override;
    [[nodiscard]] RuntimeSnapshot snapshot() const override;
    [[nodiscard]] RuntimeGenesisSnapshot genesis_snapshot() const override;
    [[nodiscard]] RuntimeStatus status() const override;
    [[nodiscard]] RuntimeIntegrity integrity() const override;
    [[nodiscard]] std::optional<AcceptedOrder> accepted_order(std::uint64_t participant, OrderId id) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history(std::uint64_t, TradeId, std::size_t) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history_reverse(std::uint64_t, std::optional<TradeId>, std::size_t) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> participant_execution_history_reverse(std::uint64_t, std::uint64_t, std::optional<TradeId>, std::size_t) const override;
    [[nodiscard]] bool durable() const noexcept override { return true; }
    [[nodiscard]] bool conditional_step_supported() const noexcept override { return true; }
    [[nodiscard]] bool checkpoint_compaction_supported() const noexcept override { return true; }
    [[nodiscard]] bool automatic_checkpoint_rollover_supported() const noexcept override { return true; }
    [[nodiscard]] bool checkpoint_export_supported() const noexcept override { return true; }
    [[nodiscard]] bool reverse_execution_history_supported() const noexcept override { return true; }
    [[nodiscard]] bool indexed_participant_history_supported() const noexcept override { return true; }
private:
    enum class OpenMode { CreateOrOpen, CreateNew, Existing, RestoreDownload };
    [[nodiscard]] static common::Result<std::unique_ptr<DurableWorld>> open_impl(
        const std::filesystem::path&, GenesisConfig, unsigned, WarmupReport*, OpenMode);
    [[nodiscard]] common::Result<std::unique_ptr<WorldRuntime>> stage_after_preflight(const common::Result<void>& validation);
    [[nodiscard]] common::Result<void> step_impl(std::optional<std::uint64_t> expected);
    DurableWorld(std::filesystem::path path, std::unique_ptr<WorldRuntime> world,
                 std::unique_ptr<persistence::detail::ExclusiveFileLock> lock);
    std::filesystem::path path_;
    mutable std::mutex mutex_;
    std::unique_ptr<WorldRuntime> world_;
    std::unique_ptr<persistence::detail::ExclusiveFileLock> path_lock_;
    CheckpointWriteCache checkpoint_cache_;
    bool storage_uncertain_{};
};
}
