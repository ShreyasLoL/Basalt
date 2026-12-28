#pragma once

#include <filesystem>

namespace basalt::persistence::detail {

// A nonblocking, single-owner lock for a sidecar in a trusted directory.
// The file stays in place so competing processes always lock the same object.
class ExclusiveFileLock {
public:
    enum class Status { Unavailable, InvalidFile, Acquired };

    explicit ExclusiveFileLock(const std::filesystem::path& path);
    ~ExclusiveFileLock();
    ExclusiveFileLock(const ExclusiveFileLock&) = delete;
    ExclusiveFileLock& operator=(const ExclusiveFileLock&) = delete;

    [[nodiscard]] Status status() const noexcept { return status_; }
    [[nodiscard]] bool acquired() const noexcept { return status_ == Status::Acquired; }

private:
    Status status_{Status::Unavailable};
#ifdef _WIN32
    void* handle_{};
#else
    int handle_{-1};
#endif
};

} // namespace basalt::persistence::detail
