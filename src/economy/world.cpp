#include "basalt/economy/world.hpp"
#include <limits>
#include <algorithm>
#include <set>
#include <unordered_map>
#include <vector>
#include "basalt/core/types.hpp"
#include <utility>

namespace basalt::economy {

namespace {
bool operating_account(const EconomyPolicy& policy, std::uint64_t id) {
    return policy.household != 0 && (policy.household == id ||
        std::any_of(policy.firms.begin(), policy.firms.end(), [id](const auto& f) { return f.treasury == id; }));
}

bool valid_economy(const GenesisConfig& g, const std::map<std::uint64_t, Account>& accounts) {
    const auto& policy = g.economy;
    if (g.version < 7) return policy == EconomyPolicy{} && g.participant_model_version <= 10;
    const auto& x = policy.trial;
    const bool adjusted = x.capacity_bps != 10000 || x.demand_bps != 10000 || x.overhead_bps != 10000;
    if ((g.version == 7 && x != Intervention{}) || x.bonus_bps > 10000 ||
        x.capacity_bps > 20000 || x.demand_bps > 20000 || x.overhead_bps > 40000 ||
        (x.periods != 0) != adjusted || (x.start != 0) != adjusted ||
        x.start > 10000 || x.periods > 10000 ||
        (x.firm && (!adjusted || std::none_of(policy.firms.begin(), policy.firms.end(),
            [&](const auto& f) { return f.company_id == x.firm; }))) ||
        (x.pause_step == 0) != (x.pause_steps == 0) || x.pause_step > 1000000 || x.pause_steps > 1000000)
        return false;
    if (g.participant_model_version != (g.version == 8 ? 12U : 11U) || !g.autonomous_demo || !g.events.empty() ||
        policy.firms.empty() || policy.firms.size() > 64 || policy.firms.size() != g.companies.size() ||
        policy.period_steps == 0 || policy.period_steps > 3600 || policy.failure_periods == 0 ||
        policy.failure_periods > 120 || policy.publication_steps > policy.period_steps ||
        g.issued_cash > 1'000'000'000'000LL || accounts.size() > 10000) return false;
    std::set<std::uint64_t> restricted{policy.household};
    std::set<std::uint64_t> primary;
    for (std::size_t i = 0; i < policy.firms.size(); ++i) {
        const auto& f = policy.firms[i];
        if (g.companies[i].company_id != f.company_id || !restricted.insert(f.treasury).second ||
            f.capacity == 0 || f.capacity > 10000 || f.demand > 10000 || f.price == 0 ||
            f.price > 10000 || f.unit_wage > 10000 || f.overhead > 1000000 || f.dividend_bps > 10000)
            return false;
        if (!f.supplier) primary.insert(f.company_id);
    }
    for (const auto& f : policy.firms)
        if (f.supplier && !primary.contains(f.supplier)) return false;
    for (const auto id : restricted) {
        if (!accounts.contains(id) || id == g.fee_recipient_participant_id) return false;
        const auto& account = accounts.at(id);
        if (account.asset_quantity) return false;
        for (const auto& [instrument, position] : account.additional_assets)
            if (position.quantity) return false;
    }
    for (const auto& p : g.participants)
        if (restricted.contains(p.participant_id)) return false;
    return true;
}
}

common::Result<World> World::create(GenesisConfig config) {
    const auto fail = [](const char* message) {
        return common::Result<World>::failure({"INVALID_GENESIS", message});
    };
    if (config.version < 1 || config.version > 8 || config.world_id.empty() || config.start_time_ns < 0 ||
        config.currency.empty() || config.currency_decimals > 9 || config.issued_cash < 0 ||
        config.instrument_id == 0 || config.asset_symbol.empty() || config.tick_size <= 0 ||
        config.allocations.empty() || config.participant_model_version < 1 || config.participant_model_version > 12)
        return fail("Invalid genesis metadata");
    World world;
    std::int64_t cash = 0;
    std::uint64_t assets = 0;
    for (const auto& allocation : config.allocations) {
        if (allocation.participant_id == 0 || allocation.cash < 0 ||
            !world.accounts_.emplace(allocation.participant_id, Account{allocation.participant_id,
                allocation.cash, allocation.asset_quantity, 0, 0}).second)
            return fail("Invalid or duplicate participant allocation");
        const auto sum = common::checked_add(cash, allocation.cash);
        if (!sum || allocation.asset_quantity > std::numeric_limits<std::uint64_t>::max() - assets)
            return fail("Allocation overflow");
        cash = sum.value();
        assets += allocation.asset_quantity;
    }
    if (config.buyer_fee_bps > 1000 || (config.version < 6 && (config.buyer_fee_bps != 0 || config.fee_recipient_participant_id != 0)) ||
        (config.buyer_fee_bps == 0 && config.fee_recipient_participant_id != 0) ||
        (config.buyer_fee_bps != 0 && !world.accounts_.contains(config.fee_recipient_participant_id)))
        return fail("Invalid buyer fee configuration or recipient");
    if (config.additional_instruments.size() > 256 ||
        (!config.additional_instruments.empty() && config.allocations.size() > 1'000'000 / config.additional_instruments.size()))
        return fail("Additional instrument configuration exceeds bounds");
    if (config.version == 1 && !config.additional_instruments.empty())
        return fail("Additional instruments require genesis version 2");
    std::set<std::uint64_t> instrument_ids{config.instrument_id};
    std::set<std::string> symbols{config.asset_symbol};
    for (const auto& instrument : config.additional_instruments) {
        if (instrument.instrument_id == 0 || instrument.symbol.empty() || instrument.tick_size <= 0 ||
            !instrument_ids.insert(instrument.instrument_id).second || !symbols.insert(instrument.symbol).second)
            return fail("Invalid or duplicate instrument metadata");
        for (auto& [id, account] : world.accounts_) account.additional_assets.emplace(instrument.instrument_id, AssetPosition{});
        std::set<std::uint64_t> allocated;
        std::uint64_t issued = 0;
        for (const auto& allocation : instrument.allocations) {
            if (!world.accounts_.contains(allocation.participant_id) || !allocated.insert(allocation.participant_id).second ||
                allocation.quantity > std::numeric_limits<std::uint64_t>::max() - issued)
                return fail("Invalid additional asset allocation");
            issued += allocation.quantity;
            world.accounts_.at(allocation.participant_id).additional_assets.at(instrument.instrument_id).quantity = allocation.quantity;
        }
        if (issued != instrument.issued_assets) return fail("Additional allocations must equal issued supply");
    }
    if (config.version < 3 && !config.companies.empty()) return fail("Companies require genesis version 3");
    if (config.companies.size() > instrument_ids.size()) return fail("Too many companies");
    std::set<std::uint64_t> company_ids, company_instruments;
    for (const auto& company : config.companies) {
        std::int64_t tick = company.instrument_id == config.instrument_id ? config.tick_size : 0;
        for (const auto& instrument : config.additional_instruments)
            if (instrument.instrument_id == company.instrument_id) { tick = instrument.tick_size; break; }
        const auto fundamental = common::checked_multiply(tick, static_cast<std::int64_t>(company.fundamental_ticks));
        if (company.company_id == 0 || company.name.empty() || company.sector.empty() || tick <= 0 ||
            company.fundamental_ticks == 0 || !fundamental || fundamental.value() > MAX_ORDER_PRICE ||
            !company_ids.insert(company.company_id).second || !company_instruments.insert(company.instrument_id).second)
            return fail("Invalid company configuration");
    }
    if (config.version < 4 && !config.indices.empty()) return fail("Indices require genesis version 4");
    if (config.indices.size() > 256) return fail("Too many indices");
    std::set<std::uint64_t> index_ids;
    std::set<std::string> index_names;
    for (const auto& index : config.indices) {
        if (index.index_id == 0 || index.name.empty() || index.base_value == 0 || index.company_ids.empty() ||
            index.company_ids.size() > company_ids.size() || !index_ids.insert(index.index_id).second ||
            !index_names.insert(index.name).second) return fail("Invalid index configuration");
        std::set<std::uint64_t> members;
        for (const auto id : index.company_ids)
            if (!company_ids.contains(id) || !members.insert(id).second) return fail("Invalid index constituent");
    }
    if (config.scenario_name.empty() || config.scenario_name.size() > 64 ||
        (config.version < 5 && config.scenario_name != "normal")) return fail("Invalid scenario name");
    if (!config.events.empty() && (config.version < 5 || config.participant_model_version < 9))
        return fail("Scenario events require genesis version 5 and participant model 9");
    if (config.events.size() > 1024) return fail("Too many scenario events");
    std::set<std::uint64_t> event_ids;
    for (const auto& event : config.events)
        if (event.event_id == 0 || event.name.empty() || !instrument_ids.contains(event.instrument_id) ||
            event.start_step == 0 || event.duration_steps == 0 || event.reference_delta_ticks < -1000 ||
            event.reference_delta_ticks > 1000 || event.cadence_multiplier < 1 || event.cadence_multiplier > 16 ||
            event.jitter_ticks > 100 || !event_ids.insert(event.event_id).second)
            return fail("Invalid scenario event");
    std::sort(config.participants.begin(), config.participants.end(), [](const auto& a, const auto& b) {
        return a.participant_id < b.participant_id;
    });
    if (config.participant_model_version < 3 && !config.participants.empty())
        return fail("Participant configuration requires model 3");
    if (config.participants.size() > 10000 || (config.participant_model_version >= 3 && config.participants.empty()))
        return fail("Invalid participant configuration count");
    std::uint64_t previous_id = 0;
    for (const auto& participant : config.participants) {
        const auto& m = participant.mandate;
        if ((config.version < 7 && m != Mandate{}) || m.risk_bps > 10000 ||
            m.horizon < 1 || m.horizon > 5 || m.sensitivity > 10 ||
            m.feed_steps > config.economy.period_steps || m.decision_steps > config.economy.period_steps)
            return fail("Invalid participant mandate");
        const auto instrument_id = participant.instrument_id == 0 ? config.instrument_id : participant.instrument_id;
        std::int64_t tick = instrument_id == config.instrument_id ? config.tick_size : 0;
        for (const auto& instrument : config.additional_instruments)
            if (instrument.instrument_id == instrument_id) { tick = instrument.tick_size; break; }
        const auto maximum_price = common::checked_multiply(tick, static_cast<std::int64_t>(participant.reference_ticks) + 2);
        if (tick <= 0 || (config.participant_model_version < 8 && participant.instrument_id != 0) ||
            !world.accounts_.contains(participant.participant_id) || participant.participant_id == previous_id ||
            participant.interval_steps == 0 || participant.phase >= participant.interval_steps ||
            participant.reference_ticks < 3 || participant.inventory_limit == 0 ||
            participant.strategy > (config.version >= 7 ? ParticipantStrategy::Retail : ParticipantStrategy::LiquidityTaker) ||
            (config.participant_model_version < 7 && participant.strategy == ParticipantStrategy::LiquidityTaker) ||
            (config.participant_model_version < 6 && (participant.strategy == ParticipantStrategy::Momentum ||
             participant.strategy == ParticipantStrategy::MeanReversion)) ||
            (config.participant_model_version < 5 && participant.strategy == ParticipantStrategy::MarketMaker) ||
            (config.participant_model_version == 3 && participant.strategy != ParticipantStrategy::Noise) ||
            !maximum_price || maximum_price.value() > MAX_ORDER_PRICE)
            return fail("Invalid participant configuration");
        previous_id = participant.participant_id;
    }
    if (cash != config.issued_cash || assets != config.issued_assets)
        return fail("Allocations must equal issued supply");
    if (!valid_economy(config, world.accounts_)) return fail("Invalid operating economy");
    world.genesis_ = std::make_shared<const GenesisConfig>(std::move(config));
    return common::Result<World>::success(std::move(world));
}

WorldState World::capture_state() const {
    return {1, genesis(), accounts_, reservations_};
}

common::Result<World> World::restore_state(const WorldState& state) {
    using Result = common::Result<World>;
    const auto invalid_state = [] { return Result::failure({"WORLD_STATE_INVALID", "Ownership state is invalid"}); };
    if (state.version != 1) return invalid_state();
    auto created = World::create(state.genesis);
    if (!created) return invalid_state();
    auto& candidate = created.value();
    if (candidate.accounts_.size() != state.accounts.size()) return invalid_state();
    for (const auto& [id, account] : candidate.accounts_) {
        (void)account;
        if (!state.accounts.contains(id)) return invalid_state();
    }
    candidate.accounts_ = state.accounts;
    candidate.reservations_ = state.reservations;
    if (!candidate.verify_invariants()) return invalid_state();
    return Result::success(std::move(candidate));
}

namespace {
common::Result<void> invalid(const char* message) {
    return common::Result<void>::failure({"INVALID_OWNERSHIP_OPERATION", message});
}
}

common::Result<void> World::transfer_cash(std::uint64_t from, std::uint64_t to, std::int64_t amount) {
    auto source = accounts_.find(from), destination = accounts_.find(to);
    if (source == accounts_.end() || destination == accounts_.end() || from == to || amount <= 0 ||
        amount > source->second.available_cash()) return invalid("Invalid cash transfer");
    const auto sum = common::checked_add(destination->second.cash, amount);
    if (!sum) return invalid("Cash transfer overflow");
    source->second.cash -= amount;
    destination->second.cash = sum.value();
    return common::Result<void>::success();
}

common::Result<void> World::transfer_assets(std::uint64_t from, std::uint64_t to, std::uint64_t amount) {
    auto source = accounts_.find(from), destination = accounts_.find(to);
    if (source == accounts_.end() || destination == accounts_.end() || from == to || amount == 0 ||
        amount > source->second.available_assets() ||
        amount > std::numeric_limits<std::uint64_t>::max() - destination->second.asset_quantity)
        return invalid("Invalid asset transfer");
    source->second.asset_quantity -= amount;
    destination->second.asset_quantity += amount;
    return common::Result<void>::success();
}

common::Result<void> World::transfer_assets(std::uint64_t instrument, std::uint64_t from, std::uint64_t to, std::uint64_t amount) {
    if (instrument == genesis().instrument_id) return transfer_assets(from, to, amount);
    auto source = accounts_.find(from), destination = accounts_.find(to);
    if (source == accounts_.end() || destination == accounts_.end() || from == to || amount == 0 ||
        !source->second.additional_assets.contains(instrument) || !destination->second.additional_assets.contains(instrument))
        return invalid("Invalid asset transfer");
    auto& a = source->second.additional_assets.at(instrument);
    auto& b = destination->second.additional_assets.at(instrument);
    if (amount > a.quantity - a.reserved || amount > std::numeric_limits<std::uint64_t>::max() - b.quantity)
        return invalid("Invalid asset transfer");
    a.quantity -= amount; b.quantity += amount;
    return common::Result<void>::success();
}

common::Result<void> World::validate_reservation(std::uint64_t id, Reservation reservation) const {
    if (operating_account(genesis().economy, reservation.participant_id))
        return invalid("Operating accounts cannot place exchange orders");
    auto account = accounts_.find(reservation.participant_id);
    if (reservation.instrument_id == 0) reservation.instrument_id = genesis().instrument_id;
    if (id == 0 || account == accounts_.end() || reservation.cash < 0 ||
        (reservation.cash == 0 && reservation.assets == 0) || reservations_.contains(id) ||
        reservation.cash > account->second.available_cash()) return invalid("Invalid reservation");
    const auto& owner = account->second;
    const bool primary = reservation.instrument_id == genesis().instrument_id;
    if (!primary && !owner.additional_assets.contains(reservation.instrument_id)) return invalid("Unknown instrument");
    const auto reserved = primary ? owner.reserved_assets : owner.additional_assets.at(reservation.instrument_id).reserved;
    const auto quantity = primary ? owner.asset_quantity : owner.additional_assets.at(reservation.instrument_id).quantity;
    if (reservation.assets > quantity - reserved) return invalid("Insufficient available assets");
    return common::Result<void>::success();
}

common::Result<void> World::reserve(std::uint64_t id, Reservation reservation) {
    const auto validation = validate_reservation(id, reservation);
    if (!validation) return validation;
    if (reservation.instrument_id == 0) reservation.instrument_id = genesis().instrument_id;
    auto& owner = accounts_.at(reservation.participant_id);
    auto& reserved = reservation.instrument_id == genesis().instrument_id ? owner.reserved_assets : owner.additional_assets.at(reservation.instrument_id).reserved;
    reservations_.emplace(id, reservation);
    owner.reserved_cash += reservation.cash;
    reserved += reservation.assets;
    return common::Result<void>::success();
}

common::Result<void> World::release(std::uint64_t id, std::int64_t cash, std::uint64_t assets) {
    auto found = reservations_.find(id);
    if (found == reservations_.end() || cash < 0 || (cash == 0 && assets == 0) ||
        cash > found->second.cash || assets > found->second.assets) return invalid("Invalid reservation release");
    auto& account = accounts_.at(found->second.participant_id);
    auto& reserved = found->second.instrument_id == genesis().instrument_id ? account.reserved_assets :
        account.additional_assets.at(found->second.instrument_id).reserved;
    account.reserved_cash -= cash; reserved -= assets;
    found->second.cash -= cash; found->second.assets -= assets;
    if (found->second.cash == 0 && found->second.assets == 0) reservations_.erase(found);
    return common::Result<void>::success();
}

common::Result<void> World::settle(std::uint64_t buy_id, std::uint64_t sell_id,
                                   std::int64_t price, std::uint64_t quantity) {
    auto buy = reservations_.find(buy_id), sell = reservations_.find(sell_id);
    if (buy == reservations_.end() || sell == reservations_.end() || buy_id == sell_id ||
        buy->second.participant_id == sell->second.participant_id || buy->second.instrument_id != sell->second.instrument_id ||
        price <= 0 || quantity == 0 || quantity > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
        buy->second.assets != 0 || sell->second.cash != 0 || quantity > sell->second.assets)
        return invalid("Invalid settlement reservations or quantity");
    const auto cost = common::checked_multiply(price, static_cast<std::int64_t>(quantity));
    if (!cost || cost.value() > buy->second.cash) return invalid("Insufficient reserved cash");
    auto& buyer = accounts_.at(buy->second.participant_id);
    auto& seller = accounts_.at(sell->second.participant_id);
    const bool primary = buy->second.instrument_id == genesis().instrument_id;
    auto& buyer_assets = primary ? buyer.asset_quantity : buyer.additional_assets.at(buy->second.instrument_id).quantity;
    auto& seller_assets = primary ? seller.asset_quantity : seller.additional_assets.at(sell->second.instrument_id).quantity;
    auto& seller_reserved = primary ? seller.reserved_assets : seller.additional_assets.at(sell->second.instrument_id).reserved;
    const auto seller_cash = common::checked_add(seller.cash, cost.value());
    if (!seller_cash || quantity > std::numeric_limits<std::uint64_t>::max() - buyer_assets)
        return invalid("Settlement overflow");
    buyer.cash -= cost.value(); buyer.reserved_cash -= cost.value(); buyer_assets += quantity;
    seller.cash = seller_cash.value(); seller_assets -= quantity; seller_reserved -= quantity;
    buy->second.cash -= cost.value(); sell->second.assets -= quantity;
    if (buy->second.cash == 0) reservations_.erase(buy);
    if (sell->second.assets == 0) reservations_.erase(sell);
    return common::Result<void>::success();
}

common::Result<void> World::verify_invariants() const {
    const auto& g = genesis();
    const auto primary_id = g.instrument_id;
    std::int64_t cash = 0;
    std::uint64_t primary_total = 0;
    struct InstrumentTotal {
        std::uint64_t id;
        std::uint64_t total;
        std::uint64_t expected;
    };
    std::vector<InstrumentTotal> additional_totals;
    additional_totals.reserve(g.additional_instruments.size());
    for (const auto& instrument : g.additional_instruments)
        additional_totals.push_back({instrument.instrument_id, 0, instrument.issued_assets});
    std::sort(additional_totals.begin(), additional_totals.end(),
              [](const auto& a, const auto& b) { return a.id < b.id; });
    const auto valid_instrument = [&](std::uint64_t id) {
        if (id == primary_id) return true;
        const auto it = std::lower_bound(additional_totals.begin(), additional_totals.end(), id,
                                         [](const auto& item, std::uint64_t key) { return item.id < key; });
        return it != additional_totals.end() && it->id == id;
    };
    struct PairKey {
        std::uint64_t account;
        std::uint64_t instrument;
        bool operator==(const PairKey&) const = default;
    };
    struct PairHash {
        std::size_t operator()(const PairKey& k) const noexcept {
            std::uint64_t x = k.account ^ (k.instrument * 0x9e3779b97f4a7c15ULL);
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
            return static_cast<std::size_t>(x ^ (x >> 31));
        }
    };
    std::unordered_map<std::uint64_t, std::int64_t> reserved_cash;
    std::unordered_map<PairKey, std::uint64_t, PairHash> reserved_assets;
    if (!reservations_.empty()) {
        reserved_cash.reserve(reservations_.size());
        reserved_assets.reserve(reservations_.size());
        for (const auto& [id, reservation] : reservations_) {
            if (id == 0 || operating_account(g.economy, reservation.participant_id) ||
                !accounts_.contains(reservation.participant_id) || !valid_instrument(reservation.instrument_id) ||
                reservation.cash < 0 || (reservation.cash == 0 && reservation.assets == 0))
                return invalid("Invalid reservation state");
            auto& cash_total = reserved_cash[reservation.participant_id];
            auto& asset_total = reserved_assets[{reservation.participant_id, reservation.instrument_id}];
            const auto sum = common::checked_add(cash_total, reservation.cash);
            if (!sum || reservation.assets > std::numeric_limits<std::uint64_t>::max() - asset_total)
                return invalid("Reservation total overflow");
            cash_total = sum.value();
            asset_total += reservation.assets;
        }
    }
    const auto held = [&](std::uint64_t account, std::uint64_t instrument) -> std::uint64_t {
        if (reserved_assets.empty()) return 0;
        const auto entry = reserved_assets.find({account, instrument});
        return entry == reserved_assets.end() ? 0 : entry->second;
    };
    for (const auto& [id, account] : accounts_) {
        const auto sum = common::checked_add(cash, account.cash);
        const std::int64_t expected_reserved_cash = [&]() -> std::int64_t {
            if (reserved_cash.empty()) return 0;
            const auto entry = reserved_cash.find(id);
            return entry == reserved_cash.end() ? 0 : entry->second;
        }();
        if (id != account.participant_id || account.cash < 0 || account.reserved_cash < 0 ||
            account.reserved_cash > account.cash || account.reserved_assets > account.asset_quantity ||
            account.reserved_cash != expected_reserved_cash || !sum ||
            account.additional_assets.size() != additional_totals.size())
            return invalid("Invalid account state");
        cash = sum.value();
        if (account.reserved_assets != held(id, primary_id) ||
            account.asset_quantity > std::numeric_limits<std::uint64_t>::max() - primary_total)
            return invalid("Invalid primary assets");
        primary_total += account.asset_quantity;
        auto total_it = additional_totals.begin();
        for (const auto& [instrument, position] : account.additional_assets) {
            if (total_it->id != instrument || position.reserved > position.quantity ||
                position.reserved != held(id, instrument) ||
                position.quantity > std::numeric_limits<std::uint64_t>::max() - total_it->total)
                return invalid("Invalid additional assets");
            total_it->total += position.quantity;
            ++total_it;
        }
    }
    if (cash != g.issued_cash || primary_total != g.issued_assets)
        return invalid("Supply mismatch");
    for (const auto& item : additional_totals)
        if (item.total != item.expected) return invalid("Additional supply mismatch");
    return common::Result<void>::success();
}

} // namespace basalt::economy
