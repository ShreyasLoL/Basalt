#pragma once
#include "basalt/chronos/protocol.hpp"
#include "chronos_ledger.hpp"
#include <stdexcept>

namespace basalt::server::detail {

inline std::function<bool(const chronos::Simulation&, const nlohmann::json&)>
breakpoint(const std::string& mode) {
    if (mode.empty()) return {};
    return [mode](const chronos::Simulation& sim, const nlohmann::json& event) {
        if (mode == "trade") return event.at("trades") != 0;
        if (mode == "wait") return event.at("wait_ns") != "0";
        if (mode == "reject") return event.at("outcome") != "" &&
            (event.at("phase") == "settle" || event.at("phase") == "arrival");
        if (mode == "drop") {
            if (event.at("trades") == 0) return false;
            const auto market = sim.local(event.at("entity").get<chronos::ActorId>()).quote->market;
            const auto prices = sim.exchange().recent_trade_prices(market);
            return prices[0] && prices[1] && *prices[0] * 10 <= *prices[1] * 9;
        }
        return event.at("phase") == mode;
    };
}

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
        auto candles = Json::array();
        const auto bars = exchange.bars(id);
        for (std::size_t i = bars.size() > 120 ? bars.size()-120 : 0; i < bars.size(); ++i) {
            const auto& b = bars[i];
            candles.push_back({{"time",std::to_string(b.start_ns)},{"open",b.open},{"high",b.high},
                {"low",b.low},{"close",b.close},{"volume",b.volume},{"count",b.trade_count}});
        }
        markets.push_back({{"id", id}, {"name", company.name}, {"sector", company.sector},
            {"company",company.company_id},{"candles",std::move(candles)},{"reference",company.fundamental_ticks},
            {"bid", book.bid ? Json(*book.bid) : Json(nullptr)},
            {"ask", book.ask ? Json(*book.ask) : Json(nullptr)},
            {"last", last ? Json(*last) : Json(nullptr)},
            {"trades", totals.execution_count.value_or(0)}, {"volume", totals.volume.value_or(0)}});
    }
    const auto& accounts = exchange.ownership().accounts();
    std::map<chronos::ActorId, economy::Allocation> opening;
    std::map<chronos::ActorId, Json> positions;
    for (const auto& a : g.allocations) {
        opening.emplace(a.participant_id, a);
        positions[a.participant_id] = Json::array();
        positions[a.participant_id].push_back({g.instrument_id,a.asset_quantity,accounts.at(a.participant_id).asset_quantity});
    }
    for (const auto& instrument : g.additional_instruments)
        for (const auto& a : instrument.allocations)
            positions.at(a.participant_id).push_back({instrument.instrument_id,a.quantity,
                accounts.at(a.participant_id).additional_assets.at(instrument.instrument_id).quantity});
    for (const auto& actor : g.participants) {
        const auto id = actor.participant_id;
        const auto account_it = accounts.find(id);
        if (account_it == accounts.end()) throw std::logic_error("chronos participant account missing");
        const auto& account = account_it->second;
        const auto market = actor.instrument_id;
        economy::AssetPosition holding{};
        if (market == g.instrument_id) {
            holding = {account.asset_quantity, account.reserved_assets};
        } else {
            const auto pos_it = account.additional_assets.find(market);
            if (pos_it == account.additional_assets.end()) throw std::logic_error("chronos participant position missing");
            holding = pos_it->second;
        }
        actors.push_back({{"id", id}, {"market", market}, {"busy", sim.busy(id)},
            {"strategy", static_cast<unsigned>(actor.strategy)},{"risk",actor.mandate.risk_bps},
            {"reports",actor.mandate.reports},{"sensitivity",actor.mandate.sensitivity},{"horizon",actor.mandate.horizon},
            {"opening",opening.at(id).cash},{"positions",std::move(positions.at(id))},
            {"cash", account.cash}, {"reserved_cash", account.reserved_cash},
            {"assets", holding.quantity}, {"reserved_assets", holding.reserved},
            {"local", chronos::protocol::view_record(sim.local(id))}});
    }
    auto history = exchange.recent_trades();
    for (auto it = history.rbegin(); it != history.rend() && fills.size() < 100; ++it) {
        const auto& t = it->trade;
        const auto* buy_receipt = exchange.receipt(t.buy_order_id);
        const auto* sell_receipt = exchange.receipt(t.sell_order_id);
        if (buy_receipt == nullptr || sell_receipt == nullptr) throw std::logic_error("chronos execution receipt missing");
        fills.push_back({{"id", t.trade_id}, {"market", it->instrument_id},
            {"revision", (t.aggressor_order_id == t.buy_order_id ? buy_receipt : sell_receipt)->accepted_revision},
            {"aggressor", t.aggressor_order_id == t.buy_order_id ? "buy" : "sell"},
            {"time_ns", std::to_string(t.timestamp_ns)}, {"price", t.price}, {"quantity", t.quantity},
            {"buyer", buy_receipt->participant},
            {"seller", sell_receipt->participant},
            {"buy", std::to_string(t.buy_order_id)}, {"sell", std::to_string(t.sell_order_id)}});
    }
    const auto working = exchange.working_orders();
    for (const auto& order : working) {
        if (orders.size() == 500) break;
        orders.push_back({{"id", std::to_string(order.id)}, {"actor", order.participant},
            {"market", order.instrument_id}, {"side", order.side == Side::Buy ? "Buy" : "Sell"},
            {"price", order.price}, {"remaining", order.remaining_quantity}});
    }
    Json reports = Json::array();
    for (const auto& period : exchange.operations().reports)
        for (const auto& firm : period)
            reports.push_back({{"period",firm.period},{"company",firm.company_id},{"capacity",firm.capacity},
                {"demand",firm.demand},{"produced",firm.produced},{"sales",firm.sales},{"profit",firm.profit},
                {"dividends",firm.dividends},{"cash",firm.cash},{"payable",firm.payable},{"failed",firm.failed}});
    const auto* next = sim.calendar().peek();
    return {{"ledger",chronos_ledger(exchange)},{"reports",std::move(reports)},
        {"markets", std::move(markets)}, {"actors", std::move(actors)},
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
