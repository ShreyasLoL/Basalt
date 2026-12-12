#include "basalt/economy/durable_world.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include "../persistence/storage_io.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace basalt::economy {
struct DurableWorld::PathLock {
#ifdef _WIN32
    HANDLE handle{INVALID_HANDLE_VALUE};
    ~PathLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
#else
    int handle{-1};
    ~PathLock() { if (handle >= 0) { (void)flock(handle, LOCK_UN); (void)close(handle); } }
#endif
};
DurableWorld::DurableWorld(std::filesystem::path path, std::unique_ptr<WorldRuntime> world,
                           std::unique_ptr<PathLock> lock)
    : path_(std::move(path)), world_(std::move(world)), path_lock_(std::move(lock)) {}
DurableWorld::~DurableWorld() = default;

common::Result<std::unique_ptr<DurableWorld>> DurableWorld::open(const std::filesystem::path& path, GenesisConfig initial, unsigned warmup_steps, WarmupReport* report) {
    return open_impl(path, std::move(initial), warmup_steps, report, OpenMode::CreateOrOpen);
}
common::Result<std::unique_ptr<DurableWorld>> DurableWorld::create_new(const std::filesystem::path& path, GenesisConfig initial, unsigned warmup_steps, WarmupReport* report) {
    return open_impl(path, std::move(initial), warmup_steps, report, OpenMode::CreateNew);
}
common::Result<std::unique_ptr<DurableWorld>> DurableWorld::open_existing(const std::filesystem::path& path, const std::string& expected_world_id) {
    GenesisConfig expected{};
    expected.world_id = expected_world_id;
    return open_impl(path, std::move(expected), 0, nullptr, OpenMode::Existing);
}
common::Result<std::unique_ptr<DurableWorld>> DurableWorld::restore_download(const std::filesystem::path& path) {
    return open_impl(path, {}, 0, nullptr, OpenMode::RestoreDownload);
}
common::Result<std::unique_ptr<DurableWorld>> DurableWorld::open_impl(const std::filesystem::path& path, GenesisConfig initial, unsigned warmup_steps, WarmupReport* report, OpenMode mode) {
    using Result = common::Result<std::unique_ptr<DurableWorld>>;
    if (report) *report = {};
    if (warmup_steps > 200) return Result::failure({"WARMUP_LIMIT", "Warm-up exceeds 200 steps"});
    if (path.empty()) return Result::failure({"INVALID_PATH", "Checkpoint path is empty"});
    auto lock_path = path;
    lock_path += ".lock";
    auto lock = std::make_unique<PathLock>();
#ifdef _WIN32
    lock->handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lock->handle == INVALID_HANDLE_VALUE)
        return Result::failure({"WORLD_LOCKED", "Could not exclusively lock Sandbox checkpoint"});
    BY_HANDLE_FILE_INFORMATION lock_info{};
    if (GetFileType(lock->handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(lock->handle, &lock_info) ||
        (lock_info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) || lock_info.nNumberOfLinks != 1)
        return Result::failure({"WORLD_LOCK_PATH", "Checkpoint lock must be a regular file without additional hard links"});
#else
    lock->handle = ::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (lock->handle < 0)
        return Result::failure({"WORLD_LOCKED", "Could not exclusively lock Sandbox checkpoint"});
    struct stat lock_info{};
    if (fstat(lock->handle, &lock_info) != 0 || !S_ISREG(lock_info.st_mode) || lock_info.st_nlink != 1)
        return Result::failure({"WORLD_LOCK_PATH", "Checkpoint lock must be a regular file without additional hard links"});
    if (flock(lock->handle, LOCK_EX | LOCK_NB) != 0)
        return Result::failure({"WORLD_LOCKED", "Could not exclusively lock Sandbox checkpoint"});
#endif
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory)
        return Result::failure({"STORAGE_PATH", "Could not inspect checkpoint path"});
    const bool exists = std::filesystem::exists(status);
    if (std::filesystem::is_symlink(status) || (exists && !std::filesystem::is_regular_file(status)))
        return Result::failure({"STORAGE_PATH", "Checkpoint must be a regular file, not a link or directory"});
    if (exists && mode == OpenMode::CreateNew)
        return Result::failure({"WORLD_EXISTS", "Checkpoint already exists"});
    if (!exists && (mode == OpenMode::Existing || mode == OpenMode::RestoreDownload))
        return Result::failure({"WORLD_NOT_FOUND", "Checkpoint does not exist"});
    std::unique_ptr<WorldRuntime> runtime;
    if (exists) {
        auto loaded = load_checkpoint(path);
        if (!loaded) return Result::failure(loaded.error());
        if (mode != OpenMode::RestoreDownload && loaded.value()->status().world_id != initial.world_id)
            return Result::failure({"WORLD_MISMATCH", "Checkpoint belongs to another world"});
        const auto synchronized = persistence::detail::sync_parent_directory(path);
        if (!synchronized) return Result::failure(synchronized.error());
        runtime = std::move(loaded.value());
    } else {
        auto world = World::create(std::move(initial));
        if (!world) return Result::failure(world.error());
        runtime = std::make_unique<WorldRuntime>(std::move(world.value()));
        auto warmed = warm_up(*runtime, warmup_steps);
        if (!warmed) return Result::failure(warmed.error());
        auto saved = save_checkpoint(*runtime, path);
        if (!saved) return Result::failure(saved.error());
        if (report) *report = warmed.value();
    }
    return Result::success(std::unique_ptr<DurableWorld>(new DurableWorld(path, std::move(runtime), std::move(lock))));
}
common::Result<AdvancedOrderResult> DurableWorld::submit(std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity) {
    return submit_instrument(0, participant, id, side, limit, quantity);
}
common::Result<std::unique_ptr<WorldRuntime>> DurableWorld::stage_after_preflight(const common::Result<void>& validation) {
    using Result = common::Result<std::unique_ptr<WorldRuntime>>;
    if (validation) return Result::success(world_->clone());
    if (validation.error().code != "JOURNAL_FULL") return Result::failure(validation.error());
    if (world_->status().revision >= WorldRuntime::max_revision) return Result::failure(validation.error());
    // The new base remains private until the command and checkpoint both succeed.
    return WorldRuntime::restore_state_image(world_->capture_state_image());
}
common::Result<AdvancedOrderResult> DurableWorld::submit_instrument(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price limit, Quantity quantity) {
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return common::Result<AdvancedOrderResult>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
    if (auto existing = world_->existing_order(instrument, participant, id, side, limit, quantity, false)) return std::move(*existing);
    const auto validation = world_->validate_new_order(instrument, participant, id, side, limit, quantity);
    if (!validation && validation.error().code == "JOURNAL_FULL") {
        const auto admissible = world_->validate_order_ownership(instrument, participant, id, side, limit, quantity);
        if (!admissible) return common::Result<AdvancedOrderResult>::failure(admissible.error());
    }
    auto prepared = stage_after_preflight(validation);
    if (!prepared) return common::Result<AdvancedOrderResult>::failure(prepared.error());
    const auto committed_revision = world_->status().revision;
    auto staged = std::move(prepared.value());
    auto result = staged->submit_instrument(instrument, participant, id, side, limit, quantity);
    if (!result) return result;
    // An identical order retry returns its original receipt without changing the
    // world. Its original command is already durable; rewriting the checkpoint
    // can turn a successful retry into a spurious storage error.
    if (staged->status().revision == committed_revision) return result;
    auto saved = save_checkpoint(*staged, path_, checkpoint_cache_);
    if (!saved) {
        if (saved.error().code == "STORAGE_COMMIT_UNCERTAIN") { world_.swap(staged); storage_uncertain_ = true; }
        return common::Result<AdvancedOrderResult>::failure(saved.error());
    }
    world_.swap(staged);
    return result;
}
common::Result<AdvancedOrderResult> DurableWorld::submit_protected(std::uint64_t instrument, std::uint64_t participant,
    OrderId id, Side side, Price protection, Quantity quantity) {
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return common::Result<AdvancedOrderResult>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
    if (auto existing = world_->existing_order(instrument, participant, id, side, protection, quantity, true)) return std::move(*existing);
    const auto validation = world_->validate_new_order(instrument, participant, id, side, protection, quantity);
    if (!validation && validation.error().code == "JOURNAL_FULL") {
        const auto admissible = world_->validate_order_ownership(instrument, participant, id, side, protection, quantity);
        if (!admissible) return common::Result<AdvancedOrderResult>::failure(admissible.error());
    }
    auto prepared = stage_after_preflight(validation);
    if (!prepared) return common::Result<AdvancedOrderResult>::failure(prepared.error());
    const auto committed_revision = world_->status().revision;
    auto staged = std::move(prepared.value());
    auto result = staged->submit_protected(instrument, participant, id, side, protection, quantity);
    if (!result || staged->status().revision == committed_revision) return result;
    auto saved = save_checkpoint(*staged, path_, checkpoint_cache_);
    if (!saved) {
        if (saved.error().code == "STORAGE_COMMIT_UNCERTAIN") { world_.swap(staged); storage_uncertain_ = true; }
        return common::Result<AdvancedOrderResult>::failure(saved.error());
    }
    world_.swap(staged);
    return result;
}
common::Result<void> DurableWorld::cancel(std::uint64_t participant, OrderId id) {
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return common::Result<void>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
    if (world_->cancel_already_applied(participant, id)) return common::Result<void>::success();
    const auto validation = world_->validate_cancel(participant, id);
    if (!validation && validation.error().code == "JOURNAL_FULL") {
        const auto admissible = world_->validate_cancel_ownership(participant, id);
        if (!admissible) return admissible;
    }
    auto prepared = stage_after_preflight(validation);
    if (!prepared) return common::Result<void>::failure(prepared.error());
    auto staged = std::move(prepared.value());
    auto result = staged->cancel(participant, id);
    if (!result) return result;
    auto saved = save_checkpoint(*staged, path_, checkpoint_cache_);
    if (!saved) {
        if (saved.error().code == "STORAGE_COMMIT_UNCERTAIN") { world_.swap(staged); storage_uncertain_ = true; }
        return saved;
    }
    world_.swap(staged);
    return common::Result<void>::success();
}
common::Result<void> DurableWorld::step() { return step_impl(std::nullopt); }
common::Result<void> DurableWorld::step_if_revision(std::uint64_t expected) { return step_impl(expected); }
common::Result<void> DurableWorld::step_impl(std::optional<std::uint64_t> expected) {
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return common::Result<void>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
    if (expected && world_->status().revision != *expected) return common::Result<void>::failure({"REVISION_MISMATCH", "World revision changed; refresh before stepping"});
    const auto validation = world_->validate_step();
    const auto preflight = validation ? common::Result<void>::success() : common::Result<void>::failure(validation.error());
    auto prepared = stage_after_preflight(preflight);
    if (!prepared) return common::Result<void>::failure(prepared.error());
    auto staged = std::move(prepared.value());
    auto result = staged->step();
    if (!result) return result;
    auto saved = save_checkpoint(*staged, path_, checkpoint_cache_);
    if (!saved) {
        if (saved.error().code == "STORAGE_COMMIT_UNCERTAIN") { world_.swap(staged); storage_uncertain_ = true; }
        return saved;
    }
    world_.swap(staged);
    return common::Result<void>::success();
}
common::Result<void> DurableWorld::compact_checkpoint() {
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return common::Result<void>::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before further commands"});
    auto staged = WorldRuntime::restore_state_image(world_->capture_state_image());
    if (!staged) return common::Result<void>::failure(staged.error());
    auto saved = save_checkpoint(*staged.value(), path_, checkpoint_cache_);
    if (!saved) {
        if (saved.error().code == "STORAGE_COMMIT_UNCERTAIN") { world_.swap(staged.value()); storage_uncertain_ = true; }
        return saved;
    }
    world_.swap(staged.value());
    return common::Result<void>::success();
}
common::Result<CheckpointExport> DurableWorld::export_checkpoint() const {
    using Result = common::Result<CheckpointExport>;
    std::lock_guard lock(mutex_);
    if (storage_uncertain_) return Result::failure({"STORAGE_COMMIT_UNCERTAIN", "Checkpoint durability is uncertain; reopen the world before export"});
    auto encoded = persistence::CheckpointStore(path_).load_encoded();
    if (!encoded) return Result::failure(encoded.error());
    const auto revision = world_->status().revision;
    if (encoded.value().state_hash != "basalt-world-journal-v1" ||
        encoded.value().event_sequence != revision)
        return Result::failure({"CHECKPOINT_EXPORT_MISMATCH", "Checkpoint does not match the current world revision"});
    return Result::success({std::move(encoded.value().bytes), revision, storage_uncertain_});
}
RuntimeIntegrity DurableWorld::integrity() const {
    std::lock_guard lock(mutex_);
    auto result = world_->integrity();
    result.storage_uncertain = storage_uncertain_;
    return result;
}
RuntimeGenesisSnapshot DurableWorld::genesis_snapshot() const {
    std::lock_guard lock(mutex_);
    auto state = world_->genesis_snapshot();
    state.storage_uncertain = storage_uncertain_;
    return state;
}
RuntimeStatus DurableWorld::status() const {
    std::lock_guard lock(mutex_);
    auto result = world_->status();
    result.durable = true;
    result.storage_uncertain = storage_uncertain_;
    return result;
}
RuntimeSnapshot DurableWorld::snapshot() const {
    std::lock_guard lock(mutex_);
    auto result = world_->snapshot();
    result.storage_uncertain = storage_uncertain_;
    return result;
}
std::optional<AcceptedOrder> DurableWorld::accepted_order(std::uint64_t participant, OrderId id) const {
    std::lock_guard lock(mutex_);
    auto result = world_->accepted_order(participant, id);
    if (result) result->storage_uncertain = storage_uncertain_;
    return result;
}
common::Result<RuntimeExecutionPage> DurableWorld::execution_history(std::uint64_t instrument, TradeId after, std::size_t limit) const {
    std::lock_guard lock(mutex_);
    auto result = world_->execution_history(instrument, after, limit);
    if (result) result.value().storage_uncertain = storage_uncertain_;
    return result;
}
common::Result<RuntimeExecutionPage> DurableWorld::execution_history_reverse(std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const {
    std::lock_guard lock(mutex_);
    auto result = world_->execution_history_reverse(instrument, before, limit);
    if (result) result.value().storage_uncertain = storage_uncertain_;
    return result;
}
common::Result<RuntimeExecutionPage> DurableWorld::participant_execution_history_reverse(std::uint64_t participant, std::uint64_t instrument, std::optional<TradeId> before, std::size_t limit) const {
    std::lock_guard lock(mutex_);
    auto result = world_->participant_execution_history_reverse(participant, instrument, before, limit);
    if (result) result.value().storage_uncertain = storage_uncertain_;
    return result;
}
}
