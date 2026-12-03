#pragma once

#include "basalt/economy/world.hpp"
#include <iterator>
#include <optional>
#include <string_view>

namespace basalt::economy {

// Default population only; GenesisConfig itself supports other population sizes.
[[nodiscard]] inline GenesisConfig default_genesis() {
    GenesisConfig genesis{1, "sandbox-default", 42, 1, "BSC", 2,
        1'980'000, 9001, "BASALT", 1, 1'980, {{1, 1'000'000, 0}, {2, 0, 1'000}}};
    genesis.version = 4;
    // Provisional fictional issuers; these are initial conditions, not fixed limits.
    struct Issuer { const char* symbol; const char* name; const char* sector; };
    constexpr Issuer issuers[] = {
        {"SLATE", "Slate Systems", "Technology"}, {"QUARTZ", "Quartz Networks", "Technology"},
        {"COBALT", "Cobalt Resources", "Materials"}, {"EMBER", "Ember Energy", "Energy"},
        {"TIDAL", "Tidal Power", "Energy"}, {"GROVE", "Grove Foods", "Consumer"},
        {"HARBOR", "Harbor Retail", "Consumer"}, {"VITAL", "Vital Health", "Health"},
        {"CEDAR", "Cedar Care", "Health"}, {"ATLAS", "Atlas Logistics", "Industrials"},
        {"FORGE", "Forge Equipment", "Industrials"}};
    genesis.companies.push_back({1, "Basalt Materials", "Materials", 9001, 50});
    for (std::size_t i = 0; i < std::size(issuers); ++i) {
        const auto instrument = static_cast<std::uint64_t>(9002 + i);
        genesis.additional_instruments.push_back({instrument, issuers[i].symbol, 1, 10'000, {}});
        genesis.companies.push_back({static_cast<std::uint64_t>(i + 2), issuers[i].name, issuers[i].sector, instrument, 50});
    }
    genesis.indices = {{1, "Basalt Broad", 10000, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}},
                       {2, "Innovation and Health", 10000, {2, 3, 9, 10}},
                       {3, "Real Economy", 10000, {1, 4, 5, 6, 11, 12}}};
    genesis.autonomous_demo = true;
    genesis.participant_model_version = 10;
    genesis.participants = {{1, 1, 0, 50, 1000, ParticipantStrategy::Noise},
                            {2, 1, 0, 50, 1000, ParticipantStrategy::MarketMaker}};
    constexpr ParticipantStrategy strategies[] = {ParticipantStrategy::Noise, ParticipantStrategy::MarketMaker,
        ParticipantStrategy::Momentum, ParticipantStrategy::MeanReversion, ParticipantStrategy::Value,
        ParticipantStrategy::LiquidityTaker};
    for (auto& instrument : genesis.additional_instruments)
        for (std::uint64_t id = 1; id <= 100; ++id) instrument.allocations.push_back({id, 100});
    for (std::uint64_t id = 3; id <= 100; ++id) {
        genesis.allocations.push_back({id, 10'000, 10});
        const auto market = ((id - 3) / 6) % 12;
        genesis.participants.push_back({id, 20, static_cast<std::uint32_t>((id - 3) % 20), 50,
                                       market == 0 ? 20U : 200U, strategies[(id - 3) % 6],
                                       market == 0 ? 0U : 9001U + market});
    }
    return genesis;
}

// Presets alter participant inputs during a bounded interval. They never seed
// trades or write prices, and are recorded in the world's immutable genesis.
[[nodiscard]] inline std::optional<GenesisConfig> scenario_genesis(std::string_view name) {
    auto genesis = default_genesis();
    if (name == "normal") return genesis;
    if (name != "positive-sentiment" && name != "sector-shock" &&
        name != "liquidity-contraction" && name != "high-volatility") return std::nullopt;
    genesis.version = 5;
    genesis.participant_model_version = 10;
    genesis.scenario_name = name;
    std::uint64_t event_id = 1;
    for (const auto& company : genesis.companies) {
        if (name == "sector-shock" && company.sector != "Materials") continue;
        const auto delta = name == "positive-sentiment" ? 5 : (name == "sector-shock" ? -8 : 0);
        const auto cadence = name == "liquidity-contraction" ? 4U : 1U;
        const auto jitter = name == "high-volatility" ? 8U : 0U;
        genesis.events.push_back({event_id++, std::string(name), company.instrument_id, 40, 120, delta, cadence, jitter});
    }
    return genesis;
}

} // namespace basalt::economy
