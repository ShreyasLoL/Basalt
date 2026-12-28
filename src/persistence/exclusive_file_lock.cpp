#include "exclusive_file_lock.hpp"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace basalt::persistence::detail {

ExclusiveFileLock::ExclusiveFileLock(const std::filesystem::path& path) {
#ifdef _WIN32
    handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) return;

    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(handle_) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle_, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nNumberOfLinks != 1) {
        status_ = Status::InvalidFile;
        return;
    }
#else
    handle_ = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (handle_ < 0) return;

    struct stat info{};
    if (fstat(handle_, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1) {
        status_ = Status::InvalidFile;
        return;
    }
    if (flock(handle_, LOCK_EX | LOCK_NB) != 0) return;
#endif
    status_ = Status::Acquired;
}

ExclusiveFileLock::~ExclusiveFileLock() {
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
    if (acquired()) (void)flock(handle_, LOCK_UN);
    if (handle_ >= 0) (void)close(handle_);
#endif
}

} // namespace basalt::persistence::detail
