#pragma once
#include "basalt/economy/runtime.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include <filesystem>
#include <string>
#include <string_view>

namespace basalt::economy {
[[nodiscard]] std::string serialize_genesis_json(const GenesisConfig& config);
[[nodiscard]] common::Result<GenesisConfig> parse_genesis_json(std::string_view text);
// Intermediate ownership-image codec. This is not a complete world checkpoint.
[[nodiscard]] common::Result<std::string> serialize_ownership_state_json(const WorldState& state);
[[nodiscard]] common::Result<WorldState> parse_ownership_state_json(std::string_view text);
// Intermediate matching-engine codec, separate from the checkpoint format.
[[nodiscard]] common::Result<std::string> serialize_engine_state_json(const MultiInstrumentState& state);
[[nodiscard]] common::Result<MultiInstrumentState> parse_engine_state_json(std::string_view text);
[[nodiscard]] common::Result<std::string> serialize_exchange_state_json(const ExchangeState& state);
[[nodiscard]] common::Result<ExchangeState> parse_exchange_state_json(std::string_view text);
[[nodiscard]] common::Result<std::string> serialize_runtime_state_json(const RuntimeStateImage& state);
[[nodiscard]] common::Result<RuntimeStateImage> parse_runtime_state_json(std::string_view text);
// Reuses the encoding of an immutable runtime base. Callers must serialize access.
class CheckpointWriteCache {
    std::weak_ptr<const RuntimeStateImage> base_;
    std::string encoded_;
public:
    [[nodiscard]] common::Result<persistence::Checkpoint> build(const WorldJournal& journal);
};
// Explicit checkpoint; commands after this point are not automatically persisted.
[[nodiscard]] common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path);
[[nodiscard]] common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path, CheckpointWriteCache& cache);
[[nodiscard]] common::Result<std::unique_ptr<WorldRuntime>> load_checkpoint(const std::filesystem::path& path);
}
