#pragma once
#include "basalt/common/types.hpp"
#include <filesystem>
namespace basalt::economy {
// Creates only the dedicated child, or verifies an existing child without modifying it.
[[nodiscard]] common::Result<std::filesystem::path> private_world_directory(const std::filesystem::path& parent);
[[nodiscard]] common::Result<std::filesystem::path> default_world_directory();
}
