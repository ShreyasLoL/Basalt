#include "basalt/persistence/catalog.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include "basalt/persistence/event_log.hpp"
#include "basalt/persistence/history.hpp"
#include "basalt/persistence/replay.hpp"
#include "../src/persistence/storage_io.hpp"
#include "../src/persistence/exclusive_file_lock.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <atomic>

namespace basalt::persistence {
namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        path_ = std::filesystem::current_path() / "phase4-test-temp" /
                ("basalt-phase4-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path_);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    const std::filesystem::path& path() const { return path_; }
private:
    std::filesystem::path path_;
};

TEST(ExclusiveFileLock, ContentionFailsImmediatelyAndOwnerReleaseAllowsReopen) {
    TemporaryDirectory temp;
    const auto path = temp.path() / "registry.lock";
    {
        detail::ExclusiveFileLock owner(path);
        ASSERT_TRUE(owner.acquired());
        EXPECT_EQ(detail::ExclusiveFileLock(path).status(), detail::ExclusiveFileLock::Status::Unavailable);
        EXPECT_FALSE(detail::ExclusiveFileLock(path).acquired());
    }
    EXPECT_TRUE(std::filesystem::is_regular_file(path));
    EXPECT_TRUE(detail::ExclusiveFileLock(path).acquired());
}

TEST(ExclusiveFileLock, RefusesDirectoryAndLeavesExistingContentsAlone) {
    TemporaryDirectory temp;
    const auto path = temp.path() / "existing.lock";
    EXPECT_FALSE(detail::ExclusiveFileLock(temp.path()).acquired());
    { std::ofstream output(path); output << "existing"; }
    { detail::ExclusiveFileLock lock(path); ASSERT_TRUE(lock.acquired()); }
    std::string value;
    std::ifstream input(path);
    input >> value;
    EXPECT_EQ(value, "existing");
}

TEST(EventLogTest, RequiresRecoveryAndReopensAppendOnlyFrames) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "events.blog";
    EventLog log(path);
    EXPECT_EQ(log.append(1, "one").error().code, "LOG_NOT_RECOVERED");
    ASSERT_TRUE(log.recover());
    ASSERT_TRUE(log.append(1, "one"));
    ASSERT_TRUE(log.append(3, "three"));
    EXPECT_EQ(log.append(3, "duplicate").error().code, "LOG_SEQUENCE");
    ASSERT_TRUE(log.close());

    EventLog reopened(path);
    const auto report = reopened.recover();
    ASSERT_TRUE(report);
    EXPECT_EQ(report.value().valid_frames, 2U);
    EXPECT_EQ(report.value().last_sequence, 3U);
    const auto frames = reopened.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 2U);
    EXPECT_EQ(frames.value()[0], (LogFrame{1, "one"}));
    EXPECT_EQ(frames.value()[1], (LogFrame{3, "three"}));
}

TEST(EventLogTest, QuarantinesTornTailAndContinuesAtLastValidSequence) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "events.blog";
    EventLog writer(path);
    ASSERT_TRUE(writer.recover());
    ASSERT_TRUE(writer.append(1, "first"));
    ASSERT_TRUE(writer.close());
    {
        std::ofstream damaged(path, std::ios::binary | std::ios::app);
        damaged.write("BLG1\x01", 5);
    }

    EventLog recovered(path);
    const auto report = recovered.recover();
    ASSERT_TRUE(report);
    EXPECT_EQ(report.value().valid_frames, 1U);
    EXPECT_EQ(report.value().discarded_bytes, 5U);
    ASSERT_FALSE(report.value().quarantined_tail.empty());
    EXPECT_EQ(std::filesystem::file_size(report.value().quarantined_tail), 5U);
    EXPECT_EQ(std::filesystem::file_size(path), report.value().valid_bytes);
    ASSERT_TRUE(recovered.append(2, "second"));
    const auto frames = recovered.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 2U);
    EXPECT_EQ(frames.value().back().sequence, 2U);
}

TEST(EventLogTest, PartialAppendIsQuarantinedBeforeSequenceCanBeReused) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "partial-append.blog";
    EventLog log(path);
    ASSERT_TRUE(log.recover());
    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::PartialEventAppend);
        const auto interrupted = log.append_next("interrupted-frame");
        ASSERT_FALSE(interrupted);
        EXPECT_EQ(interrupted.error().code, "LOG_WRITE");
    }
    EXPECT_EQ(log.last_sequence(), 0U);

    const auto recovered = log.recover();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value().valid_frames, 0U);
    EXPECT_GT(recovered.value().discarded_bytes, 0U);
    ASSERT_FALSE(recovered.value().quarantined_tail.empty());
    EXPECT_EQ(std::filesystem::file_size(recovered.value().quarantined_tail),
              recovered.value().discarded_bytes);
    const auto retry = log.append_next("reconciled-frame");
    ASSERT_TRUE(retry);
    EXPECT_EQ(retry.value(), 1U);
    const auto frames = log.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 1U);
    EXPECT_EQ(frames.value().front(), (LogFrame{1, "reconciled-frame"}));
}

TEST(EventLogTest, FlushFailureIsReconciledBeforeReplayAndNextAppend) {
    TemporaryDirectory directory;
    EventLog log(directory.path() / "flush-failure.blog");
    ASSERT_TRUE(log.recover());
    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Flush);
        const auto uncertain = log.append_next("fill:10000:2");
        ASSERT_FALSE(uncertain);
        EXPECT_EQ(uncertain.error().code, "STORAGE_FLUSH");
    }
    EXPECT_EQ(log.last_sequence(), 0U);

    const auto recovered = log.recover();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value().last_sequence, 1U);
    EXPECT_EQ(recovered.value().valid_frames, 1U);
    const auto next = log.append_next("mark:10500");
    ASSERT_TRUE(next);
    EXPECT_EQ(next.value(), 2U);

    const auto frames = log.read_all();
    ASSERT_TRUE(frames);
    Checkpoint checkpoint{0, HistoryStore::sha256("position=0"), "position=0"};
    const auto apply = [](std::string& state, const LogFrame& frame) {
        state += "|" + frame.payload;
        return common::Result<void>::success();
    };
    const auto hash = [](const std::string_view state) { return HistoryStore::sha256(state); };
    const auto replay = replay_from_checkpoint(checkpoint, frames.value(), apply, hash);
    ASSERT_TRUE(replay);
    EXPECT_EQ(replay.value().state_blob, "position=0|fill:10000:2|mark:10500");
    EXPECT_EQ(replay.value().manifest.replayed_events, 2U);
}

TEST(EventLogTest, ResizeFailureLeavesRecoverySourceAndCanBeRetried) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "resize-failure.blog";
    EventLog writer(path);
    ASSERT_TRUE(writer.recover());
    ASSERT_TRUE(writer.append(1, "valid"));
    ASSERT_TRUE(writer.close());
    {
        std::ofstream tail(path, std::ios::binary | std::ios::app);
        tail.write("torn", 4);
        ASSERT_TRUE(tail.good());
    }
    const auto damaged_size = std::filesystem::file_size(path);

    EventLog recovery(path);
    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Resize);
        const auto failed = recovery.recover();
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, "STORAGE_RESIZE");
    }
    EXPECT_EQ(std::filesystem::file_size(path), damaged_size);
    EXPECT_TRUE(std::filesystem::exists(path.string() + ".corrupt"));

    const auto retried = recovery.recover();
    ASSERT_TRUE(retried);
    EXPECT_EQ(retried.value().last_sequence, 1U);
    EXPECT_EQ(retried.value().discarded_bytes, 4U);
    EXPECT_EQ(std::filesystem::file_size(path), retried.value().valid_bytes);
    const auto frames = recovery.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 1U);
    EXPECT_EQ(frames.value().front().payload, "valid");
}

TEST(EventLogTest, VerifiesCrcAndRecoversOnlyThePriorCompletePrefix) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "events.blog";
    EventLog writer(path);
    ASSERT_TRUE(writer.recover());
    ASSERT_TRUE(writer.append(1, "one"));
    ASSERT_TRUE(writer.append(2, "two"));
    ASSERT_TRUE(writer.close());
    {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(22 + 3 + 22 + 1, std::ios::beg);
        const char damaged = 'X';
        file.write(&damaged, 1);
    }
    EventLog recovered(path);
    const auto report = recovered.recover();
    ASSERT_TRUE(report);
    EXPECT_EQ(report.value().valid_frames, 1U);
    EXPECT_EQ(report.value().last_sequence, 1U);
    EXPECT_GT(report.value().discarded_bytes, 0U);
    EXPECT_EQ(std::filesystem::file_size(path), report.value().valid_bytes);
    const auto frames = recovered.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 1U);
    EXPECT_EQ(frames.value()[0].payload, "one");
}

TEST(EventLogTest, PersistentHandleClosesRecoversTornTailAndReopensAtValidSequence) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "persistent.blog";
    EventLog log(path);
    ASSERT_TRUE(log.recover());
    ASSERT_TRUE(log.append_next("one"));
    ASSERT_TRUE(log.append_next("two"));
    ASSERT_TRUE(log.close());
    EXPECT_EQ(log.append_next("closed").error().code, "LOG_NOT_RECOVERED");
    {
        std::ofstream damaged(path, std::ios::binary | std::ios::app);
        damaged.write("BLG1\\x01", 5);
    }
    const auto recovered = log.recover();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered.value().valid_frames, 2U);
    EXPECT_EQ(recovered.value().discarded_bytes, 5U);
    ASSERT_TRUE(log.append_next("three"));
    const auto frames = log.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 3U);
    EXPECT_EQ(frames.value().back(), (LogFrame{3, "three"}));
}

TEST(EventLogTest, ExternalRotationIsAppliedOnlyAfterCloseAndRecover) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "rotated.blog";
    EventLog log(path);
    ASSERT_TRUE(log.recover());
    ASSERT_TRUE(log.append(1, "old generation"));
    ASSERT_TRUE(log.close());
    auto archived = path;
    archived += ".1";
    std::filesystem::rename(path, archived);

    ASSERT_TRUE(log.recover());
    EXPECT_EQ(log.last_sequence(), 0U);
    ASSERT_TRUE(log.append(1, "new generation"));
    const auto frames = log.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 1U);
    EXPECT_EQ(frames.value()[0].payload, "new generation");
}

TEST(EventLogTest, RejectsOversizedPayloadAndUsesStandardCrc32) {
    const std::string sample = "123456789";
    EXPECT_EQ(EventLog::crc32(reinterpret_cast<const std::byte*>(sample.data()), sample.size()), 0xcbf43926U);
    for (std::size_t split = 0; split <= sample.size(); ++split) {
        const auto* bytes = reinterpret_cast<const std::byte*>(sample.data());
        const auto first = EventLog::crc32_extend(0, bytes, split);
        EXPECT_EQ(EventLog::crc32_extend(first, bytes + split, sample.size() - split), 0xcbf43926U);
        EXPECT_EQ(EventLog::crc32_extend(first, bytes + split, 0), first);
    }
    std::string binary;
    for (int repeat = 0; repeat < 257; ++repeat) {
        for (int byte = 0; byte < 256; ++byte) binary.push_back(static_cast<char>(byte));
    }
    const auto* binary_bytes = reinterpret_cast<const std::byte*>(binary.data());
    EXPECT_EQ(EventLog::crc32(binary_bytes, 256), 0x29058c73U);
    EXPECT_EQ(EventLog::crc32(binary_bytes, binary.size()), 0x6d4d0c00U);
    auto chunked_crc = std::uint32_t{0};
    for (std::size_t offset = 0; offset < binary.size();) {
        const auto length = std::min<std::size_t>(137, binary.size() - offset);
        chunked_crc = EventLog::crc32_extend(chunked_crc, binary_bytes + offset, length);
        offset += length;
    }
    EXPECT_EQ(chunked_crc, 0x6d4d0c00U);
    TemporaryDirectory directory;
    EventLog log(directory.path() / "events.blog", 4U);
    ASSERT_TRUE(log.recover());
    EXPECT_EQ(log.append(1, "12345").error().code, "LOG_FRAME_TOO_LARGE");
}

TEST(EventLogTest, SerializesConcurrentAppendNextWritersWithoutSequenceCollisions) {
    TemporaryDirectory directory;
    EventLog log(directory.path() / "concurrent.blog");
    ASSERT_TRUE(log.recover());
    std::atomic<std::uint32_t> failures{};
    std::vector<std::thread> writers;
    for (std::uint32_t worker = 0; worker < 4U; ++worker) {
        writers.emplace_back([worker, &log, &failures] {
            for (std::uint32_t index = 0; index < 10U; ++index) {
                const auto result = log.append_next(std::to_string(worker) + ":" + std::to_string(index));
                if (!result) failures.fetch_add(1U);
            }
        });
    }
    for (auto& writer : writers) writer.join();
    EXPECT_EQ(failures.load(), 0U);
    EXPECT_EQ(log.last_sequence(), 40U);
    const auto frames = log.read_all();
    ASSERT_TRUE(frames);
    ASSERT_EQ(frames.value().size(), 40U);
    for (std::size_t index = 0; index < frames.value().size(); ++index)
        EXPECT_EQ(frames.value()[index].sequence, index + 1U);
}

TEST(ReplayTest, CheckpointPlusLogProducesRepeatableStateAndEventManifest) {
    TemporaryDirectory directory;
    EventLog log(directory.path() / "events.blog");
    ASSERT_TRUE(log.recover());
    ASSERT_TRUE(log.append(1, "ignored-before-snapshot"));
    ASSERT_TRUE(log.append(2, "fill:10000:2"));
    ASSERT_TRUE(log.append(3, "mark:10500"));
    const auto frames = log.read_all();
    ASSERT_TRUE(frames);

    Checkpoint checkpoint{1, HistoryStore::sha256("position=0"), "position=0"};
    const auto apply = [](std::string& state, const LogFrame& frame) {
        state += "|" + frame.payload;
        return common::Result<void>::success();
    };
    const auto hash = [](const std::string_view state) { return HistoryStore::sha256(state); };
    const auto first = replay_from_checkpoint(checkpoint, frames.value(), apply, hash);
    const auto second = replay_from_checkpoint(checkpoint, frames.value(), apply, hash);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_EQ(first.value(), second.value());
    EXPECT_EQ(first.value().state_blob, "position=0|fill:10000:2|mark:10500");
    EXPECT_EQ(first.value().manifest.start_sequence, 1U);
    EXPECT_EQ(first.value().manifest.end_sequence, 3U);
    EXPECT_EQ(first.value().manifest.replayed_events, 2U);
    EXPECT_EQ(first.value().manifest.event_sha256.size(), 64U);
    EXPECT_EQ(first.value().manifest.state_sha256, HistoryStore::sha256(first.value().state_blob));

    checkpoint.state_hash = "wrong-hash";
    EXPECT_EQ(replay_from_checkpoint(checkpoint, frames.value(), apply, hash).error().code,
              "REPLAY_CHECKPOINT_HASH");
}

TEST(CheckpointTest, AtomicallyPersistsStateAndDetectsCorruption) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "state.checkpoint";
    CheckpointStore store(path);
    const auto first_save = store.save({42, "state-hash", "authoritative-state"});
    ASSERT_TRUE(first_save) << first_save.error().code << ": " << first_save.error().message;
    const auto loaded = store.load();
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.value(), (Checkpoint{42, "state-hash", "authoritative-state"}));
    const auto encoded = store.load_encoded(); ASSERT_TRUE(encoded);
    EXPECT_EQ(encoded.value().event_sequence, loaded.value().event_sequence);
    EXPECT_EQ(encoded.value().state_hash, loaded.value().state_hash);
    // CRC from the original BCP1 format, computed independently over header,
    // hash, and body; the checksum bytes themselves are excluded.
    EXPECT_EQ(encoded.value().bytes.substr(22, 4), std::string("\x45\x15\x23\xe4", 4));
    std::ifstream source(path, std::ios::binary);
    const std::string original_bytes(std::istreambuf_iterator<char>(source), {});
    EXPECT_EQ(encoded.value().bytes, original_bytes);
    source.close();

    ASSERT_TRUE(store.save({43, "next-hash", "next-state"}));
    EXPECT_EQ(store.load().value().event_sequence, 43U);
    {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(-1, std::ios::end);
        const char damaged = 'X';
        file.write(&damaged, 1);
    }
    EXPECT_EQ(store.load().error().code, "CHECKPOINT_CRC");
    EXPECT_EQ(store.load_encoded().error().code, "CHECKPOINT_CRC");
}

TEST(CheckpointTest, FragmentedReplacementPreservesBinaryPartsAndEmptySegments) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "fragmented";
    const std::string binary("a\0b\xff", 4);
    const std::array<std::string_view, 5> parts{"", "prefix", binary, "", "suffix"};
    ASSERT_TRUE(detail::atomic_replace(path, parts));
    std::ifstream file(path, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(file), {});
    EXPECT_EQ(contents, std::string("prefix") + binary + "suffix");
    file.close();
    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Write);
        ASSERT_FALSE(detail::atomic_replace(path, parts));
    }
    std::ifstream after(path, std::ios::binary);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(after), {}), contents);
}

TEST(CheckpointTest, FailedWriteAndRenameKeepPreviousCheckpointAuthoritative) {
    TemporaryDirectory directory;
    CheckpointStore store(directory.path() / "replace-failure.checkpoint");
    const Checkpoint original{42, "old-hash", "old-state"};
    const Checkpoint replacement{43, "new-hash", "new-state"};
    ASSERT_TRUE(store.save(original));

    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Write);
        const auto failed = store.save(replacement);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, "STORAGE_WRITE");
    }
    const auto after_write_failure = store.load();
    ASSERT_TRUE(after_write_failure);
    EXPECT_EQ(after_write_failure.value(), original);

    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Flush);
        const auto failed = store.save(replacement);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, "STORAGE_FLUSH");
    }
    const auto after_flush_failure = store.load();
    ASSERT_TRUE(after_flush_failure);
    EXPECT_EQ(after_flush_failure.value(), original);

    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Close);
        const auto failed = store.save(replacement);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, "STORAGE_CLOSE");
    }
    const auto after_close_failure = store.load();
    ASSERT_TRUE(after_close_failure);
    EXPECT_EQ(after_close_failure.value(), original);

    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::Rename);
        const auto failed = store.save(replacement);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, "STORAGE_RENAME");
    }
    const auto after_rename_failure = store.load();
    ASSERT_TRUE(after_rename_failure);
    EXPECT_EQ(after_rename_failure.value(), original);
    for (const auto& entry : std::filesystem::directory_iterator(directory.path()))
        EXPECT_EQ(entry.path().filename().string().find("replace-failure.checkpoint.tmp."), std::string::npos);

    ASSERT_TRUE(store.save(replacement));
    const auto after_retry = store.load();
    ASSERT_TRUE(after_retry);
    EXPECT_EQ(after_retry.value(), replacement);
}

TEST(CheckpointTest, ExistingStagingPathsCannotOverwriteUnrelatedFiles) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "world.checkpoint";
    const auto victim = directory.path() / "unrelated.txt";
    auto legacy = path; legacy += ".tmp";
    { std::ofstream output(victim, std::ios::binary); output << "keep this data"; }
    std::error_code error;
    std::filesystem::create_hard_link(victim, legacy, error);
    ASSERT_FALSE(error) << error.message();
    CheckpointStore store(path);
    const auto failed = store.save({1, "hash", "new state"});
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, "STORAGE_EXISTS");
    std::ifstream input(victim, std::ios::binary);
    EXPECT_EQ(std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>()), "keep this data");
    input.close();
    ASSERT_TRUE(std::filesystem::remove(legacy));
    auto abandoned = path; abandoned += ".tmp.0.0";
    { std::ofstream output(abandoned, std::ios::binary); output << "abandoned"; }
    ASSERT_TRUE(store.save({1, "hash", "new state"}));
    EXPECT_EQ(store.load().value().state_blob, "new state");
    std::ifstream staged(abandoned, std::ios::binary);
    EXPECT_EQ(std::string((std::istreambuf_iterator<char>(staged)), std::istreambuf_iterator<char>()), "abandoned");
}

TEST(CheckpointTest, PostReplacementSyncFailureReportsUncertainCommit) {
    TemporaryDirectory directory;
    CheckpointStore store(directory.path() / "uncertain.checkpoint");
    ASSERT_TRUE(store.save({1, "old", "original"}));
    {
        detail::ScopedStorageFailure failure(detail::StorageFailurePoint::DirectorySync);
        const auto result = store.save({2, "new", "replacement"});
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, "STORAGE_COMMIT_UNCERTAIN");
    }
    const auto observed = store.load();
    ASSERT_TRUE(observed);
    EXPECT_EQ(observed.value().event_sequence, 2U);
    EXPECT_EQ(observed.value().state_blob, "replacement");
}

TEST(CatalogTest, ReopensDeterministicTransactionalDatasetMetadata) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "catalog.json";
    DatasetRecord first{"z-last", 12, "csv-int64-ohlcv-v1", "fixture", "z-last.csv", "hash-z", 10, 20, 30, "test-only", 60};
    DatasetRecord second{"a-first", 5, "csv-int64-ohlcv-v1", "fixture", "a-first.csv", "hash-a", 1, 2, 3, "test-only", 60};
    {
        Catalog catalog(path);
        const auto opened = catalog.open();
        ASSERT_TRUE(opened) << opened.error().code << ": " << opened.error().message;
        const auto first_written = catalog.upsert_dataset(first);
        ASSERT_TRUE(first_written) << first_written.error().code << ": " << first_written.error().message;
        const auto second_written = catalog.upsert_dataset(second);
        ASSERT_TRUE(second_written) << second_written.error().code << ": " << second_written.error().message;
    }
    {
        Catalog reopened(path);
        ASSERT_TRUE(reopened.open());
        const auto records = reopened.datasets();
        ASSERT_TRUE(records);
        ASSERT_EQ(records.value().size(), 2U);
        EXPECT_EQ(records.value()[0].dataset_id, "a-first");
        EXPECT_EQ(reopened.dataset("z-last").value().value(), first);
        EXPECT_FALSE(reopened.dataset("missing").value().has_value());
    }
}

TEST(CatalogTest, BatchUpsertReadsAndRewritesOnceAndLastDuplicateWins) {
    TemporaryDirectory directory;
    Catalog catalog(directory.path() / "batch-catalog.json");
    ASSERT_TRUE(catalog.open());
    std::vector<DatasetRecord> batch;
    batch.reserve(2000);
    for (std::uint32_t i = 0; i < 2000; ++i) {
        const auto id = "dataset-" + std::to_string(i);
        batch.push_back({id, 7, "csv", "batch-test", id + ".csv", "hash-" + std::to_string(i),
                         std::nullopt, std::nullopt, static_cast<std::int64_t>(i), "test-only", 60});
    }
    ASSERT_TRUE(catalog.upsert_datasets(batch));
    auto replacement = batch[17];
    replacement.source = "replacement";
    auto duplicate = replacement;
    duplicate.path = "dataset-17-final.csv";
    const std::vector<DatasetRecord> updates{replacement, duplicate};
    ASSERT_TRUE(catalog.upsert_datasets(updates));
    const auto records = catalog.datasets();
    ASSERT_TRUE(records);
    ASSERT_EQ(records.value().size(), 2000U);
    EXPECT_EQ(catalog.dataset("dataset-17").value()->path, "dataset-17-final.csv");
    EXPECT_EQ(catalog.dataset("dataset-17").value()->source, "replacement");
    EXPECT_EQ(records.value().front().dataset_id, "dataset-0");
    EXPECT_EQ(records.value().back().dataset_id, "dataset-999");
}

TEST(CatalogTest, AppliesAndRecordsVersionZeroToOneMigration) {
    TemporaryDirectory directory;
    const auto path = directory.path() / "legacy-catalog.json";
    {
        std::ofstream file(path, std::ios::binary);
        file << R"({"schema_version":0,"datasets":[{"dataset_id":"old","format":"csv","source":"fixture","path":"old.csv","sha256":"abc","imported_at_ns":9}]})";
    }
    Catalog catalog(path);
    ASSERT_TRUE(catalog.open());
    const auto record = catalog.dataset("old");
    ASSERT_TRUE(record);
    ASSERT_TRUE(record.value());
    EXPECT_EQ(record.value()->license_tag, "unspecified");
    EXPECT_EQ(record.value()->interval_ns, 0U);
    std::ifstream migrated_file(path, std::ios::binary);
    const std::string migrated((std::istreambuf_iterator<char>(migrated_file)), {});
    EXPECT_NE(migrated.find("\"schema_version\": 1"), std::string::npos);
    EXPECT_NE(migrated.find("dataset-catalog-v1"), std::string::npos);
    EXPECT_NE(migrated.find("\"checksum\""), std::string::npos);
}

TEST(HistoryTest, ImportsVerifiesAndExportsIntegerBarsWithSha256) {
    EXPECT_EQ(HistoryStore::sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    TemporaryDirectory directory;
    const auto input = directory.path() / "source.csv";
    {
        std::ofstream file(input, std::ios::binary);
        file << "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n"
                "100,10000,11000,9000,10500,12\n"
                "200,10500,12000,10000,11500,20\n";
    }
    Catalog catalog(directory.path() / "catalog.json");
    ASSERT_TRUE(catalog.open());
    HistoryStore history(directory.path() / "history", catalog);
    const DatasetImport metadata{"fixture-1", 7, 60'000'000'000ULL, "local-test-fixture", 300, "test-only"};
    const auto imported = history.import_csv(input, metadata);
    ASSERT_TRUE(imported);
    EXPECT_EQ(imported.value().range_start_ns.value(), 100);
    EXPECT_EQ(imported.value().range_end_ns.value(), 200);
    EXPECT_EQ(imported.value().sha256.size(), 64U);
    const auto bars = history.read_bars("fixture-1");
    ASSERT_TRUE(bars);
    ASSERT_EQ(bars.value().size(), 2U);
    EXPECT_EQ(bars.value()[1].close_micro, 11500);

    const auto exported_path = directory.path() / "export.csv";
    ASSERT_TRUE(history.export_csv("fixture-1", exported_path));
    std::ifstream exported_file(exported_path, std::ios::binary);
    const std::string exported((std::istreambuf_iterator<char>(exported_file)), {});
    EXPECT_EQ(HistoryStore::sha256(exported), imported.value().sha256);

    Catalog reopened_catalog(directory.path() / "catalog.json");
    ASSERT_TRUE(reopened_catalog.open());
    HistoryStore reopened_history(directory.path() / "history", reopened_catalog);
    EXPECT_EQ(reopened_history.read_bars("fixture-1").value(), bars.value());
    {
        std::ofstream corrupt(directory.path() / "history" / imported.value().path, std::ios::binary | std::ios::app);
        corrupt << "tampered";
    }
    EXPECT_EQ(reopened_history.read_bars("fixture-1").error().code, "DATASET_HASH");
}

TEST(HistoryTest, RejectsUnorderedInvalidAndPathLikeDatasetInputs) {
    TemporaryDirectory directory;
    const auto input = directory.path() / "invalid.csv";
    {
        std::ofstream file(input);
        file << "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n"
                "2,100,90,80,85,1\n";
    }
    Catalog catalog(directory.path() / "catalog.json");
    ASSERT_TRUE(catalog.open());
    HistoryStore history(directory.path() / "history", catalog);
    EXPECT_EQ(history.import_csv(input, {"../escape", 1, 60, "fixture", 0, "test"}).error().code, "DATASET_METADATA");
    EXPECT_EQ(history.import_csv(input, {"valid-id", 1, 60, "fixture", 0, "test"}).error().code, "DATASET_OHLC");
    ASSERT_TRUE(catalog.upsert_dataset({"dotdot", 1, "csv-int64-ohlcv-v1", "fixture", "..", "hash", 1, 2, 3, "test", 60}));
    ASSERT_TRUE(catalog.upsert_dataset({"dot", 1, "csv-int64-ohlcv-v1", "fixture", ".", "hash", 1, 2, 3, "test", 60}));
    EXPECT_EQ(history.read_bars("dotdot").error().code, "DATASET_PATH");
    EXPECT_EQ(history.read_bars("dot").error().code, "DATASET_PATH");
}

TEST(HistoryTest, Sha256StreamsMultiBlockInputsAgainstKnownDigests) {
    EXPECT_EQ(HistoryStore::sha256(""),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(HistoryStore::sha256("abc"),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // 56-byte NIST vector (2 blocks due to 0x80 + 64-bit length padding boundary)
    EXPECT_EQ(HistoryStore::sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // 112-byte NIST multi-block vector
    EXPECT_EQ(HistoryStore::sha256(
                  "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu"),
              "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    // 1,000,000 'a' characters (15,625 64-byte blocks)
    EXPECT_EQ(HistoryStore::sha256(std::string(1'000'000, 'a')),
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

} // namespace
} // namespace basalt::persistence
