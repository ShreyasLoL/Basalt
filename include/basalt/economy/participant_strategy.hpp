#pragma once

#include "basalt/economy/world.hpp"
#include "basalt/core/types.hpp"
#include "basalt/economy/fees.hpp"
#include <optional>
#include <array>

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
    std::optional<Price> previous_trade{};
    std::uint32_t buyer_fee_bps{};
    std::uint64_t pending_buy_assets{};
};

[[nodiscard]] inline bool has_inventory_room(const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    return observation.total_assets < config.inventory_limit &&
        observation.pending_buy_assets < config.inventory_limit - observation.total_assets;
}

[[nodiscard]] inline bool can_fund_buy(const ParticipantObservation& observation, Price price) noexcept {
    const auto unit = buyer_reservation_per_unit(price, observation.buyer_fee_bps);
    return unit && observation.available_cash >= unit.value();
}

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
    if ((side == Side::Buy && (!can_fund_buy(observation, price) || !has_inventory_room(config, observation))) ||
        (side == Side::Sell && observation.available_assets == 0)) return std::nullopt;
    return ParticipantDecision{side, price, 1};
}

// Value is a configured reference, not a synthetic execution or market price.
[[nodiscard]] inline std::optional<ParticipantDecision> decide_value(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    const Price reference = observation.tick_size * static_cast<Price>(config.reference_ticks);
    if (observation.best_ask && *observation.best_ask < reference &&
        can_fund_buy(observation, reference) && has_inventory_room(config, observation))
        return ParticipantDecision{Side::Buy, reference, 1};
    if (observation.best_bid && *observation.best_bid > reference && observation.available_assets > 0)
        return ParticipantDecision{Side::Sell, reference, 1};
    return std::nullopt;
}

// Both strategies observe only completed executions and currently visible quotes.
[[nodiscard]] inline std::optional<ParticipantDecision> decide_momentum(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    if (!observation.last_trade || !observation.previous_trade) return std::nullopt;
    if (*observation.last_trade > *observation.previous_trade && observation.best_ask &&
        can_fund_buy(observation, *observation.best_ask) && has_inventory_room(config, observation))
        return ParticipantDecision{Side::Buy, *observation.best_ask, 1};
    if (*observation.last_trade < *observation.previous_trade && observation.best_bid && observation.available_assets > 0)
        return ParticipantDecision{Side::Sell, *observation.best_bid, 1};
    return std::nullopt;
}

[[nodiscard]] inline std::optional<ParticipantDecision> decide_mean_reversion(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    if (!observation.last_trade) return std::nullopt;
    const Price reference = observation.tick_size * static_cast<Price>(config.reference_ticks);
    if (*observation.last_trade < reference && observation.best_ask && *observation.best_ask <= reference &&
        can_fund_buy(observation, *observation.best_ask) && has_inventory_room(config, observation))
        return ParticipantDecision{Side::Buy, *observation.best_ask, 1};
    if (*observation.last_trade > reference && observation.best_bid && *observation.best_bid >= reference &&
        observation.available_assets > 0)
        return ParticipantDecision{Side::Sell, *observation.best_bid, 1};
    return std::nullopt;
}

// Execute at most one unit against a visible quote within a reference-based
// price guard. Side selection is an independent deterministic demand stream.
[[nodiscard]] inline std::optional<ParticipantDecision> decide_liquidity_taker(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    std::uint64_t z = observation.seed ^ observation.participant_id ^
        (observation.step * 0x9e3779b97f4a7c15ULL) ^ 0x6a09e667f3bcc909ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z ^= z >> 31;
    const Price low = observation.tick_size * static_cast<Price>(config.reference_ticks - 2);
    const Price high = observation.tick_size * (static_cast<Price>(config.reference_ticks) + 2);
    if ((z & 1) && observation.best_ask && *observation.best_ask <= high &&
        can_fund_buy(observation, *observation.best_ask) && has_inventory_room(config, observation))
        return ParticipantDecision{Side::Buy, *observation.best_ask, 1};
    if (!(z & 1) && observation.best_bid && *observation.best_bid >= low && observation.available_assets > 0)
        return ParticipantDecision{Side::Sell, *observation.best_bid, 1};
    return std::nullopt;
}

// Quote one unit per side, skewing prices away from further inventory growth
// as holdings rise. Both quotes reserve real ownership through the exchange.
[[nodiscard]] inline std::array<std::optional<ParticipantDecision>, 2> decide_market_maker(
    const ParticipantConfig& config, const ParticipantObservation& observation) noexcept {
    const auto half = config.inventory_limit / 2;
    const std::int64_t offset = observation.total_assets < half ? 1 : (observation.total_assets > half ? -1 : 0);
    const Price bid = observation.tick_size * (static_cast<Price>(config.reference_ticks) - 1 + offset);
    const Price ask = observation.tick_size * (static_cast<Price>(config.reference_ticks) + 1 + offset);
    std::array<std::optional<ParticipantDecision>, 2> result{};
    if (can_fund_buy(observation, bid) && has_inventory_room(config, observation))
        result[0] = ParticipantDecision{Side::Buy, bid, 1};
    if (observation.available_assets > 0) result[1] = ParticipantDecision{Side::Sell, ask, 1};
    return result;
}

} // namespace basalt::economy
