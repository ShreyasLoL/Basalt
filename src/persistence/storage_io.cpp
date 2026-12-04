#include "storage_io.hpp"

#include <atomic>
#include <algorithm>
#include <array>
#include <cerrno>
#include <fstream>
#include <limits>
#include <system_error>
#include <cstdint>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace basalt::persistence::detail {
namespace {

std::atomic<StorageFailurePoint> pending_failure{StorageFailurePoint::None};
std::atomic<std::uint64_t> temporary_sequence{0};

common::Result<void> flush_path(const std::filesystem::path& path) {
#if defined(_WIN32)
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return common::Result<void>::failure({"STORAGE_FLUSH", "Could not open file for durable flush"});
    const bool succeeded = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
#else
    const auto descriptor = ::open(path.c_str(), O_RDONLY);
    if (descriptor < 0) return common::Result<void>::failure({"STORAGE_FLUSH", "Could not open file for durable flush"});
    const bool succeeded = ::fsync(descriptor) == 0;
    ::close(descriptor);
#endif
    if (!succeeded) return common::Result<void>::failure({"STORAGE_FLUSH", "Durable file flush failed"});
    return common::Result<void>::success();
}

// Create a fresh staging file without following or truncating an existing path.
// Callers still need a trusted parent directory to prevent replacement races.
common::Result<void> write_new_staging_file(const std::filesystem::path& path, std::span<const std::string_view> parts) {
    std::size_t total = 0;
    for (const auto part : parts) {
        if (part.size() > std::numeric_limits<std::size_t>::max() - total)
            return common::Result<void>::failure({"STORAGE_WRITE", "File size exceeds supported bounds"});
        total += part.size();
    }
#if defined(_WIN32)
    const auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        return common::Result<void>::failure({error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ? "STORAGE_EXISTS" : "STORAGE_OPEN", "Could not create staging file"});
    }
#else
    const int handle = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (handle < 0) return common::Result<void>::failure({errno == EEXIST ? "STORAGE_EXISTS" : "STORAGE_OPEN", "Could not create staging file"});
#endif
    const bool fail_write = consume_storage_failure_for_testing(StorageFailurePoint::Write);
    std::size_t remaining = fail_write ? total / 2U : total;
    bool write_ok = true;
    for (const auto part : parts) {
        std::size_t offset = 0;
        const auto size = std::min(part.size(), remaining);
        while (offset < size) {
#if defined(_WIN32)
            const auto chunk = static_cast<DWORD>(std::min<std::size_t>(size - offset, std::numeric_limits<DWORD>::max()));
            DWORD written = 0;
            if (!WriteFile(handle, part.data() + offset, chunk, &written, nullptr) || written == 0) { write_ok = false; break; }
            offset += written;
#else
            const auto written = ::write(handle, part.data() + offset, size - offset);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { write_ok = false; break; }
            offset += static_cast<std::size_t>(written);
#endif
        }
        if (!write_ok) break;
        remaining -= size;
        if (remaining == 0) break;
    }
    const bool fail_close = consume_storage_failure_for_testing(StorageFailurePoint::Close);
    const bool fail_flush = !fail_write && write_ok && !fail_close && consume_storage_failure_for_testing(StorageFailurePoint::Flush);
    bool flushed = false;
    if (!fail_write && write_ok && !fail_close && !fail_flush) {
#if defined(_WIN32)
        flushed = FlushFileBuffers(handle) != 0;
#else
        flushed = ::fsync(handle) == 0;
#endif
    }
#if defined(_WIN32)
    const bool closed = CloseHandle(handle) != 0;
#else
    const bool closed = ::close(handle) == 0;
#endif
    if (!write_ok || fail_write || fail_close || !closed || fail_flush || !flushed) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        if (!write_ok || fail_write) return common::Result<void>::failure({"STORAGE_WRITE", "File write failed"});
        if (fail_close || !closed) return common::Result<void>::failure({"STORAGE_CLOSE", "File close failed"});
        return common::Result<void>::failure({"STORAGE_FLUSH", "Durable file flush failed"});
    }
    return common::Result<void>::success();
}

} // namespace

void set_storage_failure_for_testing(const StorageFailurePoint point) noexcept {
    pending_failure.store(point, std::memory_order_release);
}

void clear_storage_failure_for_testing() noexcept {
    pending_failure.store(StorageFailurePoint::None, std::memory_order_release);
}

bool consume_storage_failure_for_testing(const StorageFailurePoint point) noexcept {
    auto expected = point;
    return pending_failure.compare_exchange_strong(expected, StorageFailurePoint::None,
                                                   std::memory_order_acq_rel,
                                                   std::memory_order_relaxed);
}

common::Result<void> durable_write(const std::filesystem::path& path, const std::string& bytes) {
    std::error_code error;
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path(), error);
    if (error) return common::Result<void>::failure({"STORAGE_DIRECTORY", error.message()});
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return common::Result<void>::failure({"STORAGE_OPEN", "Could not open file for writing"});
    const auto inject_write_failure = consume_storage_failure_for_testing(StorageFailurePoint::Write);
    const auto bytes_to_write = inject_write_failure ? bytes.size() / 2U : bytes.size();
    output.write(bytes.data(), static_cast<std::streamsize>(bytes_to_write));
    output.flush();
    if (!output || inject_write_failure) {
        output.close();
        return common::Result<void>::failure({"STORAGE_WRITE", "File write failed"});
    }
    output.close();
    if (!output || consume_storage_failure_for_testing(StorageFailurePoint::Close))
        return common::Result<void>::failure({"STORAGE_CLOSE", "File close failed"});
    return flush_existing(path);
}

common::Result<void> flush_existing(const std::filesystem::path& path) {
    if (consume_storage_failure_for_testing(StorageFailurePoint::Flush))
        return common::Result<void>::failure({"STORAGE_FLUSH", "Durable file flush failed"});
    return flush_path(path);
}

common::Result<void> durable_resize(const std::filesystem::path& path, const std::uint64_t size) {
    if (consume_storage_failure_for_testing(StorageFailurePoint::Resize))
        return common::Result<void>::failure({"STORAGE_RESIZE", "File resize failed"});
    std::error_code error;
    std::filesystem::resize_file(path, size, error);
    if (error) return common::Result<void>::failure({"STORAGE_RESIZE", error.message()});
    return flush_path(path);
}

common::Result<void> sync_parent_directory(const std::filesystem::path& path) {
    if (consume_storage_failure_for_testing(StorageFailurePoint::DirectorySync))
        return common::Result<void>::failure({"STORAGE_DIRECTORY_SYNC", "Directory durability could not be confirmed"});
#if !defined(_WIN32)
    const auto parent = path.parent_path().empty() ? std::filesystem::path(".") : path.parent_path();
    const auto descriptor = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (descriptor < 0) return common::Result<void>::failure({"STORAGE_DIRECTORY_SYNC", "Directory durability could not be confirmed"});
    const bool synced = ::fsync(descriptor) == 0;
    const bool closed = ::close(descriptor) == 0;
    if (!synced || !closed) return common::Result<void>::failure({"STORAGE_DIRECTORY_SYNC", "Directory durability could not be confirmed"});
#else
    static_cast<void>(path);
#endif
    return common::Result<void>::success();
}

common::Result<void> atomic_replace(const std::filesystem::path& path, const std::string& bytes) {
    const std::array<std::string_view, 1> parts{bytes};
    return atomic_replace(path, parts);
}

common::Result<void> atomic_replace(const std::filesystem::path& path, std::span<const std::string_view> parts) {
    std::error_code error;
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path(), error);
    if (error) return common::Result<void>::failure({"STORAGE_DIRECTORY", "Could not create storage directory"});
    auto legacy_temporary = path;
    legacy_temporary += ".tmp";
    const auto legacy_status = std::filesystem::symlink_status(legacy_temporary, error);
    if ((error && error != std::errc::no_such_file_or_directory) ||
        (!error && legacy_status.type() != std::filesystem::file_type::not_found))
        return common::Result<void>::failure({"STORAGE_EXISTS", "A legacy staging path already exists"});
#if defined(_WIN32)
    const auto process = static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    const auto process = static_cast<std::uint64_t>(::getpid());
#endif
    std::filesystem::path temporary;
    bool created = false;
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        temporary = path;
        temporary += ".tmp." + std::to_string(process) + "." + std::to_string(temporary_sequence.fetch_add(1, std::memory_order_relaxed));
        const auto written = write_new_staging_file(temporary, parts);
        if (written) { created = true; break; }
        if (written.error().code != "STORAGE_EXISTS") return written;
    }
    if (!created) return common::Result<void>::failure({"STORAGE_OPEN", "Could not allocate staging file"});
    if (consume_storage_failure_for_testing(StorageFailurePoint::Rename)) {
        std::filesystem::remove(temporary, error);
        return common::Result<void>::failure({"STORAGE_RENAME", "Atomic replacement failed"});
    }
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const auto code = static_cast<int>(GetLastError());
        std::filesystem::remove(temporary, error);
        return common::Result<void>::failure({"STORAGE_RENAME", std::system_category().message(code)});
    }
#else
    std::filesystem::rename(temporary, path, error);
    if (error) {
        const auto message = error.message();
        std::filesystem::remove(temporary, error);
        return common::Result<void>::failure({"STORAGE_RENAME", message});
    }
#endif
    if (!sync_parent_directory(path))
        return common::Result<void>::failure({"STORAGE_COMMIT_UNCERTAIN", "Replacement occurred but directory durability could not be confirmed"});
    return common::Result<void>::success();
}

} // namespace basalt::persistence::detail
