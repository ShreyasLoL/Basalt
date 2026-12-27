#include "basalt/server/research_archive.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/economy/private_storage.hpp"
#include "../persistence/storage_io.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace basalt::server {
namespace {
using Json = nlohmann::json;
constexpr std::size_t max_archive = 32U * 1024U * 1024U;
constexpr std::size_t max_bundle = 4U * 1024U * 1024U;
constexpr std::size_t max_runs = 128;
std::mutex process_mutex;

template<class T> common::Result<T> fail(const char* code, const char* message) {
    return common::Result<T>::failure({code, message});
}
bool valid_id(std::string_view id) {
    return id.size() == 64 && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
class ArchiveLock {
public:
    explicit ArchiveLock(const std::filesystem::path& path) {
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if (handle_ != INVALID_HANDLE_VALUE && (GetFileType(handle_) != FILE_TYPE_DISK ||
            !GetFileInformationByHandle(handle_, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
            info.nNumberOfLinks != 1)) {
            CloseHandle(handle_); handle_ = INVALID_HANDLE_VALUE;
        }
#else
        handle_ = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        struct stat info{};
        if (handle_ >= 0 && (fstat(handle_, &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_nlink != 1 || flock(handle_, LOCK_EX | LOCK_NB) != 0)) {
            close(handle_); handle_ = -1;
        }
#endif
    }
    ~ArchiveLock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
        if (handle_ >= 0) { (void)flock(handle_, LOCK_UN); (void)close(handle_); }
#endif
    }
    bool acquired() const {
#ifdef _WIN32
        return handle_ != INVALID_HANDLE_VALUE;
#else
        return handle_ >= 0;
#endif
    }
private:
#ifdef _WIN32
    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    int handle_{-1};
#endif
};

common::Result<Json> read_archive(const std::filesystem::path& path) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory || (!ec && !std::filesystem::exists(status)))
        return common::Result<Json>::success(Json::array());
    if (ec || std::filesystem::is_symlink(status) || !std::filesystem::is_regular_file(status))
        return fail<Json>("RESEARCH_ARCHIVE_PATH", "Research archive is not a regular file");
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > max_archive) return fail<Json>("RESEARCH_ARCHIVE_SIZE", "Research archive exceeds its size limit");
    std::ifstream input(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input || (size && !input.read(bytes.data(), static_cast<std::streamsize>(size))))
        return fail<Json>("RESEARCH_ARCHIVE_READ", "Could not read research archive");
    try {
        // Check shape and key uniqueness before building a map can hide duplicates.
        if (bytes.find('\0') != std::string::npos) throw std::runtime_error("embedded null");
        std::size_t records = 0;
        bool has_id = false;
        bool has_bundle = false;
        const auto check_record = [&](int depth, Json::parse_event_t event, Json& value) {
            using Event = Json::parse_event_t;
            if (event == Event::array_start) {
                if (depth != 0) throw std::runtime_error("nested array");
            } else if (event == Event::object_start) {
                if (depth != 1 || ++records > max_runs) throw std::runtime_error("unexpected record");
                has_id = has_bundle = false;
            } else if (event == Event::key) {
                if (value == "id" && !has_id) has_id = true;
                else if (value == "bundle" && !has_bundle) has_bundle = true;
                else throw std::runtime_error("unexpected or repeated field");
            } else if (event == Event::value && (depth != 2 || !value.is_string())) {
                throw std::runtime_error("invalid field");
            }
            return true;
        };
        auto items = Json::parse(bytes, check_record);
        if (!items.is_array() || items.size() > max_runs) throw std::runtime_error("invalid archive");
        std::string previous;
        for (const auto& item : items) {
            if (!item.is_object() || item.size() != 2 || !item.contains("id") || !item.contains("bundle") ||
                !item["id"].is_string() || !item["bundle"].is_string()) throw std::runtime_error("invalid record");
            const auto& id = item["id"].get_ref<const std::string&>();
            const auto& bundle = item["bundle"].get_ref<const std::string&>();
            if (!valid_id(id) || bundle.empty() || bundle.size() > max_bundle || id <= previous ||
                persistence::HistoryStore::sha256(bundle) != id) throw std::runtime_error("invalid record hash");
            previous = id;
        }
        return common::Result<Json>::success(std::move(items));
    } catch (const std::exception&) { return fail<Json>("RESEARCH_ARCHIVE_CORRUPT", "Research archive failed integrity validation"); }
}
common::Result<void> write_archive(const std::filesystem::path& path, const Json& archive) {
    std::string bytes;
    try {
        bytes = archive.dump();
    } catch (const Json::type_error&) {
        return fail<void>("RESEARCH_BUNDLE_ENCODING", "Research bundle must be valid UTF-8 text");
    }
    if (bytes.size() > max_archive) return fail<void>("RESEARCH_ARCHIVE_FULL", "Research archive has reached its size limit");
    auto temporary = path; temporary += ".tmp";
    std::error_code ec;
    const auto temp_status = std::filesystem::symlink_status(temporary, ec);
    if ((ec && ec != std::errc::no_such_file_or_directory) || (!ec && std::filesystem::exists(temp_status)))
        return fail<void>("RESEARCH_ARCHIVE_TEMP", "Research archive temporary file already exists or cannot be inspected");
    return persistence::detail::atomic_replace(path, bytes);
}

// Keep both locks alive until a read finishes or the replacement is durable.
template<class T, class Operation>
common::Result<T> with_archive(const std::filesystem::path& configured, Operation operation) {
    std::lock_guard guard(process_mutex);
    auto directory = configured.empty() ? economy::default_world_directory()
                                        : common::Result<std::filesystem::path>::success(configured);
    if (!directory) return common::Result<T>::failure(directory.error());
    ArchiveLock lock(directory.value() / "research-runs-v1.lock");
    if (!lock.acquired()) return fail<T>("RESEARCH_ARCHIVE_BUSY", "Research archive is unavailable or locked");
    const auto path = directory.value() / "research-runs-v1.json";
    auto archive = read_archive(path);
    if (!archive) return common::Result<T>::failure(archive.error());
    return operation(archive.value(), path);
}

Json::iterator lower_bound_id(Json& items, std::string_view id) {
    return std::lower_bound(items.begin(), items.end(), id, [](const Json& item, std::string_view target) {
        return item.at("id").get_ref<const std::string&>() < target;
    });
}

Json::iterator find_id(Json& items, std::string_view id) {
    const auto pos = lower_bound_id(items, id);
    if (pos != items.end() && pos->at("id").get_ref<const std::string&>() == id) return pos;
    return items.end();
}
} // namespace

ResearchArchive::ResearchArchive(std::filesystem::path directory) : directory_(std::move(directory)) {}

common::Result<std::string> ResearchArchive::save(std::string_view bundle) {
    if (bundle.empty() || bundle.size() > max_bundle)
        return fail<std::string>("RESEARCH_BUNDLE_SIZE", "Research bundle exceeds its size limit");
    const auto id = persistence::HistoryStore::sha256(bundle);
    return with_archive<std::string>(directory_, [&](Json& items, const std::filesystem::path& path) {
        const auto pos = lower_bound_id(items, id);
        if (pos != items.end() && pos->at("id") == id) return common::Result<std::string>::success(id);
        if (items.size() >= max_runs)
            return fail<std::string>("RESEARCH_ARCHIVE_FULL", "Research archive has reached its run limit");
        items.insert(pos, Json{{"id", id}, {"bundle", std::string(bundle)}});
        auto written = write_archive(path, items);
        if (!written) return common::Result<std::string>::failure(written.error());
        return common::Result<std::string>::success(id);
    });
}

common::Result<std::vector<ResearchArchiveEntry>> ResearchArchive::list() {
    using Entries = std::vector<ResearchArchiveEntry>;
    return with_archive<Entries>(directory_, [](Json& items, const std::filesystem::path&) {
        Entries entries;
        entries.reserve(items.size());
        for (auto& item : items) {
            entries.push_back({std::move(item.at("id").get_ref<std::string&>()),
                               std::move(item.at("bundle").get_ref<std::string&>())});
        }
        return common::Result<Entries>::success(std::move(entries));
    });
}

common::Result<std::string> ResearchArchive::load(std::string_view id) {
    if (!valid_id(id)) return fail<std::string>("RESEARCH_ID", "Invalid research run ID");
    return with_archive<std::string>(directory_, [&](Json& items, const std::filesystem::path&) {
        const auto found = find_id(items, id);
        if (found == items.end()) return fail<std::string>("RESEARCH_NOT_FOUND", "Research run was not found");
        return common::Result<std::string>::success(std::move(found->at("bundle").get_ref<std::string&>()));
    });
}

common::Result<void> ResearchArchive::remove(std::string_view id) {
    if (!valid_id(id)) return fail<void>("RESEARCH_ID", "Invalid research run ID");
    return with_archive<void>(directory_, [&](Json& items, const std::filesystem::path& path) {
        const auto found = find_id(items, id);
        if (found == items.end()) return fail<void>("RESEARCH_NOT_FOUND", "Research run was not found");
        items.erase(found);
        return write_archive(path, items);
    });
}
} // namespace basalt::server
