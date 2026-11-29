#pragma once

#include "basalt/economy/world.hpp"
#include "basalt/core/types.hpp"
#include <optional>

namespace basalt::economy {

// The strategy receives its own unreserved resources and public observations only.
// It cannot inspect other participants, future events, or the exchange itself.
struct ParticipantObservation {
    std::uint64_t participant_id{};
    std::uint64_t seed{};
    std::uint64_t step{};
    std::int64_t available_cash{};
    std::uint64_t available_assets{};
    std::uint64_t total_assets{};
    Price tick_size{};
    std::optional<Price> last_trade;
    std::optional<Price> best_bid;
    std::optional<Price> best_ask;
};

struct ParticipantDecision {
    Side side;
    Price limit;
    Quantity quantity;
};

// Model 3's versioned deterministic noise stream. Genesis validation guarantees
// that the tick/reference multiplication is representable and within exchange bounds.
[[nodiscard]] inline std::optional<ParticipantDecision> decide_noise(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    std::uint64_t z = observation.seed ^ (observation.step * 0x9e3779b97f4a7c15ULL) ^ observation.participant_id;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z ^= z >> 31;
    const auto side = (z & 1) ? Side::Buy : Side::Sell;
    const auto price = observation.tick_size * static_cast<Price>(config.reference_ticks - 2 + ((z >> 1) % 5));
    if ((side == Side::Buy && (observation.available_cash < price || observation.total_assets >= config.inventory_limit)) ||
        (side == Side::Sell && observation.available_assets == 0)) return std::nullopt;
    return ParticipantDecision{side, price, 1};
}

// Value is a configured reference, not a synthetic execution or market price.
[[nodiscard]] inline std::optional<ParticipantDecision> decide_value(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    const Price reference = observation.tick_size * static_cast<Price>(config.reference_ticks);
    if (observation.best_ask && *observation.best_ask < reference &&
        observation.available_cash >= reference && observation.total_assets < config.inventory_limit)
        return ParticipantDecision{Side::Buy, reference, 1};
    if (observation.best_bid && *observation.best_bid > reference && observation.available_assets > 0)
        return ParticipantDecision{Side::Sell, reference, 1};
    return std::nullopt;
}

} // namespace basalt::economy
