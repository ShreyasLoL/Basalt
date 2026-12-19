#pragma once

#include "basalt/chronos/time.hpp"
#include <array>
#include <vector>

namespace basalt::chronos {

enum class Path : std::uint8_t {
    Public, Market, Observe, Compute, Order, Service, Cancel, Report, Ack, Count
};
inline constexpr std::array<std::string_view, static_cast<std::size_t>(Path::Count)> path_names{
    "public", "market", "observe", "compute", "order", "service", "cancel", "report", "ack"
};

// SplitMix64 finalizer. The key names a logical sample, independent of the
// order in which other paths, other participants or other worlds execute.
[[nodiscard]] constexpr std::uint64_t mix(std::uint64_t x) noexcept {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
[[nodiscard]] constexpr std::uint64_t stream(std::uint64_t seed, std::uint64_t domain,
    std::uint64_t actor, std::uint64_t serial) noexcept {
    return mix(mix(mix(seed + 0x9e3779b97f4a7c15ULL * domain) ^ actor) ^ serial);
}

struct Latency {
    Delay minimum{}, maximum{};
    std::vector<Delay> empirical{};
    void validate() const {
        if (minimum > maximum || empirical.size() > 256 ||
            (!empirical.empty() && maximum.count() != 0))
            throw std::invalid_argument("invalid latency range or sample table");
    }
    [[nodiscard]] Delay draw(std::uint64_t key) const {
        validate();
        if (empirical.empty() && minimum == maximum) return minimum;
        const std::uint64_t n = empirical.empty() ?
            static_cast<std::uint64_t>(maximum.count() - minimum.count()) + 1 : empirical.size();
        // Reject the incomplete residue block before reducing modulo n.
        const auto threshold = (std::uint64_t{0} - n) % n;
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            const auto word = mix(key + 0x9e3779b97f4a7c15ULL * (attempt + 1));
            if (word >= threshold) return empirical.empty() ?
                Delay(minimum.count() + static_cast<std::int64_t>(word % n)) : empirical[word % n];
        }
        throw std::runtime_error("latency sampler rejection limit");
    }
};
struct Profile {
    std::array<Latency, path_names.size()> paths{};
    void validate() const { for (const auto& p : paths) p.validate(); }
    [[nodiscard]] Delay sample(Path path, std::uint64_t seed, std::uint64_t actor,
                               std::uint64_t serial) const {
        const auto i = static_cast<std::size_t>(path);
        return paths.at(i).draw(stream(seed, 1 + i, actor, serial));
    }
};

} // namespace basalt::chronos
