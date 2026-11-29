#pragma once

#include "basalt/common/types.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace basalt::economy {

enum class Environment { Sandbox, RealMarkets, ResearchLaboratory };

struct Allocation {
    std::uint64_t participant_id{};
    std::int64_t cash{};
    std::uint64_t asset_quantity{};
};

struct GenesisConfig {
    std::uint32_t version{1};
    std::string world_id;
    std::uint64_t seed{};
    std::int64_t start_time_ns{};
    std::string currency;
    std::uint32_t currency_decimals{};
    std::int64_t issued_cash{};
    std::uint64_t instrument_id{};
    std::string asset_symbol;
    std::int64_t tick_size{};
    std::uint64_t issued_assets{};
    std::vector<Allocation> allocations;
};

class World {
public:
    [[nodiscard]] static common::Result<World> create(GenesisConfig config);
    [[nodiscard]] Environment environment() const noexcept { return Environment::Sandbox; }
    [[nodiscard]] const GenesisConfig& genesis() const noexcept { return genesis_; }
    [[nodiscard]] const std::map<std::uint64_t, Allocation>& accounts() const noexcept { return accounts_; }
private:
    GenesisConfig genesis_;
    std::map<std::uint64_t, Allocation> accounts_;
};

} // namespace basalt::economy
