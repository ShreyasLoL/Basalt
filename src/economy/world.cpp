#include "basalt/economy/world.hpp"
#include <limits>
#include <algorithm>
#include "basalt/core/types.hpp"
#include <utility>

namespace basalt::economy {

common::Result<World> World::create(GenesisConfig config) {
    const auto fail = [](const char* message) {
        return common::Result<World>::failure({"INVALID_GENESIS", message});
    };
    if (config.version != 1 || config.world_id.empty() || config.start_time_ns < 0 ||
        config.currency.empty() || config.currency_decimals > 9 || config.issued_cash < 0 ||
        config.instrument_id == 0 || config.asset_symbol.empty() || config.tick_size <= 0 ||
        config.allocations.empty() || config.participant_model_version < 1 || config.participant_model_version > 7)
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
    std::sort(config.participants.begin(), config.participants.end(), [](const auto& a, const auto& b) {
        return a.participant_id < b.participant_id;
    });
    if (config.participant_model_version < 3 && !config.participants.empty())
        return fail("Participant configuration requires model 3");
    if (config.participants.size() > 10000 || (config.participant_model_version >= 3 && config.participants.empty()))
        return fail("Invalid participant configuration count");
    std::uint64_t previous_id = 0;
    for (const auto& participant : config.participants) {
        const auto maximum_price = common::checked_multiply(config.tick_size, static_cast<std::int64_t>(participant.reference_ticks) + 2);
        if (!world.accounts_.contains(participant.participant_id) || participant.participant_id == previous_id ||
            participant.interval_steps == 0 || participant.phase >= participant.interval_steps ||
            participant.reference_ticks < 3 || participant.inventory_limit == 0 ||
            (participant.strategy != ParticipantStrategy::Noise && participant.strategy != ParticipantStrategy::Value &&
             participant.strategy != ParticipantStrategy::MarketMaker && participant.strategy != ParticipantStrategy::Momentum &&
             participant.strategy != ParticipantStrategy::MeanReversion && participant.strategy != ParticipantStrategy::LiquidityTaker) ||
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
    world.genesis_ = std::move(config);
    return common::Result<World>::success(std::move(world));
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

common::Result<void> World::reserve(std::uint64_t id, Reservation reservation) {
    auto account = accounts_.find(reservation.participant_id);
    if (id == 0 || account == accounts_.end() || reservation.cash < 0 ||
        (reservation.cash == 0 && reservation.assets == 0) || reservations_.contains(id) ||
        reservation.cash > account->second.available_cash() || reservation.assets > account->second.available_assets())
        return invalid("Invalid reservation");
    reservations_.emplace(id, reservation);
    account->second.reserved_cash += reservation.cash;
    account->second.reserved_assets += reservation.assets;
    return common::Result<void>::success();
}

common::Result<void> World::release(std::uint64_t id, std::int64_t cash, std::uint64_t assets) {
    auto found = reservations_.find(id);
    if (found == reservations_.end() || cash < 0 || (cash == 0 && assets == 0) ||
        cash > found->second.cash || assets > found->second.assets) return invalid("Invalid reservation release");
    auto& account = accounts_.at(found->second.participant_id);
    account.reserved_cash -= cash;
    account.reserved_assets -= assets;
    found->second.cash -= cash;
    found->second.assets -= assets;
    if (found->second.cash == 0 && found->second.assets == 0) reservations_.erase(found);
    return common::Result<void>::success();
}

common::Result<void> World::settle(std::uint64_t buy_id, std::uint64_t sell_id,
                                   std::int64_t price, std::uint64_t quantity) {
    auto buy = reservations_.find(buy_id), sell = reservations_.find(sell_id);
    if (buy == reservations_.end() || sell == reservations_.end() || buy_id == sell_id ||
        buy->second.participant_id == sell->second.participant_id || price <= 0 || quantity == 0 ||
        quantity > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
        buy->second.assets != 0 || sell->second.cash != 0 || quantity > sell->second.assets)
        return invalid("Invalid settlement reservations or quantity");
    const auto cost = common::checked_multiply(price, static_cast<std::int64_t>(quantity));
    if (!cost || cost.value() > buy->second.cash) return invalid("Insufficient reserved cash");
    auto& buyer = accounts_.at(buy->second.participant_id);
    auto& seller = accounts_.at(sell->second.participant_id);
    const auto seller_cash = common::checked_add(seller.cash, cost.value());
    if (!seller_cash || quantity > std::numeric_limits<std::uint64_t>::max() - buyer.asset_quantity)
        return invalid("Settlement overflow");

    // All fallible validation precedes mutation. No external calls occur during this commit.
    buyer.cash -= cost.value();
    buyer.reserved_cash -= cost.value();
    buyer.asset_quantity += quantity;
    seller.cash = seller_cash.value();
    seller.asset_quantity -= quantity;
    seller.reserved_assets -= quantity;
    buy->second.cash -= cost.value();
    sell->second.assets -= quantity;
    if (buy->second.cash == 0) reservations_.erase(buy);
    if (sell->second.assets == 0) reservations_.erase(sell);
    return common::Result<void>::success();
}

common::Result<void> World::verify_invariants() const {
    std::int64_t cash = 0;
    std::uint64_t assets = 0;
    std::map<std::uint64_t, Reservation> totals;
    for (const auto& [id, reservation] : reservations_) {
        if (id == 0 || !accounts_.contains(reservation.participant_id) || reservation.cash < 0 ||
            (reservation.cash == 0 && reservation.assets == 0)) return invalid("Invalid reservation state");
        auto& total = totals[reservation.participant_id];
        const auto sum = common::checked_add(total.cash, reservation.cash);
        if (!sum || reservation.assets > std::numeric_limits<std::uint64_t>::max() - total.assets)
            return invalid("Reservation total overflow");
        total.cash = sum.value();
        total.assets += reservation.assets;
    }
    for (const auto& [id, account] : accounts_) {
        const auto sum = common::checked_add(cash, account.cash);
        if (id != account.participant_id || account.cash < 0 || account.reserved_cash < 0 ||
            account.reserved_cash > account.cash || account.reserved_assets > account.asset_quantity ||
            account.reserved_cash != totals[id].cash || account.reserved_assets != totals[id].assets || !sum ||
            account.asset_quantity > std::numeric_limits<std::uint64_t>::max() - assets)
            return invalid("Invalid account state");
        cash = sum.value();
        assets += account.asset_quantity;
    }
    if (cash != genesis_.issued_cash || assets != genesis_.issued_assets) return invalid("Supply mismatch");
    return common::Result<void>::success();
}

} // namespace basalt::economy
