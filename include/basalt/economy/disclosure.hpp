#pragma once

#include "basalt/economy/operations.hpp"
#include <optional>

namespace basalt::economy {

// A decision may use the current executable quotes but its earnings signal
// must already have been published, received and processed at this step.
struct EarningsSignal {
    std::uint64_t period{}, published_step{}, samples{};
    std::int64_t mean_profit{};
    bool failed{};
};

[[nodiscard]] inline std::optional<EarningsSignal> earnings_at(
    const GenesisConfig& g, const Operations& records, const ParticipantConfig& p, std::uint64_t step) {
    const auto& m = p.mandate;
    if (!m.reports || g.version != 7) return std::nullopt;
    const auto instrument = p.instrument_id ? p.instrument_id : g.instrument_id;
    std::size_t index = 0;
    while (index < g.companies.size() && g.companies[index].instrument_id != instrument) ++index;
    if (index == g.companies.size()) return std::nullopt;
    EarningsSignal signal;
    for (auto it = records.reports.rbegin(); it != records.reports.rend() && signal.samples < m.horizon; ++it) {
        const auto& row = it->at(index);
        const auto published = row.period * g.economy.period_steps + g.economy.publication_steps;
        if (published + m.feed_steps + m.decision_steps > step) continue;
        if (!signal.samples) {
            signal.period = row.period;
            signal.published_step = published;
            signal.failed = row.failed;
        }
        ++signal.samples;
        signal.mean_profit += row.profit;
    }
    if (!signal.samples) return std::nullopt;
    signal.mean_profit /= static_cast<std::int64_t>(signal.samples);
    return signal;
}

} // namespace basalt::economy
