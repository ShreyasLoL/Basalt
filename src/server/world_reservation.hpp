#pragma once

#include <mutex>
#include <set>
#include <string>

namespace basalt::server::detail {

// Each request owns at most one entry. Acquire and publish under the registry
// mutex, then let the destructor roll back early returns outside the lock.
class WorldReservation {
public:
    WorldReservation(std::mutex& mutex, std::set<std::string>& entries)
        : mutex_(mutex), entries_(entries) {}
    WorldReservation(const WorldReservation&) = delete;
    WorldReservation& operator=(const WorldReservation&) = delete;

    [[nodiscard]] bool acquire_locked(const std::string& id) {
        if (active_) return false;
        const auto [entry, inserted] = entries_.insert(id);
        if (inserted) {
            position_ = entry;
            active_ = true;
        }
        return inserted;
    }

    void release_locked() {
        if (!active_) return;
        entries_.erase(position_);
        active_ = false;
    }

    ~WorldReservation() {
        if (!active_) return;
        std::lock_guard lock(mutex_);
        release_locked();
    }

private:
    std::mutex& mutex_;
    std::set<std::string>& entries_;
    std::set<std::string>::iterator position_{};
    bool active_{};
};

} // namespace basalt::server::detail
