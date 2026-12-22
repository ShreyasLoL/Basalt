#pragma once

#include "basalt/economy/conditions.hpp"
#include "basalt/economy/market_quality.hpp"
#include "basalt/economy/runtime.hpp"
#include <nlohmann/json.hpp>

namespace basalt::server {

// Operator-only projection. Trading strategies never consume this snapshot.
inline nlohmann::json operating_snapshot(const economy::RuntimeSnapshot& s) {
    using Json = nlohmann::json;
    using economy::Cause;
    const auto& g = s.genesis;
    const auto& p = g.economy;
    const auto step = s.virtual_time_ns >= g.start_time_ns
        ? static_cast<std::uint64_t>((s.virtual_time_ns - g.start_time_ns) / 1'000'000'000)
        : 0ULL;
    Json firms = Json::array(), releases = Json::array(), markets = Json::array();
    for (const auto& f : p.firms) {
        const auto treasury_it = s.accounts.find(f.treasury);
        if (treasury_it == s.accounts.end()) continue;
        firms.push_back({{"company", std::to_string(f.company_id)}, {"supplier", std::to_string(f.supplier)},
            {"treasury", std::to_string(f.treasury)}, {"cash", treasury_it->second.cash},
            {"payout_bps", f.dividend_bps}, {"unit_price", f.price}});
    }
    for (const auto& period : s.operations.reports) {
        if (period.empty()) continue;
        const auto id = period.front().period;
        const auto event = economy::conditions(g, id);
        const auto publish = id * p.period_steps + p.publication_steps;
        const char* reason = "Ordinary demand";
        switch (event.cause) {
        case Cause::DemandSlump: reason = "Demand contraction"; break;
        case Cause::InputOutage: reason = "Supplier outage"; break;
        case Cause::Expansion: reason = "Capacity expansion"; break;
        case Cause::Ordinary: break;
        }
        Json rows = Json::array();
        std::int64_t consumption = 0, arrears = 0, profit = 0;
        for (const auto& r : period) {
            consumption += r.sales;
            arrears += r.payable;
            profit += r.profit;
            rows.push_back({{"company", std::to_string(r.company_id)}, {"capacity", r.capacity},
                {"demand", r.demand}, {"produced", r.produced}, {"final_units", r.final_units},
                {"sales", r.sales}, {"input_sales", r.input_sales}, {"inputs", r.costs},
                {"wages", r.wages}, {"overhead", r.overhead}, {"profit", r.profit},
                {"dividends", r.dividends}, {"cash", r.cash}, {"payable", r.payable},
                {"writeoff", r.writeoff}, {"equity", r.equity()}, {"failed", r.failed}});
        }
        releases.push_back({{"period", id}, {"publish_step", publish}, {"cause", reason},
            {"affected", std::to_string(event.company_id)}, {"start", event.start}, {"duration", event.duration},
            {"consumption", consumption}, {"payable", arrears}, {"profit", profit}, {"statements", std::move(rows)}});
    }
    const auto metric = [](const auto& n) { return n ? Json(*n) : Json(nullptr); };
    const auto market = [&](const auto& snapshot, const std::string& symbol) {
        const auto q = economy::market_quality(snapshot.book, snapshot.trades);
        markets.push_back({{"symbol", symbol}, {"spread", metric(q.spread)}, {"bid_depth", q.bid_depth},
            {"ask_depth", q.ask_depth}, {"volume", q.volume}, {"fills", snapshot.trades.size()},
            {"truncated", snapshot.trades_truncated}, {"volatility_bps", metric(q.volatility_bps)},
            {"sweep_cost", metric(q.sweep_cost)}, {"signed_move", metric(q.signed_move)}});
    };
    market(s, g.asset_symbol);
    const auto household_it = s.accounts.find(p.household);
    const Json household_cash = household_it != s.accounts.end() ? Json(household_it->second.cash) : Json(nullptr);
    for (const auto& i : g.additional_instruments) {
        const auto market_it = s.additional_markets.find(i.instrument_id);
        if (market_it != s.additional_markets.end()) market(market_it->second, i.symbol);
    }
    return {{"schema", 1}, {"step", step}, {"period_steps", p.period_steps},
        {"household", std::to_string(p.household)}, {"household_cash", household_cash},
        {"firms", std::move(firms)}, {"history", std::move(releases)}, {"markets", std::move(markets)}};
}
} // namespace basalt::server
