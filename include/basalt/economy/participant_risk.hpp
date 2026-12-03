#pragma once

#include "basalt/economy/runtime.hpp"
#include <algorithm>
#include <optional>

namespace basalt::economy {

struct ParticipantInventoryRisk {
    std::uint64_t instrument_id{};
    std::uint64_t inventory_limit{};
    std::uint64_t settled_assets{};
    std::uint64_t pending_buys_counted{};
    std::uint64_t buy_capacity{};
    bool counts_pending_buys{};
    bool enabled{};
};

// Scheduler-owned orders are replaced before the participant's next decision.
// This is a snapshot estimate, not a guarantee of a future decision or fill.
[[nodiscard]] inline std::optional<ParticipantInventoryRisk> participant_inventory_risk(
    const RuntimeSnapshot& snapshot, std::uint64_t participant_id) {
    const auto config = std::find_if(snapshot.genesis.participants.begin(), snapshot.genesis.participants.end(),
        [participant_id](const auto& item) { return item.participant_id == participant_id; });
    const auto account = snapshot.accounts.find(participant_id);
    if (config == snapshot.genesis.participants.end() || account == snapshot.accounts.end()) return std::nullopt;
    const auto instrument = config->instrument_id == 0 ? snapshot.genesis.instrument_id : config->instrument_id;
    std::uint64_t settled = account->second.asset_quantity;
    if (instrument != snapshot.genesis.instrument_id) {
        const auto position = account->second.additional_assets.find(instrument);
        if (position == account->second.additional_assets.end()) return std::nullopt;
        settled = position->second.quantity;
    }
    const auto initial_room = settled < config->inventory_limit ? config->inventory_limit - settled : 0;
    auto room = initial_room;
    const bool counts_pending = snapshot.genesis.participant_model_version >= 10;
    if (counts_pending) for (const auto& order : snapshot.working_orders) {
        if (order.participant == participant_id && order.instrument_id == instrument && order.side == Side::Buy && !order.autonomous)
            room -= std::min(room, order.remaining_quantity);
    }
    return ParticipantInventoryRisk{instrument, config->inventory_limit, settled, initial_room - room,
        room, counts_pending, snapshot.genesis.autonomous_demo};
}

} // namespace basalt::economy
