#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/server/http_server.hpp"
#include "basalt/server/research_archive.hpp"
#include "basalt/server/mcp_server.hpp"
#include "basalt/platform/platform_runner.hpp"
#include "basalt/economy/durable_world.hpp"
#include "basalt/economy/private_storage.hpp"
#include "basalt/economy/paced_world.hpp"

#include "basalt/common/config.hpp"

#include <charconv>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

bool parse_port(const std::string_view text, int& port) {
    unsigned int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < 1 || value > 65535) {
        return false;
    }
    port = static_cast<int>(value);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--print-sandbox-genesis") {
        std::cout << basalt::economy::serialize_genesis_json(basalt::economy::default_genesis()) << '\n';
        return 0;
    }
    bool mcp_stdio = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--mcp-stdio") mcp_stdio = true;
    }
    if (mcp_stdio) {
        std::optional<std::uint16_t> sandbox_port;
        for (int i = 1; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--mcp-stdio") continue;
            if (std::string_view(argv[i]) == "--mcp-sandbox-port" && i + 1 < argc && !sandbox_port) {
                int value = 0;
                if (!parse_port(argv[++i], value)) { std::cerr << "Invalid MCP Sandbox port\n"; return 2; }
                sandbox_port = static_cast<std::uint16_t>(value);
            } else {
                std::cerr << "--mcp-stdio accepts only --mcp-sandbox-port PORT\n";
                return 2;
            }
        }
        const auto data_dir = basalt::server::McpServer::resolve_data_dir();
        if (data_dir.empty()) {
            std::cerr << "BASALT MCP private data storage could not be secured; refusing to start\n";
            return 1;
        }
        basalt::server::McpServer server(data_dir / "mcp_audit.jsonl",
                                         data_dir / "mcp_killswitch.blog", {}, sandbox_port);
        return server.run_stdio(std::cin, std::cout) ? 0 : 1;
    }
    auto loaded_config = basalt::common::ConfigLoader::from_environment();
    if (!loaded_config) {
        std::cerr << "Invalid configuration: " << loaded_config.error().message << '\n';
        return 2;
    }
    basalt::common::AppConfig config = std::move(loaded_config).value();
    int port = static_cast<int>(config.port);
    bool port_set = false;
    std::optional<std::filesystem::path> sandbox_checkpoint;
    std::optional<std::filesystem::path> sandbox_genesis;
    std::optional<std::filesystem::path> additional_world_directory;
    bool sandbox_volatile = false;
    bool restore_download = false;
    std::optional<std::string> scenario;
    std::optional<std::uint64_t> sandbox_seed;
    std::optional<unsigned> warmup;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--help" || argument == "-h") {
            std::cout << "Usage: basalt_server [--port 1-65535] [--sandbox-checkpoint PATH | --sandbox-restore PATH | --sandbox-volatile] [--sandbox-world-directory PATH] [--sandbox-scenario NAME | --sandbox-genesis PATH] [--sandbox-seed UINT64] [--sandbox-warmup 0-200] | basalt_server --mcp-stdio [--mcp-sandbox-port PORT]\n"
                         "Use --sandbox-restore to resume an existing checkpoint using its embedded world identity. Subsequent commands update that file.\n"
                         "Use --print-sandbox-genesis to write the default configuration to stdout.\n"
                         "Explicit genesis cannot be combined with scenario or seed overrides.\n"
                         "By default Sandbox uses a verified private directory. Explicit checkpoint and world directory paths require trusted private directories.\n";
            return 0;
        }
        if (argument == "--port" && i + 1 < argc && !port_set) {
            if (!parse_port(argv[++i], port)) {
                std::cerr << "Invalid port number\n";
                return 2;
            }
            port_set = true;
        } else if (argument == "--sandbox-warmup" && i + 1 < argc && !warmup) {
            const std::string_view text(argv[++i]);
            unsigned steps = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), steps);
            if (error != std::errc{} || end != text.data() + text.size() || steps > 200) {
                std::cerr << "Sandbox warm-up must be between 0 and 200 steps\n";
                return 2;
            }
            warmup = steps;
        } else if (argument == "--sandbox-seed" && i + 1 < argc && !sandbox_seed) {
            const std::string_view text(argv[++i]);
            std::uint64_t value = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
                std::cerr << "Sandbox seed must be an unsigned 64-bit integer\n";
                return 2;
            }
            sandbox_seed = value;
        } else if (argument == "--sandbox-genesis" && i + 1 < argc && !sandbox_genesis) {
            sandbox_genesis = std::filesystem::path(argv[++i]);
        } else if (argument == "--sandbox-scenario" && i + 1 < argc && !scenario) {
            scenario = argv[++i];
        } else if (argument == "--sandbox-world-directory" && i + 1 < argc && !additional_world_directory) {
            additional_world_directory = std::filesystem::path(argv[++i]);
            std::error_code ec;
            if (additional_world_directory->empty() || !additional_world_directory->is_absolute() ||
                !std::filesystem::is_directory(*additional_world_directory, ec) || ec) {
                std::cerr << "Sandbox world directory requires an existing absolute private directory\n";
                return 2;
            }
        } else if (argument == "--sandbox-volatile" && !sandbox_volatile && !sandbox_checkpoint) {
            sandbox_volatile = true;
        } else if ((argument == "--sandbox-checkpoint" || argument == "--sandbox-restore") && i + 1 < argc && !sandbox_checkpoint && !sandbox_volatile) {
            restore_download = argument == "--sandbox-restore";
            sandbox_checkpoint = std::filesystem::path(argv[++i]);
            std::error_code ec;
            if (sandbox_checkpoint->empty() || sandbox_checkpoint->parent_path().empty() ||
                !std::filesystem::is_directory(sandbox_checkpoint->parent_path(), ec) || ec) {
                std::cerr << "Sandbox checkpoint requires an existing private parent directory\n";
                return 2;
            }
        } else {
            std::cerr << "Unknown or incomplete argument: " << argument << '\n';
            return 2;
        }
    }

    if (sandbox_genesis && (scenario || sandbox_seed)) {
        std::cerr << "Explicit genesis cannot be combined with scenario or seed overrides\n";
        return 2;
    }
    config.port = static_cast<std::uint32_t>(port);
    basalt::platform::PlatformRunner platform;
    const auto session = platform.run(12);
    if (!session) {
        std::cerr << "Failed to initialize the synthetic paper session: "
                  << session.error().code << ": " << session.error().message << '\n';
        return 1;
    }
    auto selected_genesis = basalt::economy::scenario_genesis(scenario.value_or("normal"));
    if (!selected_genesis) {
        std::cerr << "Unknown scenario. Choose normal, positive-sentiment, sector-shock, liquidity-contraction, high-volatility, equilibrium or steady\n";
        return 2;
    }
    auto genesis = std::move(*selected_genesis);
    if (sandbox_seed) genesis.seed = *sandbox_seed;
    std::optional<std::string> explicit_genesis;
    if (sandbox_genesis) {
        constexpr std::uintmax_t max_genesis_bytes = 4U * 1024U * 1024U;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(*sandbox_genesis, ec) || ec) {
            std::cerr << "Sandbox genesis path must be a regular file\n";
            return 2;
        }
        const auto file_size = std::filesystem::file_size(*sandbox_genesis, ec);
        if (ec || file_size > max_genesis_bytes) {
            std::cerr << (ec ? "Could not inspect Sandbox genesis file\n"
                             : "Sandbox genesis file exceeds 4 MiB limit\n");
            return 2;
        }
        std::ifstream input(*sandbox_genesis, std::ios::binary);
        if (!input) { std::cerr << "Could not read Sandbox genesis file\n"; return 2; }
        std::string contents(static_cast<std::size_t>(file_size), '\0');
        if (file_size > 0 && !input.read(contents.data(), static_cast<std::streamsize>(file_size))) {
            std::cerr << "Could not read Sandbox genesis file\n";
            return 2;
        }
        auto parsed = basalt::economy::parse_genesis_json(contents);
        if (!parsed) { std::cerr << "Invalid Sandbox genesis\n"; return 2; }
        genesis = std::move(parsed.value());
        explicit_genesis = basalt::economy::serialize_genesis_json(genesis);
    }
    std::unique_ptr<basalt::economy::SandboxRuntime> sandbox;
    basalt::economy::WarmupReport warmup_report;
    if (!sandbox_checkpoint && !sandbox_volatile) {
        const auto directory = basalt::economy::default_world_directory();
        if (!directory) { std::cerr << "Sandbox private storage could not be verified; refusing to start\n"; return 1; }
        sandbox_checkpoint = directory.value() / "sandbox-default.bcp";
        if (!additional_world_directory) additional_world_directory = directory.value();
    }
    if (sandbox_checkpoint) {
        auto opened = restore_download ? basalt::economy::DurableWorld::restore_download(*sandbox_checkpoint)
            : basalt::economy::DurableWorld::open(*sandbox_checkpoint, std::move(genesis), warmup.value_or(20), &warmup_report);
        if (!opened) {
            std::cerr << "Sandbox checkpoint could not be opened or recovered: " << opened.error().code << '\n';
            return 1;
        }
        if (explicit_genesis && basalt::economy::serialize_genesis_json(opened.value()->snapshot().genesis) != *explicit_genesis) {
            std::cerr << "Existing Sandbox belongs to a different genesis; use a new checkpoint or volatile mode\n";
            return 1;
        }
        if (scenario && opened.value()->snapshot().genesis.scenario_name != *scenario) {
            std::cerr << "Existing Sandbox belongs to a different scenario; use a new checkpoint or volatile mode\n";
            return 1;
        }
        if (sandbox_seed && opened.value()->status().seed != *sandbox_seed) {
            std::cerr << "Existing Sandbox belongs to a different seed; use a new checkpoint or volatile mode\n";
            return 1;
        }
        sandbox = std::move(opened.value());
    } else {
        auto created = basalt::economy::World::create(std::move(genesis));
        if (!created) { std::cerr << "Failed to initialize Sandbox genesis\n"; return 1; }
        auto world = std::make_unique<basalt::economy::WorldRuntime>(std::move(created.value()));
        const auto warmed = basalt::economy::warm_up(*world, warmup.value_or(20));
        if (!warmed) { std::cerr << "Sandbox warm-up failed: " << warmed.error().code << '\n'; return 1; }
        warmup_report = warmed.value();
        sandbox = std::move(world);
    }
    basalt::economy::PacedWorld paced(std::move(sandbox));
    basalt::server::ResearchArchive research_archive({});
    basalt::server::HttpServer server(config, &platform, &paced, &research_archive);
    if (additional_world_directory) {
        const auto recovered = server.enable_durable_worlds(*additional_world_directory);
        if (!recovered) { std::cerr << "Additional Sandbox worlds could not be recovered: " << recovered.error().code << '\n'; return 1; }
    }
    std::cout << "Sandbox warm-up: " << warmup_report.steps << " steps in " << warmup_report.elapsed_ms << " ms\n";
    std::cout << "Sandbox storage: " << (paced.durable() ? "checkpoint" : "volatile") << '\n';
    std::cout << "BASALT serving http://" << config.bind_address << ':' << port << "\n";
    std::cout << "Synthetic paper session: " << session.value().ticks_processed
              << " ticks, " << session.value().orders << " orders, "
              << session.value().fills << " fills, " << session.value().risk_rejections
              << " risk rejections; portfolio at /api/v1/portfolio/1\n";
    if (!server.run()) {
        std::cerr << "Failed to start HTTP server on port " << port << '\n';
        return 1;
    }
    return 0;
}
