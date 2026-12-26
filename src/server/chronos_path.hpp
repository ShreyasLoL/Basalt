#pragma once

#include "basalt/chronos/protocol.hpp"

namespace basalt::server::detail {

// A single replay supplies the full time series. Positions include reservations.
class ActorPath {
    chronos::ActorId id_;
    std::uint64_t stride_;
    nlohmann::json rows_ = nlohmann::json::array();
public:
    ActorPath(chronos::ActorId actor, std::uint64_t count)
        : id_(actor), stride_(std::max<std::uint64_t>(1, (count+159)/160)) {}

    void sample(const chronos::Simulation& s, bool final = false) {
        const auto revision = s.calendar().revision().value;
        if ((!final && revision % stride_) || (!rows_.empty() && rows_.back().at("revision") == revision)) return;
        if (rows_.size() >= 162) throw std::length_error("history sample limit");
        const auto& exchange = s.exchange();
        const auto& g = exchange.ownership().genesis();
        const auto& account = exchange.ownership().accounts().at(id_);
        // Chronos presets issue at most 10,000 shares per instrument. At the
        // exchange price ceiling all twelve positions and cash fit in int64.
        auto wealth = account.cash;
        for (const auto& company : g.companies) {
            const auto market = company.instrument_id;
            const auto price = exchange.recent_trade_prices(market)[0].value_or(company.fundamental_ticks);
            const auto held = market == g.instrument_id ? account.asset_quantity : account.additional_assets.at(market).quantity;
            wealth += price * static_cast<std::int64_t>(held);
        }
        rows_.push_back({{"revision",revision},{"time",std::to_string(s.calendar().now().count())},
            {"wealth",std::to_string(wealth)},{"cash",account.cash},{"reserved",account.reserved_cash},
            {"known",s.local(id_).wallet->cash}});
    }
    nlohmann::json take() { return std::move(rows_); }
};

} // namespace basalt::server::detail
