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

// Allocate the same total currency and shares as Genesis across a different
// population. The residual units go to the first IDs in a stable order.
[[nodiscard]] inline std::optional<GenesisConfig> operating_genesis(
    std::string_view name, std::uint32_t count = 96) {
    // Twelve treasuries and one household share the 10,000-account limit.
    if ((name != "equilibrium" && name != "steady") || count < 12 || count > 9987) return std::nullopt;
    auto g = default_genesis();
    g.version = 7;
    g.participant_model_version = 11;
    g.scenario_name = name;
    g.allocations = {{10001, 740000, 0}};
    g.economy = {10001, 30, 3, 2};
    // Materials, energy and industrial firms supply the other six issuers.
    constexpr std::uint64_t inputs[] = {0, 1, 5, 0, 0, 0, 4, 11, 6, 12, 0, 0};
    for (const auto& c : g.companies) {
        const auto id = c.company_id;
        const auto treasury = 10001 + id;
        g.allocations.push_back({treasury, 20000, 0});
        const auto supplier = inputs[id - 1];
        if (id == 1) g.economy.firms.push_back({id, treasury, 0, 600, 240, 20, 6, 2200, 5000});
        else if (supplier) g.economy.firms.push_back({id, treasury, supplier, 300,
            supplier == 1 ? 260U : 120U, supplier == 1 ? 32U : 22U, 7, 450, 5000});
        else g.economy.firms.push_back({id, treasury, 0, 210, 80, 10, 4, 1000, 5000});
    }
    g.participants.clear();
    for (auto& asset : g.additional_instruments) asset.allocations.clear();
    using S = ParticipantStrategy;
    constexpr S styles[] = {S::MarketMaker, S::Noise, S::Value, S::Institutional,
        S::Momentum, S::Retail, S::MeanReversion, S::LiquidityTaker};
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto id = i + 1;
        const auto portion = [=](std::uint64_t units) { return units / count + (i < units % count); };
        g.allocations.push_back({id, static_cast<std::int64_t>(portion(1000000)), portion(g.issued_assets)});
        for (auto& asset : g.additional_instruments) asset.allocations.push_back({id, portion(asset.issued_assets)});
        const auto market = i % 12;
        const auto style = styles[(i / 12 + market) % std::size(styles)];
        const auto cadence = style == S::MarketMaker ? 6U : 12U + i % 13;
        const auto limit = 2 * portion(market ? 10000 : g.issued_assets) + 10;
        const bool informed = style != S::Noise && style != S::Momentum && style != S::LiquidityTaker;
        g.participants.push_back({id, cadence, (i * 7 + i / 12) % cadence, 50, limit, style, 9001 + market,
            {2000 + (i * 397) % 6500, 1 + i % 5, i % 4, i % 7, 1 + i % 3, informed}});
    }
    return g;
}

// Presets alter participant inputs during a bounded interval. They never seed
// trades or write prices, and are recorded in the world's immutable genesis.
[[nodiscard]] inline std::optional<GenesisConfig> scenario_genesis(std::string_view name) {
    if (name == "equilibrium" || name == "steady") return operating_genesis(name);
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
