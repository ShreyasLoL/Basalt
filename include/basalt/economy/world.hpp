#pragma once

#include "basalt/common/types.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace basalt::economy {

enum class Environment { Sandbox, RealMarkets, ResearchLaboratory };

struct Allocation {
    std::uint64_t participant_id{};
    std::int64_t cash{};
    std::uint64_t asset_quantity{};
    friend bool operator==(const Allocation&, const Allocation&) = default;
};

struct AssetPosition {
    std::uint64_t quantity{};
    std::uint64_t reserved{};
};

struct Account {
    std::uint64_t participant_id{};
    std::int64_t cash{};
    std::uint64_t asset_quantity{};
    std::int64_t reserved_cash{};
    std::uint64_t reserved_assets{};
    std::map<std::uint64_t, AssetPosition> additional_assets{};
    [[nodiscard]] std::int64_t available_cash() const noexcept { return cash - reserved_cash; }
    [[nodiscard]] std::uint64_t available_assets() const noexcept { return asset_quantity - reserved_assets; }
};

struct Reservation {
    std::uint64_t participant_id{};
    std::int64_t cash{};
    std::uint64_t assets{};
    // Zero selects the primary instrument for compatibility with existing callers.
    std::uint64_t instrument_id{};
};

enum class ParticipantStrategy : std::uint8_t {
    Noise = 0, Value = 1, MarketMaker = 2, Momentum = 3, MeanReversion = 4, LiquidityTaker = 5,
    Institutional = 6, Retail = 7
};

struct Mandate {
    std::uint32_t risk_bps{10000}, horizon{1}, decision_steps{}, feed_steps{}, sensitivity{1};
    bool reports{true};
    friend bool operator==(const Mandate&, const Mandate&) = default;
};

struct ParticipantConfig {
    std::uint64_t participant_id{};
    std::uint32_t interval_steps{1};
    std::uint32_t phase{};
    std::uint32_t reference_ticks{50};
    std::uint64_t inventory_limit{};
    ParticipantStrategy strategy{ParticipantStrategy::Noise};
    std::uint64_t instrument_id{};
    Mandate mandate{};
    friend bool operator==(const ParticipantConfig&, const ParticipantConfig&) = default;
};

struct AssetAllocation {
    std::uint64_t participant_id{};
    std::uint64_t quantity{};
    friend bool operator==(const AssetAllocation&, const AssetAllocation&) = default;
};

struct InstrumentGenesis {
    std::uint64_t instrument_id{};
    std::string symbol;
    std::int64_t tick_size{};
    std::uint64_t issued_assets{};
    std::vector<AssetAllocation> allocations;
    friend bool operator==(const InstrumentGenesis&, const InstrumentGenesis&) = default;
};

struct CompanyGenesis {
    std::uint64_t company_id{};
    std::string name;
    std::string sector;
    std::uint64_t instrument_id{};
    std::uint32_t fundamental_ticks{};
    friend bool operator==(const CompanyGenesis&, const CompanyGenesis&) = default;
};

struct IndexGenesis {
    std::uint64_t index_id{};
    std::string name;
    std::uint64_t base_value{};
    std::vector<std::uint64_t> company_ids;
    friend bool operator==(const IndexGenesis&, const IndexGenesis&) = default;
};

struct ScenarioEvent {
    std::uint64_t event_id{};
    std::string name;
    std::uint64_t instrument_id{};
    std::uint64_t start_step{};
    std::uint64_t duration_steps{};
    std::int32_t reference_delta_ticks{};
    std::uint32_t cadence_multiplier{1};
    std::uint32_t jitter_ticks{};
    friend bool operator==(const ScenarioEvent&, const ScenarioEvent&) = default;
};

struct FirmPolicy {
    std::uint64_t company_id{}, treasury{}, supplier{}; // Zero supplier denotes a primary service.
    std::uint32_t capacity{}, demand{}, price{}, unit_wage{}, overhead{}, dividend_bps{};
    friend bool operator==(const FirmPolicy&, const FirmPolicy&) = default;
};

// Genesis 8 controls. Zero windows mean disabled. All time is virtual.
struct Intervention {
    std::uint32_t bonus_bps{};
    bool rotate{};
    std::uint64_t firm{};
    std::uint32_t start{}, periods{}, capacity_bps{10000}, demand_bps{10000}, overhead_bps{10000};
    std::uint32_t pause_step{}, pause_steps{};
    [[nodiscard]] bool active(std::uint64_t period) const noexcept {
        return period >= start && period - start < periods;
    }
    friend bool operator==(const Intervention&, const Intervention&) = default;
};

struct EconomyPolicy {
    std::uint64_t household{};
    std::uint32_t period_steps{}, failure_periods{}, publication_steps{};
    std::vector<FirmPolicy> firms{};
    Intervention trial{};
    friend bool operator==(const EconomyPolicy&, const EconomyPolicy&) = default;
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
    // Version-1 optional demonstration participant cycle; disabled for existing worlds.
    bool autonomous_demo{};
    std::uint32_t participant_model_version{1};
    std::vector<ParticipantConfig> participants{};
    // Version 2 adds explicitly allocated secondary instruments.
    std::vector<InstrumentGenesis> additional_instruments{};
    std::vector<CompanyGenesis> companies{};
    std::vector<IndexGenesis> indices{};
    std::vector<ScenarioEvent> events{};
    std::string scenario_name{"normal"};
    // Version 6: buyer fee in basis points, rounded up per execution; zero disables fees.
    std::uint32_t buyer_fee_bps{};
    std::uint64_t fee_recipient_participant_id{};
    EconomyPolicy economy{};
    friend bool operator==(const GenesisConfig&, const GenesisConfig&) = default;
};

// An in-memory ownership image; this is not a persistent wire format.
struct WorldState {
    std::uint32_t version{1};
    GenesisConfig genesis;
    std::map<std::uint64_t, Account> accounts;
    std::map<std::uint64_t, Reservation> reservations;
};

class World {
public:
    [[nodiscard]] static common::Result<World> create(GenesisConfig config);
    [[nodiscard]] WorldState capture_state() const;
    [[nodiscard]] static common::Result<World> restore_state(const WorldState& state);
    [[nodiscard]] Environment environment() const noexcept { return Environment::Sandbox; }
    [[nodiscard]] const GenesisConfig& genesis() const noexcept {
        if (genesis_) return *genesis_;
        static const GenesisConfig empty;
        return empty;
    }
    [[nodiscard]] const std::map<std::uint64_t, Account>& accounts() const noexcept { return accounts_; }
    [[nodiscard]] const std::map<std::uint64_t, Reservation>& reservations() const noexcept { return reservations_; }
    [[nodiscard]] common::Result<void> transfer_cash(std::uint64_t from, std::uint64_t to, std::int64_t amount);
    [[nodiscard]] common::Result<void> transfer_assets(std::uint64_t from, std::uint64_t to, std::uint64_t amount);
    [[nodiscard]] common::Result<void> transfer_assets(std::uint64_t instrument, std::uint64_t from,
                                                       std::uint64_t to, std::uint64_t amount);
    [[nodiscard]] common::Result<void> reserve(std::uint64_t id, Reservation reservation);
    // Read-only preflight; reserve still validates before mutating ownership.
    [[nodiscard]] common::Result<void> validate_reservation(std::uint64_t id, Reservation reservation) const;
    [[nodiscard]] common::Result<void> release(std::uint64_t id, std::int64_t cash, std::uint64_t assets);
    // Settles one fill using existing reservations; price is currency minor units per asset.
    [[nodiscard]] common::Result<void> settle(std::uint64_t buy_reservation, std::uint64_t sell_reservation,
                                              std::int64_t price, std::uint64_t quantity);
    [[nodiscard]] common::Result<void> verify_invariants() const;
private:
    std::shared_ptr<const GenesisConfig> genesis_;
    std::map<std::uint64_t, Account> accounts_;
    std::map<std::uint64_t, Reservation> reservations_;
};

} // namespace basalt::economy
