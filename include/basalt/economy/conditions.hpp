#pragma once

#include "basalt/economy/world.hpp"

namespace basalt::economy {

enum class Cause { Ordinary, DemandSlump, InputOutage, Expansion };
struct Conditions {
    Cause cause{};
    std::uint64_t company_id{}; // zero means the whole economy
    std::uint64_t start{}, duration{};
    friend bool operator==(const Conditions&, const Conditions&) = default;
};

// Counter-based stream. Every six periods a new block can begin. Ordinary
// periods between events restore normal inputs, never historical balances.
[[nodiscard]] inline Conditions conditions(const GenesisConfig& g, std::uint64_t period) {
    const auto& firms = g.economy.firms;
    if (!period || firms.empty() || g.scenario_name == "steady") return {};
    const auto block = (period - 1) / 6;
    auto z = g.seed + (block + 1) * 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z ^= z >> 31;
    const auto start = block * 6 + 2 + z % 2;
    const auto duration = 2 + (z >> 1) % 2;
    if (period < start || period - start >= duration) return {};
    const auto kind = (block + g.seed % 3) % 3;
    if (kind == 0) return {Cause::DemandSlump, 0, start, duration};
    if (kind == 1) {
        // Interrupt an actual input relationship when the scenario has one.
        for (std::size_t i = 0; i < firms.size(); ++i) {
            const auto& f = firms[((z >> 3) + i) % firms.size()];
            if (f.supplier) return {Cause::InputOutage, f.supplier, start, duration};
        }
        return {Cause::InputOutage, firms.front().company_id, start, duration};
    }
    return {Cause::Expansion, firms[(z >> 4) % firms.size()].company_id, start, duration};
}

} // namespace basalt::economy
