#pragma once

#include "basalt/common/types.hpp"
#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>

namespace basalt::server {

struct ResearchImportProgress { std::size_t received{}; std::string completed_bytes; };

// One bounded, expiring in-memory transfer. Retries may repeat an identical
// chunk, but cannot overwrite earlier bytes or change transfer metadata.
class ResearchImportBuffer {
public:
    static constexpr std::size_t max_bytes = 4U * 1024U * 1024U;
    static constexpr std::size_t max_chunk = 16U * 1024U;
    [[nodiscard]] common::Result<ResearchImportProgress> append(std::string_view world, std::string_view hash,
        std::size_t total, std::size_t offset, std::string_view hex);
    [[nodiscard]] common::Result<std::string> completed(std::string_view world, std::string_view hash);
    enum class DiscardResult { Missing, HashMismatch, Discarded };
    [[nodiscard]] DiscardResult discard_checked(std::string_view world, std::string_view hash);
    bool discard(std::string_view world, std::string_view hash) {
        return discard_checked(world, hash) == DiscardResult::Discarded;
    }
private:
    void reset_locked() noexcept;
    void expire_locked(std::chrono::steady_clock::time_point now) noexcept;

    std::mutex mutex_;
    std::string world_, hash_, bytes_;
    std::size_t total_{};
    std::chrono::steady_clock::time_point touched_{};
};
}
