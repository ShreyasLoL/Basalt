#pragma once

#include "basalt/economy/world.hpp"

namespace basalt::economy {

// Default population only; GenesisConfig itself supports other population sizes.
[[nodiscard]] inline GenesisConfig default_genesis() {
    GenesisConfig genesis{1, "sandbox-default", 42, 1, "BSC", 2,
        1'980'000, 9001, "BASALT", 1, 1'980, {{1, 1'000'000, 0}, {2, 0, 1'000}}};
    genesis.version = 3;
    genesis.companies = {{1, "Basalt Materials", "Materials", 9001, 50},
                         {2, "Slate Systems", "Technology", 9002, 50}};
    genesis.additional_instruments.push_back({9002, "SLATE", 1, 10'000, {}});
    genesis.autonomous_demo = true;
    genesis.participant_model_version = 8;
    genesis.participants = {{1, 1, 0, 50, 1000, ParticipantStrategy::Noise},
                            {2, 1, 0, 50, 1000, ParticipantStrategy::MarketMaker}};
    constexpr ParticipantStrategy strategies[] = {ParticipantStrategy::Noise, ParticipantStrategy::MarketMaker,
        ParticipantStrategy::Momentum, ParticipantStrategy::MeanReversion, ParticipantStrategy::Value,
        ParticipantStrategy::LiquidityTaker};
    for (std::uint64_t id = 1; id <= 100; ++id)
        genesis.additional_instruments.front().allocations.push_back({id, 100});
    for (std::uint64_t id = 3; id <= 100; ++id) {
        genesis.allocations.push_back({id, 10'000, 10});
        const bool secondary = ((id - 3) / 6) % 2 != 0;
        genesis.participants.push_back({id, 20, static_cast<std::uint32_t>((id - 3) % 20), 50,
                                       secondary ? 200U : 20U, strategies[(id - 3) % 6], secondary ? 9002U : 0U});
    }
    return genesis;
}

} // namespace basalt::economy
