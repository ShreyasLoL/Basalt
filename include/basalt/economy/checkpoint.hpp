#pragma once
#include "basalt/economy/runtime.hpp"
#include <filesystem>
#include <string>
#include <string_view>

namespace basalt::economy {
[[nodiscard]] std::string serialize_genesis_json(const GenesisConfig& config);
[[nodiscard]] common::Result<GenesisConfig> parse_genesis_json(std::string_view text);
// Explicit checkpoint; commands after this point are not automatically persisted.
[[nodiscard]] common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path);
[[nodiscard]] common::Result<std::unique_ptr<WorldRuntime>> load_checkpoint(const std::filesystem::path& path);
}
