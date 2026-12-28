#include "../src/server/world_reservation.hpp"

#include <gtest/gtest.h>

#include <mutex>
#include <set>
#include <string>

namespace {

using basalt::server::detail::WorldReservation;

TEST(WorldReservation, PublishedRequestCannotReleaseANewerClaim) {
    std::mutex mutex;
    std::set<std::string> pending;
    WorldReservation next(mutex, pending);
    {
        WorldReservation first(mutex, pending);
        std::lock_guard lock(mutex);
        ASSERT_TRUE(first.acquire_locked("world"));
        first.release_locked();
        ASSERT_TRUE(next.acquire_locked("world"));
    }
    EXPECT_TRUE(pending.contains("world"));
}

TEST(WorldReservation, FailedDuplicateAndEarlyReturnReleaseOnlyOwnedEntries) {
    std::mutex mutex;
    std::set<std::string> pending{"busy"};
    {
        WorldReservation duplicate(mutex, pending);
        WorldReservation other(mutex, pending);
        std::lock_guard lock(mutex);
        EXPECT_FALSE(duplicate.acquire_locked("busy"));
        EXPECT_TRUE(other.acquire_locked("other"));
        EXPECT_FALSE(other.acquire_locked("extra"));
    }
    EXPECT_EQ(pending, std::set<std::string>{"busy"});
}

} // namespace
