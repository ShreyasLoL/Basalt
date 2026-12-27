#include "basalt/server/research_archive.hpp"
#include "basalt/server/research_import.hpp"
#include "basalt/persistence/history.hpp"
#include "../src/persistence/storage_io.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using Json = nlohmann::json;

TEST(ResearchImportTest, RejectsOutOfOrderAlteredAndCorruptChunks) {
    basalt::server::ResearchImportBuffer upload;
    const std::string bytes = "hello";
    const auto hash = basalt::persistence::HistoryStore::sha256(bytes);
    EXPECT_FALSE(upload.append("world", hash, 5, 1, "65"));
    auto first = upload.append("world", hash, 5, 0, "6865");
    ASSERT_TRUE(first); EXPECT_EQ(first.value().received, 2U); EXPECT_TRUE(first.value().completed_bytes.empty());
    EXPECT_FALSE(upload.completed("world", hash));
    EXPECT_TRUE(upload.append("world", hash, 5, 0, "6865"));
    EXPECT_FALSE(upload.append("world", hash, 5, 0, "6866"));
    EXPECT_FALSE(upload.append("world", hash, 5, 4, "6f"));
    EXPECT_FALSE(upload.append("another", hash, 5, 0, "68"));
    auto complete = upload.append("world", hash, 5, 2, "6c6c6f");
    ASSERT_TRUE(complete); EXPECT_EQ(complete.value().completed_bytes, bytes);
    const auto fetched = upload.completed("world", hash); ASSERT_TRUE(fetched); EXPECT_EQ(fetched.value(), bytes);
    EXPECT_FALSE(upload.completed("another", hash));
    upload.discard("world", hash);
    EXPECT_FALSE(upload.completed("world", hash));
    auto wrong = upload.append("world", std::string(64, '0'), 1, 0, "61");
    ASSERT_FALSE(wrong); EXPECT_EQ(wrong.error().code, "RESEARCH_IMPORT_HASH");
    EXPECT_FALSE(upload.append("world", hash, 5, 0, "GG"));
    EXPECT_FALSE(upload.append("world", hash, basalt::server::ResearchImportBuffer::max_bytes + 1, 0, "61"));
}

TEST(ResearchArchiveTest, PersistsDeduplicatesAndRejectsCorruptionWithoutOverwriting) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-research-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    const auto archive_path = dir / "research-runs-v1.json";
    std::string id;
    {
        basalt::server::ResearchArchive archive(dir);
        auto saved = archive.save("{\"result\":1}");
        ASSERT_TRUE(saved); id = saved.value();
        EXPECT_EQ(id.size(), 64U);
        auto duplicate = archive.save("{\"result\":1}");
        ASSERT_TRUE(duplicate); EXPECT_EQ(duplicate.value(), id);
        auto listed = archive.list(); ASSERT_TRUE(listed); EXPECT_EQ(listed.value().size(), 1U);
        EXPECT_FALSE(archive.load("../other"));
    }
    {
        basalt::server::ResearchArchive reopened(dir);
        const auto loaded = reopened.load(id);
        ASSERT_TRUE(loaded); EXPECT_EQ(loaded.value(), "{\"result\":1}");
        const auto temporary = dir / "research-runs-v1.json.tmp";
        { std::ofstream out(temporary); out << "existing user data"; }
        const auto blocked = reopened.save("another run");
        ASSERT_FALSE(blocked); EXPECT_EQ(blocked.error().code, "RESEARCH_ARCHIVE_TEMP");
        std::ifstream in(temporary); std::string preserved; std::getline(in, preserved);
        EXPECT_EQ(preserved, "existing user data"); in.close();
        EXPECT_TRUE(std::filesystem::remove(temporary));
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::Rename);
            const auto failed_write = reopened.save("another run");
            ASSERT_FALSE(failed_write);
        }
        const auto still_present = reopened.load(id);
        ASSERT_TRUE(still_present); EXPECT_EQ(still_present.value(), "{\"result\":1}");
        EXPECT_FALSE(std::filesystem::exists(temporary));
        const auto second = reopened.save("another run");
        ASSERT_TRUE(second);
        {
            basalt::persistence::detail::ScopedStorageFailure failure(basalt::persistence::detail::StorageFailurePoint::Rename);
            EXPECT_FALSE(reopened.remove(second.value()));
        }
        EXPECT_TRUE(reopened.load(second.value()));
        EXPECT_FALSE(std::filesystem::exists(temporary));
        EXPECT_TRUE(reopened.remove(second.value()));
        EXPECT_FALSE(reopened.load(second.value()));
        EXPECT_TRUE(reopened.load(id));
    }
    Json altered;
    { std::ifstream in(archive_path); in >> altered; }
    altered[0]["bundle"] = "tampered";
    { std::ofstream out(archive_path, std::ios::trunc); out << altered.dump(); }
    basalt::server::ResearchArchive corrupt(dir);
    const auto failed = corrupt.save("another run");
    ASSERT_FALSE(failed); EXPECT_EQ(failed.error().code, "RESEARCH_ARCHIVE_CORRUPT");
    std::ifstream in(archive_path); std::string preserved; std::getline(in, preserved);
    EXPECT_EQ(preserved, altered.dump()); in.close();
    EXPECT_TRUE(std::filesystem::remove(archive_path));
    EXPECT_TRUE(std::filesystem::remove(dir / "research-runs-v1.lock"));
    EXPECT_TRUE(std::filesystem::remove(dir));
}

TEST(ResearchArchiveTest, MaintainsSortedOrderAcrossMultipleInserts) {
    const auto dir = std::filesystem::temp_directory_path() /
        ("basalt-research-order-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    basalt::server::ResearchArchive archive(dir);
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(archive.save("{\"run\":" + std::to_string(i) + "}"));
    }
    const auto listed = archive.list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed.value().size(), 8U);
    for (std::size_t i = 1; i < listed.value().size(); ++i) {
        EXPECT_LT(listed.value()[i - 1].id, listed.value()[i].id);
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

} // namespace
