#pragma once
#include "basalt/chronos/protocol.hpp"

namespace basalt::server::detail {

// Read only the independent experiment owned by this request. This record
// is for the researcher and never enters a strategy frame or replay hash.
inline nlohmann::json inspect_chronos(const chronos::Simulation& sim) {
    using Json = nlohmann::json;
    const auto& exchange = sim.exchange();
    const auto& g = exchange.ownership().genesis();
    Json markets = Json::array(), actors = Json::array(), fills = Json::array(), orders = Json::array();
    for (const auto& company : g.companies) {
        const auto id = company.instrument_id;
        const auto book = exchange.best_prices(id);
        const auto last = exchange.recent_trade_prices(id)[0];
        const auto totals = exchange.market_totals(id);
        markets.push_back({{"id", id}, {"name", company.name},
            {"bid", book.bid ? Json(*book.bid) : Json(nullptr)},
            {"ask", book.ask ? Json(*book.ask) : Json(nullptr)},
            {"last", last ? Json(*last) : Json(nullptr)},
            {"trades", totals.execution_count.value_or(0)}, {"volume", totals.volume.value_or(0)}});
    }
    for (const auto& actor : g.participants) {
        const auto id = actor.participant_id;
        const auto& account = exchange.ownership().accounts().at(id);
        const auto market = actor.instrument_id;
        const auto holding = market == g.instrument_id ?
            economy::AssetPosition{account.asset_quantity, account.reserved_assets} : account.additional_assets.at(market);
        actors.push_back({{"id", id}, {"market", market}, {"busy", sim.busy(id)},
            {"cash", account.cash}, {"reserved_cash", account.reserved_cash},
            {"assets", holding.quantity}, {"reserved_assets", holding.reserved},
            {"local", chronos::protocol::view_record(sim.local(id))}});
    }
    auto history = exchange.recent_trades();
    for (auto it = history.rbegin(); it != history.rend() && fills.size() < 100; ++it) {
        const auto& t = it->trade;
        fills.push_back({{"id", t.trade_id}, {"market", it->instrument_id},
            {"time_ns", std::to_string(t.timestamp_ns)}, {"price", t.price}, {"quantity", t.quantity},
            {"buyer", exchange.receipt(t.buy_order_id)->participant},
            {"seller", exchange.receipt(t.sell_order_id)->participant},
            {"buy", std::to_string(t.buy_order_id)}, {"sell", std::to_string(t.sell_order_id)}});
    }
    const auto working = exchange.working_orders();
    for (const auto& order : working) {
        if (orders.size() == 500) break;
        orders.push_back({{"id", std::to_string(order.id)}, {"actor", order.participant},
            {"market", order.instrument_id}, {"side", order.side == Side::Buy ? "Buy" : "Sell"},
            {"price", order.price}, {"remaining", order.remaining_quantity}});
    }
    const auto* next = sim.calendar().peek();
    return {{"markets", std::move(markets)}, {"actors", std::move(actors)},
        {"orders", std::move(orders)}, {"working", working.size()}, {"fills", std::move(fills)},
        {"next_ns", next ? Json(std::to_string(next->key.time.count())) : Json(nullptr)}};
}

// Trace and inspection data may contain 64-bit automatic order IDs. Leave
// the canonical checkpoint unchanged and make those display IDs lossless.
inline void stringify_large_ids(nlohmann::json& value) {
    if (value.is_number_unsigned() && value.get<std::uint64_t>() > 9007199254740991ULL)
        value = std::to_string(value.get<std::uint64_t>());
    else if (value.is_structured())
        for (auto& child : value) stringify_large_ids(child);
}

} // namespace basalt::server::detail
