#pragma once

#include <nlohmann/json.hpp>

#include <string_view>

namespace basalt::server::detail {

enum class MutationBodySchema { Order, SandboxOrder, SandboxCancel, SandboxPlay, SandboxPause, SandboxResearch, SandboxImportChunk, SandboxHistoryChunk, SandboxImportCancel, SandboxStep, Step, Reset, Benchmark };

struct MutationBodyValidation {
    nlohmann::json body{};
    const char* code{};
    const char* message{};

    [[nodiscard]] explicit operator bool() const noexcept { return code == nullptr; }
};

// Bounded-depth, duplicate-key-safe parser for untrusted imported JSON.
[[nodiscard]] MutationBodyValidation parse_json_object(std::string_view text);

// Validates an already-parsed JSON object without re-serializing or re-parsing.
[[nodiscard]] MutationBodyValidation validate_mutation_object(
    const nlohmann::json& body, MutationBodySchema schema);

// Shared by the HTTP handlers and the libFuzzer target so parser and schema
// checks run against the same production validation boundary.
[[nodiscard]] MutationBodyValidation validate_mutation_body(
    std::string_view text, MutationBodySchema schema);

} // namespace basalt::server::detail
