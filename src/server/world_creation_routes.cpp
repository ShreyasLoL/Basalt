#include "basalt/server/http_server.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/paced_world.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "http_validation.hpp"
#include "http_wire.hpp"
#include "world_reservation.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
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

// The per-server buffer also serves older clients without a transfer ID.
// Its internal key must never be a valid client-supplied ID.
constexpr char legacy_genesis_transfer[] = "legacy";

bool valid_genesis_transfer_id(const json& value) {
    if (!value.is_string()) return false;
    const auto& id = value.get_ref<const std::string&>();
    return id.size() == 32 && std::all_of(id.begin(), id.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

void prune_genesis_transfers(std::map<std::string, std::chrono::steady_clock::time_point>& transfers) {
    const auto cutoff = std::chrono::steady_clock::now() - std::chrono::minutes(5);
    for (auto it = transfers.begin(); it != transfers.end();) {
        if (it->second < cutoff) it = transfers.erase(it); else ++it;
    }
}

} // namespace

void HttpServer::register_world_creation_routes() {
    server_.Post("/api/v1/sandbox/worlds/genesis-import/chunk", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto raw = detail::parse_json_object(request.body);
        if (!raw) { send_v1_error(response, request, 400, raw.code, raw.message); return; }
        std::string transfer = legacy_genesis_transfer;
        const bool identified = raw.body.contains("transfer_id");
        if (identified) {
            if (!valid_genesis_transfer_id(raw.body.at("transfer_id"))) { send_v1_error(response, request, 400, "INVALID_TRANSFER_ID", "Invalid genesis transfer ID"); return; }
            transfer = raw.body.at("transfer_id").get<std::string>(); raw.body.erase("transfer_id");
        }
        const auto validated = detail::validate_mutation_object(raw.body, detail::MutationBodySchema::SandboxImportChunk);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        const auto& body = raw.body;
        std::lock_guard lock(genesis_import_mutex_);
        prune_genesis_transfers(revoked_genesis_transfers_);
        if (identified && revoked_genesis_transfers_.contains(transfer)) { send_v1_error(response, request, 409, "GENESIS_TRANSFER_CLOSED", "Genesis transfer is closed"); return; }
        auto progress = genesis_import_.append(transfer, body.at("sha256").get_ref<const std::string&>(), body.at("total").get<std::size_t>(),
            body.at("offset").get<std::size_t>(), body.at("hex").get_ref<const std::string&>());
        if (!progress) { send_v1_error(response, request, progress.error().code == "RESEARCH_IMPORT_BUSY" ? 409 : 400, progress.error().code, progress.error().message); return; }
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"received", progress.value().received}, {"complete", !progress.value().completed_bytes.empty()}});
    });
    server_.Post("/api/v1/sandbox/worlds/genesis-import/cancel", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        auto raw = detail::parse_json_object(request.body);
        if (!raw) { send_v1_error(response, request, 400, raw.code, raw.message); return; }
        std::string transfer = legacy_genesis_transfer;
        const bool identified = raw.body.contains("transfer_id");
        if (identified) {
            if (!valid_genesis_transfer_id(raw.body.at("transfer_id"))) { send_v1_error(response, request, 400, "INVALID_TRANSFER_ID", "Invalid genesis transfer ID"); return; }
            transfer = raw.body.at("transfer_id").get<std::string>(); raw.body.erase("transfer_id");
        }
        const auto validated = detail::validate_mutation_object(raw.body, detail::MutationBodySchema::SandboxImportCancel);
        if (!validated) { send_v1_error(response, request, 400, validated.code, validated.message); return; }
        std::lock_guard lock(genesis_import_mutex_);
        prune_genesis_transfers(revoked_genesis_transfers_);
        if (identified && !revoked_genesis_transfers_.contains(transfer) && revoked_genesis_transfers_.size() >= 1024) {
            send_v1_error(response, request, 503, "GENESIS_TRANSFER_CAPACITY", "Genesis transfer cancellation capacity is full");
            return;
        }
        const auto outcome = genesis_import_.discard_checked(transfer, raw.body.at("sha256").get_ref<const std::string&>());
        // A cancellation can arrive before chunk zero. Only a known mismatch
        // should keep that transfer ID open for the active uploader.
        if (identified && outcome != ResearchImportBuffer::DiscardResult::HashMismatch) {
            revoked_genesis_transfers_[transfer] = std::chrono::steady_clock::now();
        }
        const bool discarded = outcome == ResearchImportBuffer::DiscardResult::Discarded;
        response.set_header("Cache-Control", "no-store");
        send_json(response, json{{"schema_version", 1}, {"discarded", discarded}});
    });
    server_.Post("/api/v1/sandbox/worlds", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        const auto parsed = detail::parse_json_object(request.body);
        const bool has_genesis = parsed && parsed.body.contains("genesis");
        const bool has_upload = parsed && parsed.body.contains("genesis_upload_sha256");
        const bool has_transfer = parsed && parsed.body.contains("genesis_transfer_id");
        const bool has_scenario = parsed && parsed.body.contains("scenario");
        const bool has_seed = parsed && parsed.body.contains("seed");
        const bool has_warmup = parsed && parsed.body.contains("warmup_steps");
        if (!parsed || parsed.body.size() < 2 || parsed.body.size() > 6 || !parsed.body.contains("storage") ||
            (parsed.body.at("storage") != "VOLATILE" && parsed.body.at("storage") != "DURABLE") ||
            static_cast<unsigned>(has_genesis) + static_cast<unsigned>(has_scenario) + static_cast<unsigned>(has_upload) != 1 ||
            (has_genesis && !parsed.body.at("genesis").is_object()) ||
            (has_upload && (!parsed.body.at("genesis_upload_sha256").is_string() || !parsed.body.contains("name"))) ||
            (has_transfer && (!has_upload || !valid_genesis_transfer_id(parsed.body.at("genesis_transfer_id")))) ||
            (has_scenario && (!parsed.body.at("scenario").is_string() || !parsed.body.contains("name"))) ||
            (parsed.body.size() >= 3 && !parsed.body.contains("name")) ||
            (has_seed && (!has_scenario || !parsed.body.at("seed").is_string())) ||
            (has_warmup && !has_scenario) ||
            parsed.body.size() != 1U + static_cast<std::size_t>(has_genesis) + static_cast<std::size_t>(has_scenario) + static_cast<std::size_t>(has_upload) +
                static_cast<std::size_t>(parsed.body.contains("name")) + static_cast<std::size_t>(has_seed) + static_cast<std::size_t>(has_warmup) + static_cast<std::size_t>(has_transfer)) {
            send_v1_error(response, request, 400, "INVALID_ARGUMENT", "Provide storage and either a genesis object or a named scenario"); return;
        }
        unsigned warmup_steps = 0;
        if (has_warmup) {
            const auto& value = parsed.body.at("warmup_steps");
            if (!value.is_number_integer() || (value.is_number_unsigned() ? value.get<std::uint64_t>() > 200 :
                value.get<std::int64_t>() < 0 || value.get<std::int64_t>() > 200)) {
                send_v1_error(response, request, 400, "INVALID_WARMUP", "Warm-up steps must be a whole number from 0 through 200"); return;
            }
            warmup_steps = value.get<unsigned>();
        }
        const bool durable = parsed.body.at("storage") == "DURABLE";
        std::optional<economy::GenesisConfig> direct_genesis;
        json genesis_body;
        if (has_scenario) {
            auto preset = economy::scenario_genesis(parsed.body.at("scenario").get_ref<const std::string&>());
            if (!preset) { send_v1_error(response, request, 400, "INVALID_SCENARIO", "Unknown Sandbox scenario"); return; }
            if (has_seed) {
                const auto& seed = parsed.body.at("seed").get_ref<const std::string&>();
                std::uint64_t value = 0;
                const auto [end, error] = std::from_chars(seed.data(), seed.data() + seed.size(), value);
                if (seed.empty() || seed.size() > 20 || error != std::errc{} || end != seed.data() + seed.size()) {
                    send_v1_error(response, request, 400, "INVALID_SEED", "Scenario seed must be an unsigned 64-bit decimal integer"); return;
                }
                preset->seed = value;
            }
            direct_genesis = std::move(*preset);
        } else if (has_upload) {
            const auto& hash = parsed.body.at("genesis_upload_sha256").get_ref<const std::string&>();
            std::string upload_bytes;
            {
                std::lock_guard lock(genesis_import_mutex_);
                prune_genesis_transfers(revoked_genesis_transfers_);
                const auto transfer = has_transfer ? parsed.body.at("genesis_transfer_id").get<std::string>() : legacy_genesis_transfer;
                if (has_transfer && revoked_genesis_transfers_.contains(transfer)) { send_v1_error(response, request, 409, "GENESIS_TRANSFER_CLOSED", "Genesis transfer is closed"); return; }
                if (has_transfer && revoked_genesis_transfers_.size() >= 1024) { send_v1_error(response, request, 503, "GENESIS_TRANSFER_CAPACITY", "Genesis transfer capacity is full"); return; }
                auto upload = genesis_import_.completed(transfer, hash);
                if (!upload) { send_v1_error(response, request, 409, upload.error().code, upload.error().message); return; }
                upload_bytes = std::move(upload.value());
                if (has_transfer) {
                    revoked_genesis_transfers_[transfer] = std::chrono::steady_clock::now();
                    genesis_import_.discard(transfer, hash);
                }
            }
            auto uploaded_json = detail::parse_json_object(upload_bytes);
            if (!uploaded_json) { send_v1_error(response, request, 400, uploaded_json.code, uploaded_json.message); return; }
            genesis_body = std::move(uploaded_json.body);
        } else genesis_body = parsed.body.at("genesis");
        if (parsed.body.contains("name")) {
            if (!parsed.body.at("name").is_string()) { send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World name must be URL-safe"); return; }
            const auto& name = parsed.body.at("name").get_ref<const std::string&>();
            if (name.empty() || name.size() > 32 || !std::all_of(name.begin(), name.end(), [](unsigned char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
            })) { send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World name must be URL-safe and at most 32 characters"); return; }
            const auto world_id = std::string(durable ? "d-" : "v-") + instance_id_ + "-" + name;
            if (direct_genesis) direct_genesis->world_id = world_id;
            else genesis_body["world_id"] = world_id;
        }
        auto genesis = direct_genesis
            ? common::Result<economy::GenesisConfig>::success(std::move(*direct_genesis))
            : economy::parse_genesis_json(genesis_body.dump());
        if (!genesis) { send_v1_error(response, request, 400, genesis.error().code, genesis.error().message); return; }
        if (genesis.value().tick_size > MAX_ORDER_PRICE || std::any_of(genesis.value().additional_instruments.begin(), genesis.value().additional_instruments.end(),
            [](const auto& instrument) { return instrument.tick_size > MAX_ORDER_PRICE; })) {
            send_v1_error(response, request, 400, "INVALID_TICK_SIZE", "A price increment cannot exceed the maximum order price"); return;
        }
        const auto id = genesis.value().world_id;
        const auto prefix = std::string(durable ? "d-" : "v-") + instance_id_ + "-";
        if (id.size() <= prefix.size() || id.size() > 128 || !id.starts_with(prefix) ||
            !std::all_of(id.begin() + static_cast<std::ptrdiff_t>(prefix.size()), id.end(), [](unsigned char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
            })) {
            send_v1_error(response, request, 400, "INVALID_WORLD_ID", "World IDs must use the current instance prefix and a URL-safe suffix"); return;
        }
        auto created = economy::World::create(std::move(genesis.value()));
        if (!created) { send_v1_error(response, request, 400, created.error().code, created.error().message); return; }
        economy::WarmupReport warmup_report;
        std::filesystem::path checkpoint;
        detail::WorldReservation reservation(worlds_mutex_, pending_world_ids_);
        std::function<void(const std::string&)> after_reservation;
        {
            std::lock_guard lock(worlds_mutex_);
            if (volatile_worlds_.contains(id) || durable_worlds_.contains(id) || archived_worlds_.contains(id) || pending_world_ids_.contains(id) || retired_world_ids_.contains(id) || id == world_route_id_ ||
                (sandbox_ && id == sandbox_->status().world_id)) {
                send_v1_error(response, request, 409, "WORLD_EXISTS", "World ID is already in use or retired"); return;
            }
            if (volatile_worlds_.size() + durable_worlds_.size() + pending_world_ids_.size() >= 8 || retired_world_ids_.size() + volatile_worlds_.size() + pending_world_ids_.size() >= 1024) {
                send_v1_error(response, request, 409, "WORLD_CAPACITY", "Additional world capacity is full"); return;
            }
            if (durable) {
                if (world_registry_uncertain_) { send_v1_error(response, request, 409, "WORLD_REGISTRY_UNCERTAIN", "Restart before changing durable worlds"); return; }
                if (durable_world_directory_.empty()) {
                    send_v1_error(response, request, 409, "DURABLE_WORLDS_UNAVAILABLE", "Durable world storage is not configured"); return;
                }
                checkpoint = durable_world_directory_ / ("basalt-world-" + id + ".bcp");
                auto marker = checkpoint; marker += ".archived";
                std::error_code ec;
                const auto marker_status = std::filesystem::symlink_status(marker, ec);
                if ((ec && ec != std::errc::no_such_file_or_directory) || std::filesystem::exists(marker_status)) {
                    send_v1_error(response, request, 409, "WORLD_EXISTS", "World archive marker already exists or cannot be inspected"); return;
                }
            }
            after_reservation = after_world_reservation_for_test_;
            if (!reservation.acquire_locked(id)) {
                send_v1_error(response, request, 409, "WORLD_EXISTS", "World creation is already in progress"); return;
            }
        }
        // Reserve identity and capacity under the registry lock, then run the
        // bounded initialization without blocking reads or commands in other worlds.
        if (after_reservation) after_reservation(id);
        std::unique_ptr<economy::SandboxRuntime> initialized;
        if (durable) {
            try {
                auto opened = economy::DurableWorld::create_new(checkpoint, created.value().genesis(), warmup_steps, &warmup_report);
                if (!opened) {
                    if (opened.error().code == "STORAGE_COMMIT_UNCERTAIN") { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; }
                    send_v1_error(response, request, opened.error().code == "WORLD_EXISTS" ? 409 : 503, opened.error().code, opened.error().message); return;
                }
                initialized = std::move(opened.value());
            } catch (...) { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; throw; }
        } else {
            auto runtime = std::make_unique<economy::WorldRuntime>(std::move(created.value()));
            const auto warmed = economy::warm_up(*runtime, warmup_steps);
            if (!warmed) { send_v1_error(response, request, 422, warmed.error().code, warmed.error().message); return; }
            warmup_report = warmed.value();
            initialized = std::move(runtime);
        }
        std::shared_ptr<economy::SandboxRuntime> paced;
        try { paced = std::make_shared<economy::PacedWorld>(std::move(initialized)); }
        catch (...) {
            if (durable) { std::lock_guard lock(worlds_mutex_); world_registry_uncertain_ = true; }
            throw;
        }
        {
            std::lock_guard lock(worlds_mutex_);
            if (durable && world_registry_uncertain_) {
                send_v1_error(response, request, 503, "WORLD_REGISTRY_UNCERTAIN", "World creation completed but registry recovery is required; restart before retrying"); return;
            }
            try {
                if (durable) durable_worlds_.emplace(id, std::move(paced));
                else volatile_worlds_.emplace(id, std::move(paced));
            } catch (...) { if (durable) world_registry_uncertain_ = true; throw; }
            reservation.release_locked();
        }
        response.set_header("Cache-Control", "no-store");
        if (has_upload && !has_transfer) {
            std::lock_guard lock(genesis_import_mutex_);
            genesis_import_.discard(legacy_genesis_transfer, parsed.body.at("genesis_upload_sha256").get<std::string>());
        }
        send_json(response, json{{"schema_version", 1}, {"environment", "SANDBOX"}, {"world_id", id},
            {"world_route_id", id}, {"instance_id", instance_id_}, {"durable", durable}, {"revision", warmup_steps},
            {"warmup_steps", warmup_report.steps}, {"warmup_elapsed_ms", warmup_report.elapsed_ms}}, 201);
    });
}

} // namespace basalt::server
