#pragma once

#include "basalt/common/types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

namespace basalt::persistence {

struct Checkpoint {
    common::EventSequence event_sequence{};
    std::string state_hash{};
    std::string state_blob{};
    friend bool operator==(const Checkpoint&, const Checkpoint&) = default;
};

struct EncodedCheckpoint {
    common::EventSequence event_sequence{};
    std::string state_hash;
    std::string bytes;
};

class CheckpointStore {
public:
    explicit CheckpointStore(std::filesystem::path path) : path_(std::move(path)) {}
    [[nodiscard]] static common::Result<std::string> encode(const Checkpoint& checkpoint);
    [[nodiscard]] common::Result<void> save(const Checkpoint& checkpoint) const;
    [[nodiscard]] common::Result<Checkpoint> load() const;
    // Return the exact bytes and decoded metadata from the same checksum-validated read.
    [[nodiscard]] common::Result<EncodedCheckpoint> load_encoded() const;
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace basalt::persistence
