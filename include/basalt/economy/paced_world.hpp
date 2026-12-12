#pragma once
#include "basalt/economy/runtime.hpp"
#include <condition_variable>
#include <chrono>
#include <thread>

namespace basalt::economy {
namespace detail {
// Schedule from the start of the previous step. If work overruns, yield before
// the next step instead of replaying a backlog in a burst.
[[nodiscard]] inline std::chrono::steady_clock::time_point next_pacing_deadline(
    std::chrono::steady_clock::time_point started, std::chrono::steady_clock::time_point finished,
    std::chrono::milliseconds period) noexcept {
    return std::max(started + period, finished + std::chrono::milliseconds(1));
}
}
// Paces the same authoritative steps; manual commands remain available while running.
// Playback state is deliberately not persisted: recovered worlds start paused.
class PacedWorld final : public SandboxRuntime {
public:
    explicit PacedWorld(std::unique_ptr<SandboxRuntime> world);
    ~PacedWorld() override;
    PacedWorld(const PacedWorld&) = delete;
    PacedWorld& operator=(const PacedWorld&) = delete;
    [[nodiscard]] common::Result<AdvancedOrderResult> submit(std::uint64_t, OrderId, Side, Price, Quantity) override;
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_instrument(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) override;
    [[nodiscard]] common::Result<AdvancedOrderResult> submit_protected(std::uint64_t, std::uint64_t, OrderId, Side, Price, Quantity) override;
    [[nodiscard]] common::Result<void> cancel(std::uint64_t, OrderId) override;
    [[nodiscard]] common::Result<void> step() override;
    [[nodiscard]] common::Result<void> step_if_revision(std::uint64_t expected) override;
    [[nodiscard]] common::Result<void> compact_checkpoint() override;
    [[nodiscard]] common::Result<CheckpointExport> export_checkpoint() const override;
    [[nodiscard]] common::Result<void> play(unsigned speed) override;
    [[nodiscard]] common::Result<void> pause() override;
    [[nodiscard]] RuntimeSnapshot snapshot() const override;
    [[nodiscard]] RuntimeGenesisSnapshot genesis_snapshot() const override;
    [[nodiscard]] RuntimeStatus status() const override;
    [[nodiscard]] RuntimeIntegrity integrity() const override;
    [[nodiscard]] std::optional<AcceptedOrder> accepted_order(std::uint64_t, OrderId) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history(std::uint64_t, TradeId, std::size_t) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> execution_history_reverse(std::uint64_t, std::optional<TradeId>, std::size_t) const override;
    [[nodiscard]] common::Result<RuntimeExecutionPage> participant_execution_history_reverse(std::uint64_t, std::uint64_t, std::optional<TradeId>, std::size_t) const override;
    [[nodiscard]] bool durable() const noexcept override;
    [[nodiscard]] bool conditional_step_supported() const noexcept override;
    [[nodiscard]] bool checkpoint_compaction_supported() const noexcept override;
    [[nodiscard]] bool automatic_checkpoint_rollover_supported() const noexcept override;
    [[nodiscard]] bool checkpoint_export_supported() const noexcept override;
    [[nodiscard]] bool reverse_execution_history_supported() const noexcept override;
    [[nodiscard]] bool indexed_participant_history_supported() const noexcept override;
private:
    void run();
    void stop_on_uncertain_storage(const common::Error& error);
    std::unique_ptr<SandboxRuntime> world_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_{};
    bool running_{};
    unsigned speed_{1};
    std::uint64_t generation_{};
    std::string error_;
    std::string error_message_;
    std::chrono::steady_clock::time_point measurement_start_{};
    std::uint64_t measured_steps_{};
    std::thread worker_;
};
}
