#pragma once

#include "basalt/economy/disclosure.hpp"
#include "basalt/economy/participant_strategy.hpp"
#include <algorithm>

namespace basalt::economy {

// Project the trailing mean over the intended holding period. One tick
// per 100 projected minor units at sensitivity one. This
// bounded heuristic is a participant preference, never an exchange price.
inline void adjust_reference(ParticipantConfig& p, std::optional<EarningsSignal> signal, Price tick) {
    if (!signal) return;
    const auto change = signal->failed ? -static_cast<std::int64_t>(p.reference_ticks) :
        std::clamp<std::int64_t>(signal->mean_profit * p.mandate.horizon * p.mandate.sensitivity / 100, -12, 12);
    const auto ceiling = std::min<std::int64_t>(UINT32_MAX - 2, MAX_ORDER_PRICE / tick - 2);
    p.reference_ticks = static_cast<std::uint32_t>(
        std::clamp<std::int64_t>(p.reference_ticks + change, 3, ceiling));
}

// Rebalance toward a fractional inventory target in small slices. Pending
// bids already consume target room. Sell only actual available holdings.
[[nodiscard]] inline std::optional<ParticipantDecision> rebalance(
    const ParticipantConfig& p, const ParticipantObservation& o) {
    const auto bps = p.mandate.risk_bps;
    const auto target = p.inventory_limit / 10000 * bps + p.inventory_limit % 10000 * bps / 10000;
    const auto fair = static_cast<Price>(p.reference_ticks) * o.tick_size;
    if (o.total_assets < target && o.pending_buy_assets < target - o.total_assets &&
        o.best_ask && *o.best_ask <= fair) {
        const auto cost = buyer_reservation_per_unit(*o.best_ask, o.buyer_fee_bps);
        if (!cost || cost.value() <= 0) return std::nullopt;
        const auto affordable = static_cast<Quantity>(o.available_cash / cost.value());
        const auto units = std::min<Quantity>({3, affordable, target - o.total_assets - o.pending_buy_assets});
        if (units) return ParticipantDecision{Side::Buy, *o.best_ask, units};
    }
    if (o.total_assets > target && o.available_assets && o.best_bid && *o.best_bid >= fair)
        return ParticipantDecision{Side::Sell, *o.best_bid,
            std::min<Quantity>({3, o.available_assets, o.total_assets - target})};
    return std::nullopt;
}

// Small investors accumulate one unit within budget and take gains when
// a visible buyer offers at least one tick over their personal reference.
[[nodiscard]] inline std::optional<ParticipantDecision> retail_order(
    const ParticipantConfig& p, const ParticipantObservation& o) {
    const auto fair = static_cast<Price>(p.reference_ticks) * o.tick_size;
    if (o.best_bid && *o.best_bid > fair && o.available_assets)
        return ParticipantDecision{Side::Sell, *o.best_bid, 1};
    if (o.best_ask && *o.best_ask <= fair && can_fund_buy(o, *o.best_ask) && has_inventory_room(p, o))
        return ParticipantDecision{Side::Buy, *o.best_ask, 1};
    return std::nullopt;
}

} // namespace basalt::economy
