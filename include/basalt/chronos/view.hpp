#pragma once

#include "basalt/chronos/time.hpp"
#include "basalt/economy/mandate.hpp"
#include <memory>

namespace basalt::chronos {

using ActorId = std::uint64_t;
using MarketId = std::uint64_t;
template<class T> using Snapshot = std::shared_ptr<const T>;

struct Quote {
    MarketId market{};
    FeedId sequence{};
    Instant published{};
    std::optional<Price> bid, ask, last, previous;
};
struct Bulletin {
    MarketId market{};
    Instant closed{}, published{};
    economy::Statement statement{};
    std::vector<std::int64_t> profits; // newest first, including this period
};
struct Balance {
    ActorId owner{};
    Revision revision{};
    Instant as_of{};
    std::int64_t cash{}, reserved_cash{};
    Quantity assets{}, reserved_assets{}, pending_buys{};
    std::vector<OrderId> automatic_orders;
};

struct View {
    Snapshot<Quote> quote;
    Snapshot<Bulletin> earnings;
    Snapshot<Balance> wallet;
    Instant market_received{}, news_received{}, account_received{};
    std::uint64_t gaps{}, stale{};

    void receive(Snapshot<Quote> q, Instant now) {
        if (q->published > now || q->market != quote->market)
            throw std::logic_error("invalid quote delivery");
        const auto prior = quote->sequence.value;
        if (q->sequence.value <= prior) { ++stale; return; }
        gaps += q->sequence.value - prior - 1;
        quote = std::move(q);
        market_received = now;
    }
    void receive(Snapshot<Bulletin> b, Instant now) {
        if (b->published > now || b->market != quote->market)
            throw std::logic_error("invalid public delivery");
        if (earnings && b->statement.period <= earnings->statement.period) { ++stale; return; }
        earnings = std::move(b);
        news_received = now;
    }
    void receive(Snapshot<Balance> b, Instant now) {
        if (b->owner != wallet->owner || b->as_of > now)
            throw std::logic_error("invalid account delivery");
        if (b->revision <= wallet->revision) { ++stale; return; }
        wallet = std::move(b);
        account_received = now;
    }
};

struct Observation {
    Instant started{};
    EventId decision{};
    View view;
    std::uint64_t slot{};
};

// Pure decision boundary. All mutable inputs come from the frozen view.
// The strategy receives neither the calendar nor a pointer to the exchange.
using Decisions = std::array<std::optional<economy::ParticipantDecision>, 2>;
[[nodiscard]] inline Decisions evaluate(economy::ParticipantConfig p, Price tick, std::uint32_t fee,
                                        std::uint64_t strategy_seed, const Observation& o) {
    using namespace economy;
    const auto& q = *o.view.quote;
    const auto& b = *o.view.wallet;
    if (b.owner != p.participant_id || q.market != p.instrument_id ||
        o.view.market_received > o.started || o.view.account_received > o.started ||
        o.view.news_received > o.started) throw std::logic_error("invalid strategy observation");
    if (const auto& news = o.view.earnings; news && p.mandate.reports) {
        const auto n = std::min<std::size_t>(p.mandate.horizon, news->profits.size());
        if (!n) throw std::logic_error("empty earnings window");
        std::int64_t sum{};
        for (std::size_t i=0; i<n; ++i) sum += news->profits[i];
        adjust_reference(p, EarningsSignal{news->statement.period, 0, n,
            sum / static_cast<std::int64_t>(n), news->statement.failed}, tick);
    }
    const auto cash = b.cash - b.reserved_cash;
    const auto budget = cash / 10000 * p.mandate.risk_bps + cash % 10000 * p.mandate.risk_bps / 10000;
    ParticipantObservation input{b.owner, strategy_seed, o.slot, budget,
        b.assets - b.reserved_assets, b.assets, tick, q.last, q.bid, q.ask, q.previous, fee, b.pending_buys};
    Decisions result{};
    using S = ParticipantStrategy;
    switch (p.strategy) {
    case S::MarketMaker: return decide_market_maker(p, input);
    case S::Value: result[0] = decide_value(p, input); break;
    case S::Momentum: result[0] = decide_momentum(p, input); break;
    case S::MeanReversion: result[0] = decide_mean_reversion(p, input); break;
    case S::LiquidityTaker: result[0] = decide_liquidity_taker(p, input); break;
    case S::Institutional: result[0] = rebalance(p, input); break;
    case S::Retail: result[0] = retail_order(p, input); break;
    case S::Noise: result[0] = decide_noise(p, input); break;
    }
    return result;
}

} // namespace basalt::chronos
