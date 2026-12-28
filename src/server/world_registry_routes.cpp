#include "basalt/server/http_server.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/paced_world.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include "basalt/persistence/history.hpp"
#include "../persistence/exclusive_file_lock.hpp"
#include "../persistence/storage_io.hpp"
#include "http_validation.hpp"
#include "http_wire.hpp"
#include "world_reservation.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace basalt::server {
namespace {

using json = nlohmann::json;
using http::send_json;
using http::send_v1_error;

bool valid_archive_marker(const persistence::Checkpoint& record, const std::string& id, std::string& digest) {
    digest.clear();
    if (record.state_hash == "basalt-world-archive-v1") return record.state_blob == id;
    if (record.state_hash != "basalt-world-archive-v2" || record.state_blob.size() != id.size() + 65 ||
        !record.state_blob.starts_with(id + "\n")) return false;
    digest = record.state_blob.substr(id.size() + 1);
    return std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

common::Result<std::unique_ptr<economy::DurableWorld>> open_archived_checkpoint(
    const std::filesystem::path& checkpoint, const std::string& id, std::uint64_t revision, const std::string& digest,
    std::optional<economy::CheckpointExport>* verified_export = nullptr) {
    using Result = common::Result<std::unique_ptr<economy::DurableWorld>>;
    auto restored = economy::DurableWorld::open_existing(checkpoint, id);
    if (!restored || restored.value()->status().revision != revision)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint could not be validated"});
    auto marker = checkpoint; marker += ".archived";
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(marker, ec);
    if (ec || !std::filesystem::is_regular_file(status) || std::filesystem::file_size(marker, ec) > 512 || ec)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archive marker could not be validated"});
    const auto record = persistence::CheckpointStore(marker).load();
    std::string marker_digest;
    if (!record || !valid_archive_marker(record.value(), id, marker_digest) || record.value().event_sequence != revision || marker_digest != digest)
        return Result::failure({"WORLD_ARCHIVE_INVALID", "Archive marker could not be validated"});
    if (!digest.empty() || verified_export) {
        auto exported = restored.value()->export_checkpoint();
        if (!exported) return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint could not be read"});
        if (!digest.empty() && persistence::HistoryStore::sha256(exported.value().bytes) != digest)
            return Result::failure({"WORLD_ARCHIVE_INVALID", "Archived checkpoint differs from the saved archive checksum"});
        if (verified_export) *verified_export = std::move(exported.value());
    }
    return restored;
}

bool valid_durable_world_id(const std::string& id) {
    if (id.size() < 36 || id.size() > 128 || !id.starts_with("d-") || id[34] != '-') return false;
    if (!std::all_of(id.begin() + 2, id.begin() + 34, [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    })) return false;
    return std::all_of(id.begin() + 35, id.end(), [](unsigned char ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
}

} // namespace

bool HttpServer::matches_world(const std::string& requested, const std::string& actual) const noexcept {
    return requested == actual || (!world_route_id_.empty() && requested == world_route_id_);
}

HttpServer::WorldSelection HttpServer::select_world(const std::string& route) const {
    std::lock_guard lock(worlds_mutex_);
    if (archiving_world_ids_.contains(route)) return {};
    const auto found = volatile_worlds_.find(route);
    if (found != volatile_worlds_.end()) return {found->second.get(), found->second, found->first};
    const auto durable = durable_worlds_.find(route);
    if (durable != durable_worlds_.end()) return {durable->second.get(), durable->second, durable->first};
    return {sandbox_, {}, world_route_id_};
}

common::Result<void> HttpServer::enable_durable_worlds(const std::filesystem::path& directory) {
    using Result = common::Result<void>;
    std::lock_guard lock(worlds_mutex_);
    if (directory.empty() || !durable_world_directory_.empty())
        return Result::failure({"WORLD_DIRECTORY", "Durable world directory is invalid or already configured"});
    auto registry_lock = std::make_unique<persistence::detail::ExclusiveFileLock>(directory / "basalt-world-registry.lock");
    if (registry_lock->status() == persistence::detail::ExclusiveFileLock::Status::InvalidFile)
        return Result::failure({"WORLD_REGISTRY_LOCK_PATH", "Registry lock must be a regular file without additional hard links"});
    if (!registry_lock->acquired())
        return Result::failure({"WORLD_REGISTRY_LOCKED", "Could not exclusively lock the durable world registry"});
    std::error_code ec;
    std::filesystem::directory_iterator it(directory, ec), end;
    if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not read durable world directory"});
    std::map<std::string, std::shared_ptr<economy::SandboxRuntime>> recovered;
    std::map<std::string, ArchivedWorld> archived;
    constexpr std::string_view prefix = "basalt-world-", suffix = ".bcp";
    for (; it != end; it.increment(ec)) {
        if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not enumerate durable worlds"});
        const auto encoded_name = it->path().filename().u8string();
        const std::string name(encoded_name.begin(), encoded_name.end());
        if (!name.starts_with(prefix) || !name.ends_with(suffix)) continue;
        const auto id = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
        if (!valid_durable_world_id(id) || id == world_route_id_ || (sandbox_ && id == sandbox_->status().world_id))
            return Result::failure({"WORLD_DIRECTORY", "Invalid or excessive durable world checkpoints"});
        auto marker = it->path(); marker += ".archived";
        const auto marker_status = std::filesystem::symlink_status(marker, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) return Result::failure({"WORLD_DIRECTORY", "Could not inspect world archive marker"});
        ec.clear();
        if (std::filesystem::exists(marker_status)) {
            if (!std::filesystem::is_regular_file(marker_status) || archived.size() >= 1024 || std::filesystem::file_size(marker, ec) > 512 || ec)
                return Result::failure({"WORLD_ARCHIVE_INVALID", "Invalid world archive marker"});
            auto record = persistence::CheckpointStore(marker).load();
            std::string digest;
            if (!record || !valid_archive_marker(record.value(), id, digest))
                return Result::failure({"WORLD_ARCHIVE_INVALID", "Invalid world archive marker"});
            archived.emplace(id, ArchivedWorld{record.value().event_sequence, std::move(digest)});
            continue;
        }
        if (recovered.size() >= 8) return Result::failure({"WORLD_DIRECTORY", "Invalid or excessive durable world checkpoints"});
        auto opened = economy::DurableWorld::open_existing(it->path(), id);
        if (!opened) return Result::failure(opened.error());
        recovered.emplace(id, std::make_shared<economy::PacedWorld>(std::move(opened.value())));
    }
    if (ec) return Result::failure({"WORLD_DIRECTORY", "Could not enumerate durable worlds"});
    durable_worlds_ = std::move(recovered);
    archived_worlds_ = std::move(archived);
    durable_world_directory_ = directory;
    durable_world_lock_ = std::move(registry_lock);
    return Result::success();
}

void HttpServer::register_world_registry_routes() {
    server_.Get("/api/v1/sandbox/worlds", [this](const httplib::Request&, httplib::Response& response) {
        // Additional worlds are keyed by their canonical ID. Listing them
        // needs no runtime lease, even while a checkpoint is being prepared.
        std::vector<std::pair<std::string, bool>> worlds;
        std::vector<std::string> archived;
        std::vector<std::string> legacy_archived;
        json archive_metadata = json::array();
        bool durable_creation = false;
        bool registry_uncertain = false;
        {
            std::lock_guard lock(worlds_mutex_);
            for (const auto& item : volatile_worlds_) worlds.emplace_back(item.first, false);
            for (const auto& item : durable_worlds_) worlds.emplace_back(item.first, true);
            for (const auto& item : archived_worlds_) {
                archived.push_back(item.first);
                if (item.second.checkpoint_sha256.empty()) legacy_archived.push_back(item.first);
                archive_metadata.push_back({{"world_id", item.first}, {"revision", std::to_string(item.second.revision)},
                    {"checkpoint_sha256", item.second.checkpoint_sha256.empty() ? json(nullptr) : json(item.second.checkpoint_sha256)}});
            }
            durable_creation = !durable_world_directory_.empty();
            registry_uncertain = world_registry_uncertain_;
        }
        json entries = json::array();
        if (sandbox_) {
            const auto status = sandbox_->status();
            entries.push_back({{"world_id", status.world_id}, {"world_route_id", world_route_id_},
                {"durable", status.durable}, {"default", true}});
        }
        for (const auto& [id, durable] : worlds) {
            entries.push_back({{"world_id", id}, {"world_route_id", id}, {"durable", durable}, {"default", false}});
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"instance_id", instance_id_},
            {"durable_world_creation_supported", durable_creation}, {"genesis_import_supported", true},
            {"genesis_chunk_import_supported", true},
            {"genesis_transfer_id_supported", true},
            {"scenario_presets", json::array({"normal", "positive-sentiment", "sector-shock", "liquidity-contraction", "high-volatility", "equilibrium", "steady"})},
            {"scenario_seed_supported", true},
            {"scenario_warmup_supported", true},
            {"archived_checkpoint_export_supported", true},
            {"world_registry_uncertain", registry_uncertain}, {"worlds", std::move(entries)}, {"archived_worlds", std::move(archived)},
            {"legacy_archived_worlds", std::move(legacy_archived)}, {"archived_world_metadata", std::move(archive_metadata)}});
    });
    register_world_creation_routes();
    server_.Delete(R"(/api/v1/sandbox/worlds/([^/]+))", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto id = request.matches[1].str();
        detail::WorldReservation archiving(worlds_mutex_, archiving_world_ids_);
        std::shared_ptr<economy::SandboxRuntime> removed;
        bool archived = false;
        bool uncertain = false;
        {
            std::unique_lock lock(worlds_mutex_);
            const auto found = volatile_worlds_.find(id);
            if (found != volatile_worlds_.end()) {
                // Selection leases are acquired under the same mutex.
                if (found->second.use_count() != 1) {
                    send_v1_error(response, request, 409, "WORLD_BUSY", "World is in use; try removal again after current requests finish"); return;
                }
                retired_world_ids_.insert(id);
                removed = std::move(found->second);
                volatile_worlds_.erase(found);
            } else {
                const auto durable = durable_worlds_.find(id);
                if (durable == durable_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Additional world was not found"); return; }
                if (durable->second.use_count() != 1) { send_v1_error(response, request, 409, "WORLD_BUSY", "World is in use; try removal again after current requests finish"); return; }
                if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
                if (archived_worlds_.size() + archiving_world_ids_.size() >= 1024) {
                    send_v1_error(response, request, 409, "WORLD_ARCHIVE_CAPACITY", "World archive capacity is full"); return;
                }
                if (!archiving.acquire_locked(id)) {
                    send_v1_error(response, request, 409, "WORLD_BUSY", "World is already being archived"); return;
                }
                const auto runtime = durable->second;
                const auto after_reservation = after_world_reservation_for_test_;
                lock.unlock();
                if (after_reservation) after_reservation(id);
                const auto paused = runtime->pause();
                if (!paused) { send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "World could not be paused for archiving"); return; }
                const auto status = runtime->status();
                if (status.storage_uncertain) { send_v1_error(response, request, 409, "SANDBOX_STORAGE_UNCERTAIN", "Reopen the world before archiving"); return; }
                const auto checkpoint = runtime->export_checkpoint();
                if (!checkpoint || checkpoint.value().revision != status.revision) {
                    send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "Checkpoint could not be verified for archiving"); return;
                }
                const auto digest = persistence::HistoryStore::sha256(checkpoint.value().bytes);
                // Serialize the marker commit with other registry mutations.
                lock.lock();
                if (world_registry_uncertain_) {
                    send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return;
                }
                auto marker = durable_world_directory_ / ("basalt-world-" + id + ".bcp.archived");
                std::error_code ec;
                const auto marker_status = std::filesystem::symlink_status(marker, ec);
                if ((ec && ec != std::errc::no_such_file_or_directory) || std::filesystem::exists(marker_status)) {
                    send_v1_error(response, request, 409, "WORLD_ARCHIVE_EXISTS", "World archive marker already exists or cannot be inspected"); return;
                }
                const auto written = persistence::CheckpointStore(marker).save({status.revision, "basalt-world-archive-v2", id + "\n" + digest});
                if (!written && written.error().code != "STORAGE_COMMIT_UNCERTAIN") {
                    send_v1_error(response, request, 503, "WORLD_ARCHIVE_FAILED", "World could not be archived"); return;
                }
                uncertain = !written;
                if (uncertain) world_registry_uncertain_ = true;
                archived_worlds_.emplace(id, ArchivedWorld{status.revision, digest});
                removed = std::move(durable->second);
                durable_worlds_.erase(durable);
                archived = true;
            }
        }
        if (uncertain) { send_v1_error(response, request, 503, "WORLD_ARCHIVE_UNCERTAIN", "Archive durability could not be confirmed; restart before retrying"); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"world_id", id}, {"deleted", true}, {"archived", archived}});
    });
    server_.Post(R"(/api/v1/sandbox/worlds/([^/]+)/restore)", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto validated = detail::validate_mutation_body(request.body, detail::MutationBodySchema::SandboxPause);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto id = request.matches[1].str();
        detail::WorldReservation reservation(worlds_mutex_, pending_world_ids_);
        ArchivedWorld entry;
        std::filesystem::path checkpoint;
        {
            std::lock_guard lock(worlds_mutex_);
            if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
            const auto archived = archived_worlds_.find(id);
            if (archived == archived_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Archived world was not found"); return; }
            if (archiving_world_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World archive is finishing"); return; }
            if (!reservation.acquire_locked(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World restoration is already in progress"); return; }
            if (archive_export_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "Archived checkpoint export is in progress"); return; }
            if (volatile_worlds_.size() + durable_worlds_.size() + pending_world_ids_.size() > 8) { send_v1_error(response, request, 409, "WORLD_CAPACITY", "Additional world capacity is full"); return; }
            entry = archived->second;
            checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
        }
        auto restored = open_archived_checkpoint(checkpoint, id, entry.revision, entry.checkpoint_sha256);
        if (!restored) { send_v1_error(response, request, 503, "WORLD_RESTORE_FAILED", restored.error().message); return; }
        auto paced = std::make_shared<economy::PacedWorld>(std::move(restored.value()));
        auto marker = checkpoint; marker += ".archived";
        std::error_code ec;
        if (!std::filesystem::remove(marker, ec) || ec) { send_v1_error(response, request, 503, "WORLD_RESTORE_FAILED", "Archive marker could not be removed"); return; }
        const auto synced = persistence::detail::sync_parent_directory(marker);
        {
            std::lock_guard lock(worlds_mutex_);
            archived_worlds_.erase(id);
            if (!synced || world_registry_uncertain_) { world_registry_uncertain_ = true; send_v1_error(response, request, 503, "WORLD_RESTORE_UNCERTAIN", "Restore durability could not be confirmed; restart before retrying"); return; }
            try { durable_worlds_.emplace(id, std::move(paced)); }
            catch (...) { world_registry_uncertain_ = true; throw; }
            reservation.release_locked();
        }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"world_id", id}, {"world_route_id", id}, {"instance_id", instance_id_}, {"restored", true}});
    });
}

void HttpServer::register_sandbox_export_routes() {
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/genesis\.json)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        const auto snapshot = runtime->genesis_snapshot();
        if (!matches_world(request.matches[1].str(), snapshot.genesis.world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto genesis_json = economy::serialize_genesis_json(snapshot.genesis);
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-sandbox-genesis.json");
        response.set_header("X-Basalt-Genesis-SHA256", persistence::HistoryStore::sha256(genesis_json));
        response.set_content(genesis_json, "application/json; charset=utf-8");
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/archive/checkpoint\.bcp)", [this](const httplib::Request& request, httplib::Response& response) {
        bool expected = false;
        const auto busy = checkpoint_export_busy_;
        if (!busy->compare_exchange_strong(expected, true)) {
            send_v1_error(response, request, 429, "CHECKPOINT_EXPORT_BUSY", "Another checkpoint export is in progress"); return;
        }
        const auto permit = std::shared_ptr<void>(nullptr, [busy](void*) { busy->store(false); });
        const auto id = request.matches[1].str();
        detail::WorldReservation reservation(worlds_mutex_, archive_export_ids_);
        ArchivedWorld entry;
        std::filesystem::path checkpoint;
        {
            std::lock_guard lock(worlds_mutex_);
            if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before exporting archived worlds"); return; }
            const auto archived = archived_worlds_.find(id);
            if (archived == archived_worlds_.end()) { send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Archived world was not found"); return; }
            if (archiving_world_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World archive is finishing"); return; }
            if (pending_world_ids_.contains(id)) { send_v1_error(response, request, 409, "WORLD_BUSY", "World restoration is in progress"); return; }
            entry = archived->second;
            checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
            if (!reservation.acquire_locked(id)) {
                send_v1_error(response, request, 409, "WORLD_BUSY", "Archived checkpoint export is in progress"); return;
            }
        }
        std::optional<economy::CheckpointExport> exported;
        auto world = open_archived_checkpoint(checkpoint, id, entry.revision, entry.checkpoint_sha256, &exported);
        if (!world) { send_v1_error(response, request, 503, "CHECKPOINT_EXPORT_FAILED", world.error().message); return; }
        const auto revision = exported->revision;
        const bool checksummed = !entry.checkpoint_sha256.empty();
        const auto checksum = entry.checkpoint_sha256;
        const auto bytes = std::make_shared<std::string>(std::move(exported->bytes));
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-archived-checkpoint.bcp");
        response.set_header("X-Basalt-World-Revision", std::to_string(revision));
        response.set_header("X-Basalt-Archive-Checksum", checksummed ? "verified" : "legacy-unavailable");
        if (checksummed) response.set_header("X-Basalt-Archive-SHA256", checksum);
        response.set_content_provider(bytes->size(), "application/octet-stream", [bytes, permit](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            static_cast<void>(permit);
            if (offset > bytes->size() || length > bytes->size() - offset) return false;
            return sink.write(bytes->data() + offset, length);
        });
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/checkpoint\.bcp)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        if (!runtime->checkpoint_export_supported()) {
            send_v1_error(response, request, 409, "CHECKPOINT_EXPORT_UNAVAILABLE", "This world has no exportable checkpoint"); return;
        }
        bool expected = false;
        const auto busy = checkpoint_export_busy_;
        if (!busy->compare_exchange_strong(expected, true)) {
            send_v1_error(response, request, 429, "CHECKPOINT_EXPORT_BUSY", "Another checkpoint export is in progress"); return;
        }
        const auto permit = std::shared_ptr<void>(nullptr, [busy](void*) { busy->store(false); });
        auto exported = runtime->export_checkpoint();
        if (!exported && exported.error().code == "STORAGE_COMMIT_UNCERTAIN") {
            send_v1_error(response, request, 409, "SANDBOX_STORAGE_UNCERTAIN", "Reopen the Sandbox before exporting its checkpoint"); return;
        }
        if (!exported) { send_v1_error(response, request, 503, "CHECKPOINT_EXPORT_FAILED", "Checkpoint could not be exported"); return; }
        auto bytes = std::make_shared<std::string>(std::move(exported.value().bytes));
        response.set_header("Cache-Control", "no-store");
        response.set_header("Content-Disposition", "attachment; filename=basalt-sandbox-checkpoint.bcp");
        response.set_header("X-Basalt-World-Revision", std::to_string(exported.value().revision));
        response.set_header("X-Basalt-Storage-Uncertain", exported.value().storage_uncertain ? "true" : "false");
        response.set_content_provider(bytes->size(), "application/octet-stream", [bytes, permit](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            static_cast<void>(permit);
            if (offset > bytes->size() || length > bytes->size() - offset) return false;
            return sink.write(bytes->data() + offset, length);
        });
    });
    server_.Get(R"(/api/v1/sandbox/worlds/([^/]+)/integrity)", [this](const httplib::Request& request, httplib::Response& response) {
        const auto selection = select_world(request.matches[1].str());
        auto* runtime = selection.runtime;
        if (!runtime) { send_v1_error(response, request, 503, "SANDBOX_UNAVAILABLE", "Sandbox world is not connected"); return; }
        if (!matches_world(request.matches[1].str(), runtime->status().world_id)) {
            send_v1_error(response, request, 404, "WORLD_NOT_FOUND", "Sandbox world was not found"); return;
        }
        const auto report = runtime->integrity();
        send_json(response, json{{"schema_version", 1}, {"world_id", report.world_id}, {"revision", report.revision},
            {"ledger_ok", report.ledger_ok}, {"exchange_ok", report.exchange_ok}, {"storage_uncertain", report.storage_uncertain}});
    });
}

} // namespace basalt::server
