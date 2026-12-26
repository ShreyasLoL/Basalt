#pragma once

#include "basalt/chronos/protocol.hpp"

namespace basalt::server::detail {

// Chronos uses the operating economy with a household, twelve corporate
// treasuries and participant accounts. Include all owners, even non-traders.
inline nlohmann::json chronos_ledger(const economy::ExchangeWorld& exchange) {
    using Json = nlohmann::json;
    const auto& world = exchange.ownership();
    const auto& genesis = world.genesis();
    if (!exchange.verify_invariants()) throw std::logic_error("inconsistent Chronos exchange");
    struct Sector { std::int64_t opening{}, held{}, reserved{}; };
    Sector investors, household, firms;
    std::map<std::uint64_t,std::uint64_t> treasuries;
    for (const auto& firm : genesis.economy.firms)
        treasuries.emplace(firm.treasury,firm.company_id);
    auto balances = Json::array();
    for (const auto& allocation : genesis.allocations) {
        const auto id = allocation.participant_id;
        const auto& account = world.accounts().at(id);
        auto& sector = id == genesis.economy.household ? household :
            treasuries.contains(id) ? firms : investors;
        sector.opening += allocation.cash;
        sector.held += account.cash;
        sector.reserved += account.reserved_cash;
        if (treasuries.contains(id))
            balances.push_back({{"company",treasuries.at(id)},{"opening",allocation.cash},{"held",account.cash}});
    }
    const auto cash = [](const Sector& s) {
        return Json{{"opening",s.opening},{"held",s.held},{"reserved",s.reserved}};
    };
    auto assets = Json::array();
    auto inventory = [&](std::uint64_t market, std::uint64_t issued) {
        std::uint64_t held{}, reserved{};
        for (const auto& [id,account] : world.accounts()) {
            if (market == genesis.instrument_id) {
                held += account.asset_quantity;
                reserved += account.reserved_assets;
            } else {
                const auto& position = account.additional_assets.at(market);
                held += position.quantity;
                reserved += position.reserved;
            }
        }
        assets.push_back({{"market",market},{"issued",issued},{"held",held},{"reserved",reserved}});
    };
    inventory(genesis.instrument_id,genesis.issued_assets);
    for (const auto& asset : genesis.additional_instruments) inventory(asset.instrument_id,asset.issued_assets);
    return {{"currency",genesis.currency},{"issued",genesis.issued_cash},{"reservations",world.reservations().size()},
        {"investors",cash(investors)},{"household",cash(household)},{"firms",cash(firms)},
        {"treasuries",std::move(balances)},{"assets",std::move(assets)}};
}

} // namespace basalt::server::detail
