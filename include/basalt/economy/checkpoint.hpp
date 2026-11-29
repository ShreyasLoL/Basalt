#pragma once
#include "basalt/economy/runtime.hpp"
#include <filesystem>

namespace basalt::economy {
// Explicit checkpoint; commands after this point are not automatically persisted.
[[nodiscard]] common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path);
[[nodiscard]] common::Result<std::unique_ptr<WorldRuntime>> load_checkpoint(const std::filesystem::path& path);
}
