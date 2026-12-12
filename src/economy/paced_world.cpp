#include "basalt/economy/paced_world.hpp"
#include <chrono>
#include <stdexcept>

namespace basalt::economy {
PacedWorld::PacedWorld(std::unique_ptr<SandboxRuntime> world) : world_(std::move(world)) {
    if (!world_) throw std::invalid_argument("PacedWorld requires a world");
    worker_ = std::thread(&PacedWorld::run, this);
}
PacedWorld::~PacedWorld() {
    { std::lock_guard lock(mutex_); stopping_ = true; running_ = false; ++generation_; }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}
common::Result<AdvancedOrderResult> PacedWorld::submit(std::uint64_t participant, OrderId id, Side side, Price price, Quantity quantity) {
    std::lock_guard lock(mutex_); auto result = world_->submit(participant, id, side, price, quantity);
    if (!result) stop_on_uncertain_storage(result.error());
    return result;
}
common::Result<AdvancedOrderResult> PacedWorld::submit_instrument(std::uint64_t instrument, std::uint64_t participant, OrderId id, Side side, Price price, Quantity quantity) {
    std::lock_guard lock(mutex_); auto result = world_->submit_instrument(instrument, participant, id, side, price, quantity);
    if (!result) stop_on_uncertain_storage(result.error());
    return result;
}
common::Result<AdvancedOrderResult> PacedWorld::submit_protected(std::uint64_t instrument, std::uint64_t participant, OrderId id, Side side, Price price, Quantity quantity) {
    std::lock_guard lock(mutex_); auto result = world_->submit_protected(instrument, participant, id, side, price, quantity);
    if (!result) stop_on_uncertain_storage(result.error());
    return result;
}
common::Result<void> PacedWorld::cancel(std::uint64_t participant, OrderId id) {
    std::lock_guard lock(mutex_); auto result = world_->cancel(participant, id);
    if (!result) stop_on_uncertain_storage(result.error());
    return result;
}
void PacedWorld::stop_on_uncertain_storage(const common::Error& error) {
    if (!running_ || error.code != "STORAGE_COMMIT_UNCERTAIN") return;
    running_ = false; error_ = error.code; error_message_ = error.message; ++generation_;
    wake_.notify_all();
}
common::Result<void> PacedWorld::step() {
    std::lock_guard lock(mutex_);
    if (running_) return common::Result<void>::failure({"WORLD_RUNNING", "Pause before manually stepping"});
    auto result = world_->step();
    if (result) { error_.clear(); error_message_.clear(); }
    return result;
}
common::Result<void> PacedWorld::step_if_revision(std::uint64_t expected) {
    std::lock_guard lock(mutex_);
    if (running_) return common::Result<void>::failure({"WORLD_RUNNING", "Pause before manually stepping"});
    auto result = world_->step_if_revision(expected);
    if (result) { error_.clear(); error_message_.clear(); }
    return result;
}
common::Result<void> PacedWorld::compact_checkpoint() {
    std::lock_guard lock(mutex_);
    if (running_) return common::Result<void>::failure({"WORLD_RUNNING", "Pause before compacting the checkpoint"});
    auto result = world_->compact_checkpoint();
    if (!result) stop_on_uncertain_storage(result.error());
    return result;
}
common::Result<CheckpointExport> PacedWorld::export_checkpoint() const {
    std::lock_guard lock(mutex_);
    return world_->export_checkpoint();
}
common::Result<void> PacedWorld::play(unsigned speed) {
    if (speed != 1 && speed != 10 && speed != 100)
        return common::Result<void>::failure({"INVALID_SPEED", "Speed must be 1, 10 or 100"});
    { std::lock_guard lock(mutex_);
      if (world_->status().storage_uncertain) return common::Result<void>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
      speed_ = speed; running_ = true; error_.clear(); error_message_.clear(); measured_steps_ = 0; measurement_start_ = std::chrono::steady_clock::now(); ++generation_; }
    wake_.notify_all();
    return common::Result<void>::success();
}
common::Result<void> PacedWorld::pause() {
    { std::lock_guard lock(mutex_); running_ = false; ++generation_; }
    wake_.notify_all();
    return common::Result<void>::success();
}
RuntimeIntegrity PacedWorld::integrity() const {
    std::lock_guard lock(mutex_);
    return world_->integrity();
}
RuntimeGenesisSnapshot PacedWorld::genesis_snapshot() const {
    std::lock_guard lock(mutex_);
    return world_->genesis_snapshot();
}
RuntimeStatus PacedWorld::status() const {
    std::lock_guard lock(mutex_);
    auto result = world_->status();
    result.running = running_; result.speed = speed_; result.pacing_error = error_; result.pacing_error_message = error_message_; result.playback_supported = true; result.pacing_generation = generation_;
    if (running_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - measurement_start_).count();
        if (elapsed >= 1000) result.observed_speed_milli = measured_steps_ * 1'000'000ULL / static_cast<std::uint64_t>(elapsed);
    }
    return result;
}
RuntimeSnapshot PacedWorld::snapshot() const {
    std::lock_guard lock(mutex_);
    auto snapshot = world_->snapshot();
    snapshot.running = running_; snapshot.speed = speed_; snapshot.pacing_error = error_; snapshot.pacing_error_message = error_message_; snapshot.pacing_generation = generation_;
    return snapshot;
}
std::optional<AcceptedOrder> PacedWorld::accepted_order(std::uint64_t participant, OrderId id) const {
    std::lock_guard lock(mutex_); return world_->accepted_order(participant, id);
}
common::Result<RuntimeExecutionPage> PacedWorld::execution_history(std::uint64_t instrument, TradeId after, std::size_t limit) const {
    std::lock_guard lock(mutex_); return world_->execution_history(instrument, after, limit);
}
common::Result<RuntimeExecutionPage> PacedWorld::execution_history_reverse(std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const {
    std::lock_guard lock(mutex_); return world_->execution_history_reverse(instrument, before, limit);
}
common::Result<RuntimeExecutionPage> PacedWorld::participant_execution_history_reverse(std::uint64_t participant, std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const {
    std::lock_guard lock(mutex_); return world_->participant_execution_history_reverse(participant, instrument, before, limit);
}
bool PacedWorld::durable() const noexcept { return world_->durable(); }
bool PacedWorld::conditional_step_supported() const noexcept { return world_->conditional_step_supported(); }
bool PacedWorld::checkpoint_compaction_supported() const noexcept { return world_->checkpoint_compaction_supported(); }
bool PacedWorld::automatic_checkpoint_rollover_supported() const noexcept { return world_->automatic_checkpoint_rollover_supported(); }
bool PacedWorld::checkpoint_export_supported() const noexcept { return world_->checkpoint_export_supported(); }
bool PacedWorld::reverse_execution_history_supported() const noexcept { return world_->reverse_execution_history_supported(); }
bool PacedWorld::indexed_participant_history_supported() const noexcept { return world_->indexed_participant_history_supported(); }
void PacedWorld::run() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        wake_.wait(lock, [this] { return stopping_ || running_; });
        if (stopping_) break;
        const auto generation = generation_;
        const auto period = std::chrono::milliseconds(1000 / speed_);
        auto deadline = std::chrono::steady_clock::now() + period;
        while (!stopping_ && running_ && generation_ == generation) {
            if (wake_.wait_until(lock, deadline, [this, generation] { return stopping_ || !running_ || generation_ != generation; })) break;
            const auto started = std::chrono::steady_clock::now();
            try {
                const auto result = world_->step();
                if (!result) { running_ = false; error_ = result.error().code; error_message_ = result.error().message; ++generation_; }
                else ++measured_steps_;
            } catch (...) {
                running_ = false; error_ = "PACING_FAILURE"; error_message_ = "Unexpected error while advancing the world"; ++generation_;
            }
            deadline = detail::next_pacing_deadline(started, std::chrono::steady_clock::now(), period);
        }
    }
}
}
