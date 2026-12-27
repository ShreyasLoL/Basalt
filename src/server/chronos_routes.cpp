#include "basalt/server/http_server.hpp"

#include "chronos_inspection.hpp"
#include "chronos_path.hpp"
#include "chronos_lookup.hpp"
#include "http_wire.hpp"

#include <chrono>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>

namespace basalt::server {

using json = nlohmann::json;
using http::send_json;
using http::send_v1_error;

void HttpServer::register_chronos_routes() {
    server_.Post("/api/v1/research/chronos/run", [this](const httplib::Request& request, httplib::Response& response) {
        if (!guard_request(request, response)) return;
        response.set_header("Cache-Control", "no-store");
        using Clock = std::chrono::steady_clock;
        std::unique_lock lease(chronos_mutex_, std::try_to_lock);
        if (!lease.owns_lock()) {
            send_v1_error(response, request, 409, "CHRONOS_BUSY", "Another Chronos run is active. Retry when it finishes.");
            return;
        }
        const auto start = Clock::now();
        while (!chronos_requests_.empty() && chronos_requests_.front() <= start - std::chrono::minutes(1))
            chronos_requests_.pop_front();
        if (chronos_requests_.size() >= 60) {
            response.set_header("Retry-After", "60");
            send_v1_error(response, request, 429, "CHRONOS_RATE", "Please wait a minute before running Chronos again.");
            return;
        }
        struct Interrupted {};
        try {
            using namespace chronos::protocol;
            auto spec = decode(request.body);
            const auto& source = spec.contains("resume") ? spec.at("resume") : spec;
            const auto& config = source.at("config");
            const auto skip = spec.contains("trace_skip") ? number(spec.at("trace_skip"), 100000) : 0;
            spec.erase("trace_skip");
            const auto pause = spec.contains("pause_on") ? spec.at("pause_on").get<std::string>() : "";
            spec.erase("pause_on");
            const auto actor = spec.contains("track_actor") ? number(spec.at("track_actor"),256) : 0;
            spec.erase("track_actor");
            std::optional<detail::ChronosLookup> lookup;
            if (spec.contains("lookup")) {
                if (spec.contains("resume") || !pause.empty())
                    throw std::invalid_argument("lookup requires an uninterrupted replay");
                lookup.emplace(spec.at("lookup"));
                spec.erase("lookup");
            }
            const auto sample_count = spec.contains("max_events") ? number(spec.at("max_events"),2000000) : 100000;
            if (actor && (spec.contains("resume") ||
                actor > (config.contains("population") ? number(config.at("population")) : 96)))
                throw std::invalid_argument("invalid tracked actor");
            if (!pause.empty() && pause != "trade" && pause != "reject" && pause != "wait" &&
                pause != "close" && pause != "decide" && pause != "drop")
                throw std::invalid_argument("unsupported breakpoint");
            if (config.dump().size() > 48 * 1024 ||
                (config.contains("population") && number(config.at("population")) > 256) ||
                (config.contains("commands") && config.at("commands").size() > 256) ||
                (config.contains("capacity") && number(config.at("capacity")) > 100000) ||
                (spec.contains("trace_limit") && number(spec.at("trace_limit")) > 1024)) {
                send_v1_error(response, request, 422, "CHRONOS_LIMIT",
                    "Desktop limits are 256 traders, 256 commands, 100000 pending events, 1024 trace rows and 48 KiB of configuration.");
                return;
            }
            for (auto seed : {"economy_seed", "strategy_seed", "latency_seed", "tie_seed"})
                if (config.contains(seed)) (void)number(config.at(seed), 9007199254740991ULL);
            chronos_requests_.push_back(start);
            detail::ActorPath path(actor,sample_count);
            RunLimits limits{100000, [&] {
                if (Clock::now() - start >= std::chrono::seconds(20) || request.is_connection_closed())
                    throw Interrupted{};
            }, [&](const chronos::Simulation& s) {
                if (actor) path.sample(s,true);
                return detail::inspect_chronos(s);
            }, skip, detail::breakpoint(pause)};
            if (actor) limits.sample = [&](const chronos::Simulation& s) { path.sample(s); };
            if (lookup) limits.pause = [&](const chronos::Simulation& s, const Json& row) {
                lookup->observe(s.calendar().revision().value,row);
                return false;
            };
            auto result = chronos::protocol::run(spec, limits);
            if (actor) result["inspection"]["path"] = path.take();
            if (lookup) result["inspection"]["lookup"] = lookup->take();
            detail::stringify_large_ids(result.at("trace"));
            detail::stringify_large_ids(result.at("inspection"));
            send_json(response, result);
        } catch (const Interrupted&) {
            send_v1_error(response, request, 408, "CHRONOS_STOP", "Run interrupted. Try fewer events or a smaller population.");
        } catch (const json::exception&) {
            send_v1_error(response, request, 400, "CHRONOS_JSON", "Invalid Chronos JSON. Check required fields and their types.");
        } catch (const std::bad_alloc&) {
            send_v1_error(response, request, 503, "CHRONOS_MEMORY", "Insufficient resources for this run.");
        } catch (const std::exception&) {
            send_v1_error(response, request, 422, "CHRONOS_INVALID",
                "Unable to run Chronos. Check the configuration, checkpoint integrity, time range and event budgets.");
        }
    });
}

} // namespace basalt::server
