#include "basalt/server/research_import.hpp"
#include "basalt/persistence/history.hpp"
#include <algorithm>

namespace basalt::server {
namespace {
using Result = common::Result<ResearchImportProgress>;
Result fail(const char* code, const char* message) { return Result::failure({code, message}); }
int nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
}
Result ResearchImportBuffer::append(std::string_view world, std::string_view hash,
    std::size_t total, std::size_t offset, std::string_view hex) {
    if (world.empty() || hash.size() != 64 || !std::all_of(hash.begin(), hash.end(), [](char c) { return nibble(c) >= 0; }) ||
        total == 0 || total > max_bytes || hex.empty() || hex.size() > max_chunk * 2 || hex.size() % 2 != 0 ||
        offset > total || hex.size() / 2 > total - offset)
        return fail("RESEARCH_IMPORT_INVALID", "Invalid import chunk metadata");
    std::string chunk; chunk.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const auto high = nibble(hex[i]), low = nibble(hex[i + 1]);
        if (high < 0 || low < 0) return fail("RESEARCH_IMPORT_INVALID", "Import chunk is not lowercase hexadecimal");
        chunk.push_back(static_cast<char>((high << 4) | low));
    }
    const auto release_state = [&]() noexcept {
        std::string{}.swap(world_);
        std::string{}.swap(hash_);
        std::string{}.swap(bytes_);
        total_ = 0;
    };
    std::lock_guard lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (!hash_.empty() && now - touched_ > std::chrono::minutes(5)) {
        release_state();
    }
    if (hash_.empty()) {
        if (offset != 0) return fail("RESEARCH_IMPORT_OFFSET", "Import must begin at offset zero");
        world_ = world; hash_ = hash; total_ = total;
        bytes_.clear(); bytes_.reserve(total);
    }
    if (world_ != world || hash_ != hash || total_ != total)
        return fail("RESEARCH_IMPORT_BUSY", "Another import is in progress; cancel it or retry later");
    if (offset > bytes_.size()) return fail("RESEARCH_IMPORT_OFFSET", "Import chunks must be sequential");
    if (offset < bytes_.size()) {
        if (chunk.size() > bytes_.size() - offset || bytes_.compare(offset, chunk.size(), chunk) != 0)
            return fail("RESEARCH_IMPORT_OFFSET", "Repeated chunk does not match previously received bytes");
    } else bytes_.append(chunk);
    touched_ = now;
    if (bytes_.size() == total_) {
        if (persistence::HistoryStore::sha256(bytes_) != hash_) {
            release_state();
            return fail("RESEARCH_IMPORT_HASH", "Imported file does not match its SHA-256");
        }
        return Result::success({bytes_.size(), bytes_});
    }
    return Result::success({bytes_.size(), {}});
}
bool ResearchImportBuffer::discard(std::string_view world, std::string_view hash) {
    std::lock_guard lock(mutex_);
    if (world_ == world && hash_ == hash && !hash_.empty()) {
        std::string{}.swap(world_);
        std::string{}.swap(hash_);
        std::string{}.swap(bytes_);
        total_ = 0;
        return true;
    }
    return false;
}
common::Result<std::string> ResearchImportBuffer::completed(std::string_view world, std::string_view hash) {
    std::lock_guard lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (!hash_.empty() && now - touched_ > std::chrono::minutes(5)) {
        std::string{}.swap(world_);
        std::string{}.swap(hash_);
        std::string{}.swap(bytes_);
        total_ = 0;
    }
    if (hash_.empty() || world_ != world || hash_ != hash || bytes_.size() != total_)
        return common::Result<std::string>::failure({"IMPORT_NOT_READY", "Uploaded file is unavailable or incomplete"});
    return common::Result<std::string>::success(bytes_);
}
}
