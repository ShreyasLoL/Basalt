#include "basalt/persistence/checkpoint.hpp"
#include "basalt/persistence/event_log.hpp"

#include "storage_io.hpp"

#include <array>
#include <fstream>
#include <limits>
#include <type_traits>

namespace basalt::persistence {
namespace {

template <typename T>
void write_le(std::string& bytes, T value) {
    using U = std::make_unsigned_t<T>;
    auto bits = static_cast<U>(value);
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        bytes.push_back(static_cast<char>(bits & static_cast<U>(0xff)));
        bits >>= 8;
    }
}

template <typename T>
T read_le(const std::string& bytes, std::size_t offset) {
    using U = std::make_unsigned_t<T>;
    U bits{};
    for (std::size_t i = 0; i < sizeof(T); ++i)
        bits |= static_cast<U>(static_cast<unsigned char>(bytes[offset + i])) << (8U * i);
    return static_cast<T>(bits);
}

} // namespace

static common::Result<std::string> checkpoint_header(const Checkpoint& checkpoint) {
    if (checkpoint.state_hash.empty() || checkpoint.state_hash.size() > 256U ||
        checkpoint.state_blob.size() > 128U * 1024U * 1024U) {
        return common::Result<std::string>::failure({"CHECKPOINT_SIZE", "Checkpoint hash or state blob is outside the supported bounds"});
    }
    std::string bytes{"BCP1", 4};
    bytes.reserve(26U);
    write_le(bytes, checkpoint.event_sequence);
    write_le(bytes, static_cast<std::uint16_t>(checkpoint.state_hash.size()));
    write_le(bytes, static_cast<std::uint64_t>(checkpoint.state_blob.size()));
    auto crc = EventLog::crc32(reinterpret_cast<const std::byte*>(bytes.data() + 4), bytes.size() - 4);
    crc = EventLog::crc32_extend(crc, reinterpret_cast<const std::byte*>(checkpoint.state_hash.data()), checkpoint.state_hash.size());
    crc = EventLog::crc32_extend(crc, reinterpret_cast<const std::byte*>(checkpoint.state_blob.data()), checkpoint.state_blob.size());
    write_le(bytes, crc);
    return common::Result<std::string>::success(std::move(bytes));
}

common::Result<std::string> CheckpointStore::encode(const Checkpoint& checkpoint) {
    auto bytes = checkpoint_header(checkpoint);
    if (!bytes) return bytes;
    bytes.value().reserve(bytes.value().size() + checkpoint.state_hash.size() + checkpoint.state_blob.size());
    bytes.value().append(checkpoint.state_hash).append(checkpoint.state_blob);
    return bytes;
}

common::Result<void> CheckpointStore::save(const Checkpoint& checkpoint) const {
    const auto header = checkpoint_header(checkpoint);
    if (!header) return common::Result<void>::failure(header.error());
    const std::array<std::string_view, 3> parts{header.value(), checkpoint.state_hash, checkpoint.state_blob};
    return detail::atomic_replace(path_, parts);
}

common::Result<EncodedCheckpoint> CheckpointStore::load_encoded() const {
    using Result = common::Result<EncodedCheckpoint>;
    std::ifstream input(path_, std::ios::binary);
    if (!input) return Result::failure({"CHECKPOINT_OPEN", "Checkpoint file is unavailable"});
    input.seekg(0, std::ios::end);
    const auto size = input.tellg();
    if (size < 26 || size > static_cast<std::streamoff>(128U * 1024U * 1024U + 282U))
        return Result::failure({"CHECKPOINT_SIZE", "Checkpoint file has an invalid size"});
    input.seekg(0);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.read(bytes.data(), size);
    if (!input || bytes.compare(0, 4, "BCP1") != 0)
        return Result::failure({"CHECKPOINT_FORMAT", "Checkpoint header is invalid"});
    const auto sequence = read_le<std::uint64_t>(bytes, 4);
    const auto hash_size = read_le<std::uint16_t>(bytes, 12);
    const auto blob_size = read_le<std::uint64_t>(bytes, 14);
    const auto expected_crc = read_le<std::uint32_t>(bytes, 22);
    if (hash_size == 0 || hash_size > 256U || blob_size > 128U * 1024U * 1024U ||
        26U + static_cast<std::uint64_t>(hash_size) + blob_size != bytes.size())
        return Result::failure({"CHECKPOINT_SIZE", "Checkpoint lengths are invalid"});
    auto actual_crc = EventLog::crc32(reinterpret_cast<const std::byte*>(bytes.data() + 4), 18);
    actual_crc = EventLog::crc32_extend(actual_crc, reinterpret_cast<const std::byte*>(bytes.data() + 26), bytes.size() - 26);
    if (actual_crc != expected_crc)
        return Result::failure({"CHECKPOINT_CRC", "Checkpoint checksum does not match"});
    auto state_hash = bytes.substr(26, hash_size);
    return Result::success({sequence, std::move(state_hash), std::move(bytes)});
}

common::Result<Checkpoint> CheckpointStore::load() const {
    auto encoded = load_encoded();
    if (!encoded) return common::Result<Checkpoint>::failure(encoded.error());
    auto& value = encoded.value();
    return common::Result<Checkpoint>::success({value.event_sequence, std::move(value.state_hash),
        value.bytes.substr(26U + read_le<std::uint16_t>(value.bytes, 12))});
}

} // namespace basalt::persistence
