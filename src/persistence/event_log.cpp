#include "basalt/persistence/event_log.hpp"

#include "storage_io.hpp"

#include <array>
#include <fstream>
#include <limits>
#include <system_error>
#include <type_traits>

namespace basalt::persistence {
namespace {

constexpr std::array<char, 4> magic{'B', 'L', 'G', '1'};
constexpr std::uint16_t version = 1;
constexpr std::size_t header_size = 22;

constexpr auto make_crc32_table() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        auto crc = static_cast<std::uint32_t>(i);
        for (int bit = 0; bit < 8; ++bit) {
            const auto mask = static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc & 1U));
            crc = (crc >> 1U) ^ (0xedb88320U & mask);
        }
        table[i] = crc;
    }
    return table;
}

constexpr auto crc32_table = make_crc32_table();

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
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        bits |= static_cast<U>(static_cast<unsigned char>(bytes[offset + i])) << (8U * i);
    }
    return static_cast<T>(bits);
}

bool read_exact(std::ifstream& input, char* data, std::size_t size) {
    input.read(data, static_cast<std::streamsize>(size));
    return static_cast<std::size_t>(input.gcount()) == size;
}

common::Result<std::filesystem::path> quarantine_name(const std::filesystem::path& path) {
    auto candidate = path;
    candidate += ".corrupt";
    std::error_code error;
    for (std::uint32_t suffix = 1; ; ++suffix) {
        const auto status = std::filesystem::symlink_status(candidate, error);
        if (error && error != std::errc::no_such_file_or_directory)
            return common::Result<std::filesystem::path>::failure({"LOG_QUARANTINE", error.message()});
        if (error == std::errc::no_such_file_or_directory ||
            status.type() == std::filesystem::file_type::not_found)
            return common::Result<std::filesystem::path>::success(std::move(candidate));
        error.clear();
        if (suffix == std::numeric_limits<std::uint32_t>::max())
            return common::Result<std::filesystem::path>::failure({"LOG_QUARANTINE", "No free quarantine path available"});
        candidate = path;
        candidate += ".corrupt." + std::to_string(suffix);
    }
}

common::Result<void> preserve_tail(const std::filesystem::path& source, std::uint64_t offset,
                                    const std::filesystem::path& destination) {
    std::ifstream input(source, std::ios::binary);
    if (!input) return common::Result<void>::failure({"LOG_READ", "Could not open event log tail"});
    input.seekg(static_cast<std::streamoff>(offset));
    if (!input) return common::Result<void>::failure({"LOG_READ", "Could not seek to event log tail"});
    std::ofstream output(destination, std::ios::binary | std::ios::trunc);
    if (!output) return common::Result<void>::failure({"LOG_QUARANTINE", "Could not create corrupt-tail quarantine"});
    std::array<char, 64U * 1024U> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0) output.write(buffer.data(), count);
    }
    if (input.bad() || (!input.eof() && input.fail()))
        return common::Result<void>::failure({"LOG_READ", "Could not read complete event log tail"});
    output.flush();
    if (!output) return common::Result<void>::failure({"LOG_QUARANTINE", "Could not preserve corrupt event-log tail"});
    output.close();
    if (!output) return common::Result<void>::failure({"LOG_QUARANTINE", "Could not close corrupt event-log tail"});
    const auto flushed = detail::flush_existing(destination);
    if (!flushed) return flushed;
    return common::Result<void>::success();
}

} // namespace

EventLog::EventLog(std::filesystem::path path, const std::uint32_t max_payload_bytes)
    : path_(std::move(path)), max_payload_bytes_(max_payload_bytes) {}

std::uint32_t EventLog::crc32(const std::byte* data, const std::size_t size) noexcept {
    return crc32_extend(0, data, size);
}

std::uint32_t EventLog::crc32_extend(const std::uint32_t previous, const std::byte* data, const std::size_t size) noexcept {
    std::uint32_t crc = ~previous;
    for (std::size_t i = 0; i < size; ++i) {
        const auto index = (crc ^ static_cast<std::uint8_t>(data[i])) & 0xffU;
        crc = (crc >> 8U) ^ crc32_table[index];
    }
    return ~crc;
}

common::Result<RecoveryReport> EventLog::recover() {
    std::lock_guard lock(mutex_);
    if (append_stream_.is_open()) {
        append_stream_.flush();
        if (!append_stream_) {
            append_stream_.close();
            recovered_ = false;
            return common::Result<RecoveryReport>::failure({"LOG_FLUSH", "Could not flush event log before recovery"});
        }
        append_stream_.close();
    }
    recovered_ = false;
    RecoveryReport report;
    std::error_code error;
    if (!std::filesystem::exists(path_, error)) {
        if (error) return common::Result<RecoveryReport>::failure({"LOG_STAT", error.message()});
        const auto created = detail::durable_write(path_, {});
        if (!created) return common::Result<RecoveryReport>::failure(created.error());
        last_sequence_.store(0);
        const auto opened = open_append_locked();
        if (!opened) return common::Result<RecoveryReport>::failure(opened.error());
        recovered_ = true;
        return common::Result<RecoveryReport>::success(report);
    }
    const auto file_size = std::filesystem::file_size(path_, error);
    if (error) return common::Result<RecoveryReport>::failure({"LOG_STAT", error.message()});
    std::ifstream input(path_, std::ios::binary);
    if (!input) return common::Result<RecoveryReport>::failure({"LOG_OPEN", "Could not open event log"});
    std::uint64_t offset = 0;
    common::EventSequence previous = 0;
    std::string header(header_size, '\0');
    while (offset < file_size) {
        if (file_size - offset < header_size || !read_exact(input, header.data(), header_size)) break;
        bool valid_magic = true;
        for (std::size_t i = 0; i < magic.size(); ++i) valid_magic = valid_magic && header[i] == magic[i];
        const auto frame_version = read_le<std::uint16_t>(header, 4);
        const auto length = read_le<std::uint32_t>(header, 6);
        const auto sequence = read_le<std::uint64_t>(header, 10);
        const auto expected_crc = read_le<std::uint32_t>(header, 18);
        if (!valid_magic || frame_version != version || length > max_payload_bytes_ || sequence <= previous ||
            file_size - offset - header_size < length) break;
        std::string payload(length, '\0');
        if (length > 0 && !read_exact(input, payload.data(), length)) break;
        auto actual_crc = crc32(reinterpret_cast<const std::byte*>(header.data() + 4), 14);
        actual_crc = crc32_extend(actual_crc, reinterpret_cast<const std::byte*>(payload.data()), payload.size());
        if (actual_crc != expected_crc) break;
        ++report.valid_frames;
        previous = sequence;
        offset += header_size + length;
    }
    report.valid_bytes = offset;
    report.last_sequence = previous;
    report.discarded_bytes = file_size - offset;
    input.close();
    if (report.discarded_bytes > 0) {
        const auto target = quarantine_name(path_);
        if (!target) return common::Result<RecoveryReport>::failure(target.error());
        report.quarantined_tail = target.value();
        auto saved = preserve_tail(path_, offset, report.quarantined_tail);
        if (!saved) return common::Result<RecoveryReport>::failure(saved.error());
        const auto truncated = detail::durable_resize(path_, offset);
        if (!truncated) return common::Result<RecoveryReport>::failure(truncated.error());
    }
    last_sequence_.store(previous);
    const auto opened = open_append_locked();
    if (!opened) return common::Result<RecoveryReport>::failure(opened.error());
    recovered_ = true;
    return common::Result<RecoveryReport>::success(report);
}

common::Result<void> EventLog::open_append_locked() {
    std::error_code error;
    if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return common::Result<void>::failure({"LOG_DIRECTORY", error.message()});
    append_stream_.clear();
    append_stream_.open(path_, std::ios::binary | std::ios::app);
    if (!append_stream_) return common::Result<void>::failure({"LOG_OPEN", "Could not open event log for append"});
    return common::Result<void>::success();
}

common::Result<void> EventLog::close() {
    std::lock_guard lock(mutex_);
    if (!append_stream_.is_open()) {
        recovered_ = false;
        return common::Result<void>::success();
    }
    append_stream_.flush();
    if (!append_stream_) {
        append_stream_.close();
        recovered_ = false;
        return common::Result<void>::failure({"LOG_FLUSH", "Could not flush event log before close"});
    }
    const auto flushed = detail::flush_existing(path_);
    append_stream_.close();
    recovered_ = false;
    if (!flushed) return flushed;
    if (append_stream_.fail()) return common::Result<void>::failure({"LOG_CLOSE", "Could not close event log"});
    return common::Result<void>::success();
}

common::Result<void> EventLog::append(const common::EventSequence sequence, const std::string& payload) {
    std::lock_guard lock(mutex_);
    return append_locked(sequence, payload);
}

common::Result<common::EventSequence> EventLog::append_next(const std::string& payload) {
    std::lock_guard lock(mutex_);
    const auto current = last_sequence_.load();
    if (current == std::numeric_limits<common::EventSequence>::max())
        return common::Result<common::EventSequence>::failure({"LOG_SEQUENCE_EXHAUSTED", "Event log sequence space is exhausted"});
    const auto sequence = current + 1U;
    const auto written = append_locked(sequence, payload);
    if (!written) return common::Result<common::EventSequence>::failure(written.error());
    return common::Result<common::EventSequence>::success(sequence);
}

common::Result<void> EventLog::append_locked(const common::EventSequence sequence, const std::string& payload) {
    if (!recovered_ || !append_stream_.is_open()) return common::Result<void>::failure({"LOG_NOT_RECOVERED", "Recover the event log before appending"});
    if (payload.size() > max_payload_bytes_ || payload.size() > std::numeric_limits<std::uint32_t>::max()) {
        return common::Result<void>::failure({"LOG_FRAME_TOO_LARGE", "Event payload exceeds configured frame limit"});
    }
    if (sequence <= last_sequence_.load()) return common::Result<void>::failure({"LOG_SEQUENCE", "Event sequence must increase strictly"});
    std::string frame;
    frame.reserve(header_size + payload.size());
    frame.append(magic.data(), magic.size());
    write_le(frame, version);
    write_le(frame, static_cast<std::uint32_t>(payload.size()));
    write_le(frame, sequence);
    auto crc = crc32(reinterpret_cast<const std::byte*>(frame.data() + 4), 14);
    crc = crc32_extend(crc, reinterpret_cast<const std::byte*>(payload.data()), payload.size());
    write_le(frame, crc);
    frame += payload;
    if (detail::consume_storage_failure_for_testing(detail::StorageFailurePoint::PartialEventAppend)) {
        const auto partial_size = frame.size() / 2U;
        append_stream_.write(frame.data(), static_cast<std::streamsize>(partial_size));
        append_stream_.flush();
        append_stream_.close();
        recovered_ = false;
        return common::Result<void>::failure(
            {"LOG_WRITE", "Event-log append failed; recover before retrying"});
    }
    append_stream_.write(frame.data(), static_cast<std::streamsize>(frame.size()));
    append_stream_.flush();
    if (!append_stream_) {
        append_stream_.close();
        recovered_ = false;
        return common::Result<void>::failure({"LOG_WRITE", "Event-log append failed; recover before retrying"});
    }
    const auto flushed = detail::flush_existing(path_);
    if (!flushed) {
        append_stream_.close();
        recovered_ = false;
        return flushed;
    }
    last_sequence_.store(sequence);
    return common::Result<void>::success();
}

common::Result<std::vector<LogFrame>> EventLog::read_all() const {
    std::lock_guard lock(mutex_);
    if (!recovered_) return common::Result<std::vector<LogFrame>>::failure({"LOG_NOT_RECOVERED", "Recover the event log before reading"});
    std::error_code error;
    const auto file_size = std::filesystem::file_size(path_, error);
    if (error) return common::Result<std::vector<LogFrame>>::failure({"LOG_STAT", error.message()});
    std::ifstream input(path_, std::ios::binary);
    if (!input) return common::Result<std::vector<LogFrame>>::failure({"LOG_OPEN", "Could not open event log"});
    std::vector<LogFrame> frames;
    std::string header(header_size, '\0');
    std::uint64_t offset = 0;
    common::EventSequence previous = 0;
    while (offset < file_size) {
        if (file_size - offset < header_size || !read_exact(input, header.data(), header_size))
            return common::Result<std::vector<LogFrame>>::failure({"LOG_CORRUPT", "Event-log frame header is truncated"});
        bool valid_magic = true;
        for (std::size_t i = 0; i < magic.size(); ++i) valid_magic = valid_magic && header[i] == magic[i];
        const auto frame_version = read_le<std::uint16_t>(header, 4);
        const auto length = read_le<std::uint32_t>(header, 6);
        const auto sequence = read_le<std::uint64_t>(header, 10);
        const auto expected_crc = read_le<std::uint32_t>(header, 18);
        if (!valid_magic || frame_version != version || length > max_payload_bytes_ || sequence <= previous ||
            file_size - offset - header_size < length)
            return common::Result<std::vector<LogFrame>>::failure({"LOG_CORRUPT", "Event-log frame metadata is invalid"});
        std::string payload(length, '\0');
        if (length > 0 && !read_exact(input, payload.data(), length))
            return common::Result<std::vector<LogFrame>>::failure({"LOG_CORRUPT", "Unexpected end of recovered event log"});
        auto actual_crc = crc32(reinterpret_cast<const std::byte*>(header.data() + 4), 14);
        actual_crc = crc32_extend(actual_crc, reinterpret_cast<const std::byte*>(payload.data()), payload.size());
        if (actual_crc != expected_crc)
            return common::Result<std::vector<LogFrame>>::failure({"LOG_CORRUPT", "Event-log frame checksum does not match"});
        frames.push_back({sequence, std::move(payload)});
        previous = sequence;
        offset += header_size + length;
    }
    if (input.bad()) return common::Result<std::vector<LogFrame>>::failure({"LOG_READ", "Event-log read failed"});
    return common::Result<std::vector<LogFrame>>::success(std::move(frames));
}

} // namespace basalt::persistence
