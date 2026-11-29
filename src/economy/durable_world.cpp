#include "basalt/economy/durable_world.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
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

common::Result<std::unique_ptr<DurableWorld>> DurableWorld::open(const std::filesystem::path& path, GenesisConfig initial) {
    using Result = common::Result<std::unique_ptr<DurableWorld>>;
    if (path.empty()) return Result::failure({"INVALID_PATH", "Checkpoint path is empty"});
    auto lock_path = path;
    lock_path += ".lock";
    auto lock = std::make_unique<PathLock>();
#ifdef _WIN32
    lock->handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock->handle == INVALID_HANDLE_VALUE)
        return Result::failure({"WORLD_LOCKED", "Could not exclusively lock Sandbox checkpoint"});
#else
    lock->handle = ::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock->handle < 0 || flock(lock->handle, LOCK_EX | LOCK_NB) != 0)
        return Result::failure({"WORLD_LOCKED", "Could not exclusively lock Sandbox checkpoint"});
#endif
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory)
        return Result::failure({"STORAGE_PATH", "Could not inspect checkpoint path"});
    const bool exists = std::filesystem::exists(status);
    if (std::filesystem::is_symlink(status) || (exists && !std::filesystem::is_regular_file(status)))
        return Result::failure({"STORAGE_PATH", "Checkpoint must be a regular file, not a link or directory"});
    std::unique_ptr<WorldRuntime> runtime;
    if (exists) {
        auto loaded = load_checkpoint(path);
        if (!loaded) return Result::failure(loaded.error());
        if (loaded.value()->snapshot().genesis.world_id != initial.world_id)
            return Result::failure({"WORLD_MISMATCH", "Checkpoint belongs to another world"});
        runtime = std::move(loaded.value());
    } else {
        auto world = World::create(std::move(initial));
        if (!world) return Result::failure(world.error());
        runtime = std::make_unique<WorldRuntime>(std::move(world.value()));
        auto saved = save_checkpoint(*runtime, path);
        if (!saved) return Result::failure(saved.error());
    }
    return Result::success(std::unique_ptr<DurableWorld>(new DurableWorld(path, std::move(runtime), std::move(lock))));
}
common::Result<AdvancedOrderResult> DurableWorld::submit(std::uint64_t participant, OrderId id, Side side, Price limit, Quantity quantity) {
    std::lock_guard lock(mutex_);
    auto staged = WorldRuntime::replay(world_->journal());
    if (!staged) return common::Result<AdvancedOrderResult>::failure(staged.error());
    auto result = staged.value()->submit(participant, id, side, limit, quantity);
    if (!result) return result;
    auto saved = save_checkpoint(*staged.value(), path_);
    if (!saved) return common::Result<AdvancedOrderResult>::failure(saved.error());
    world_.swap(staged.value());
    return result;
}
common::Result<void> DurableWorld::cancel(std::uint64_t participant, OrderId id) {
    std::lock_guard lock(mutex_);
    auto staged = WorldRuntime::replay(world_->journal());
    if (!staged) return common::Result<void>::failure(staged.error());
    auto result = staged.value()->cancel(participant, id);
    if (!result) return result;
    auto saved = save_checkpoint(*staged.value(), path_);
    if (!saved) return saved;
    world_.swap(staged.value());
    return common::Result<void>::success();
}
common::Result<void> DurableWorld::step() {
    std::lock_guard lock(mutex_);
    auto staged = WorldRuntime::replay(world_->journal());
    if (!staged) return common::Result<void>::failure(staged.error());
    auto result = staged.value()->step();
    if (!result) return result;
    auto saved = save_checkpoint(*staged.value(), path_);
    if (!saved) return saved;
    world_.swap(staged.value());
    return common::Result<void>::success();
}
RuntimeSnapshot DurableWorld::snapshot() const {
    std::lock_guard lock(mutex_);
    return world_->snapshot();
}
std::optional<AcceptedOrder> DurableWorld::accepted_order(std::uint64_t participant, OrderId id) const {
    std::lock_guard lock(mutex_);
    return world_->accepted_order(participant, id);
}
}
