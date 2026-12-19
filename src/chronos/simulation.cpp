#include "basalt/chronos/simulation.hpp"
#include "basalt/economy/default_genesis.hpp"
#include <set>

namespace basalt::chronos {
namespace {
economy::World create_world(const Config& c) {
    auto preset = economy::operating_genesis(c.scenario, c.population);
    if (!preset || c.version != 1 || !c.cadence_unit.count() || c.commands.size() > 10000)
        throw std::invalid_argument("invalid Chronos 1 configuration");
    preset->seed = c.economy_seed;
    auto world = economy::World::create(*preset);
    if (!world) throw std::invalid_argument(world.error().message);
    return std::move(world.value());
}
} // namespace

Simulation::Simulation(Config config)
    : config_(std::move(config)), queue_(Instant(1), config_.capacity, config_.cascade),
      service_(config_.service_limit), exchange_(create_world(config_)) {
    const auto& g = exchange_.ownership().genesis();
    const auto origin = queue_.now();
    if (Instant(g.start_time_ns) != origin || !g.events.empty() || g.version != 7)
        throw std::invalid_argument("unsupported operating preset");
    config_.defaults.validate();
    for (const auto& p : g.participants) {
        auto& actor = actors_[p.participant_id];
        actor.policy = p;
        actor.tick = g.tick_size;
        for (const auto& m : g.additional_instruments)
            if (m.instrument_id == p.instrument_id) actor.tick = m.tick_size;
        markets_[p.instrument_id].subscribers.push_back(p.participant_id);
        actor.view.quote = std::make_shared<Quote>(Quote{p.instrument_id, {}, origin, {}, {}, {}, {}});
        actor.view.wallet = balance(exchange_, p.participant_id, origin, {});
        actor.view.market_received = actor.view.account_received = origin;
        if (config_.autonomous) {
            const auto first = p.phase ? p.phase : p.interval_steps;
            queue_.seed(advance(origin, scale(config_.cadence_unit, first)), Phase::Wake,
                        p.participant_id, 0, {});
        }
    }
    queue_.seed(advance(origin, scale(legacy_step, g.economy.period_steps)), Phase::Close, 0, 0, {});
    for (const auto& [id, profile] : config_.profiles) {
        if (!actors_.contains(id)) throw std::invalid_argument("unknown profile owner");
        profile.validate();
    }
    std::map<ActorId, std::uint64_t> serials;
    std::set<OrderId> creates;
    for (const auto& command : config_.commands) {
        if (!actors_.contains(command.actor) || !command.order || command.order >= automatic_base ||
            (!command.cancel && !creates.insert(command.order).second))
            throw std::invalid_argument("invalid actor or duplicate/reserved client order ID");
        const auto ordinal = ++serials[command.actor];
        queue_.seed(command.send, Phase::Send, command.actor, 0, Instruction{command, ordinal});
    }
    stats_.peak_pending = queue_.size();
}

Delay Simulation::sample(Path path, ActorId id, std::uint64_t serial) const {
    const auto found = config_.profiles.find(id);
    const auto& profile = found == config_.profiles.end() ? config_.defaults : found->second;
    return profile.sample(path, config_.latency_seed, id, serial);
}

Snapshot<Balance> Simulation::balance(const economy::ExchangeWorld& exchange, ActorId id,
                                      Instant time, Revision revision) const {
    const auto& account = exchange.ownership().accounts().at(id);
    const auto instrument = actors_.at(id).policy.instrument_id;
    Balance b{id, revision, time, account.cash, account.reserved_cash, account.asset_quantity,
              account.reserved_assets, 0, {}};
    if (instrument != exchange.ownership().genesis().instrument_id) {
        const auto& holding = account.additional_assets.at(instrument);
        b.assets = holding.quantity;
        b.reserved_assets = holding.reserved;
    }
    for (auto order : exchange.working_order_ids(id)) {
        const auto& r = *exchange.receipt(order);
        if (r.instrument_id != instrument) continue;
        if (r.autonomous) b.automatic_orders.push_back(order);
        if (r.side == Side::Buy) b.pending_buys += r.quantity - r.cumulative_filled;
    }
    return std::make_shared<const Balance>(std::move(b));
}

void Simulation::notify(Next& next, Instant at, ActorId sender, const Instruction& request,
    std::string error, const economy::ExchangeWorld& exchange,
    const std::map<ActorId,std::vector<Update>>& changes) const {
    // An ack is a response to the sender only. It carries no account image.
    const auto ack = std::make_shared<const Notification>(Notification{{}, {}, request.transmission,
        request.decision, request.command.order, std::move(error)});
    next.add(advance(at, sample(Path::Ack, sender, request.ordinal)), Phase::Acknowledge, sender, 0, ack);
    const Revision revision{queue_.revision().value + 1};
    for (const auto& [id, updates] : changes) {
        const bool own = id == sender;
        const auto report = std::make_shared<const Notification>(Notification{
            balance(exchange, id, at, revision), updates, own ? request.transmission : EventId{},
            own ? request.decision : EventId{}, own ? request.command.order : 0, ack->error});
        const auto serial = stream(request.ordinal, 21, sender, 0);
        next.add(advance(at, sample(Path::Report, id, serial)), Phase::Report, id, 0, report);
    }
}

void Simulation::transport(Trace& trace, Transition& t, Next& next) {
    const auto& e = trace.event;
    auto m = std::get<Instruction>(e.data);
    const auto at = e.key.time;
    const auto actor = e.entity;
    if (e.key.phase == Phase::Send) {
        m.transmission = e.key.id;
        const auto path = m.command.cancel ? Path::Cancel : Path::Order;
        const auto arrival = advance(at, sample(path, actor, m.ordinal));
        next.add(arrival, Phase::Arrival, actor, arrival_rank(config_.tie_seed, arrival, actor, m.ordinal), m);
        ++t.stats.sent;
    } else if (e.key.phase == Phase::Arrival) {
        const auto slot = t.service.admit(at, sample(Path::Service, actor, m.ordinal));
        if (!slot) {
            trace.outcome = "SERVICE_FULL";
            ++t.stats.overloaded;
            notify(next, at, actor, m, trace.outcome, exchange_, {{actor, {}}});
            return;
        }
        ++t.stats.admitted;
        m.slot = *slot;
        trace.waiting_ns = static_cast<std::uint64_t>(elapsed(at, slot->start).count());
        next.add(slot->start, Phase::Service, actor, slot->ticket, m);
    } else {
        if (at != m.slot.start) throw std::logic_error("invalid service start");
        next.add(m.slot.finish, Phase::Settle, actor, m.slot.ticket, m);
    }
}

void Simulation::publish_market(Trace& trace, Transition& t, Next& next, MarketId market) {
    const auto at = trace.event.key.time;
    const auto& exchange = *t.exchange;
    const auto prices = exchange.recent_trade_prices(market);
    const auto quotes = exchange.best_prices(market);
    t.published = &markets_.at(market);
    const FeedId seq{t.published->sequence.value + 1};
    const auto q = std::make_shared<const Quote>(Quote{market, seq, at, quotes.bid, quotes.ask,
                                                        prices[0], prices[1]});
    for (const auto id : t.published->subscribers)
        next.add(advance(at, sample(Path::Market, id, seq.value)), Phase::Market, id, 0, q);
    ++t.stats.quotes;
}

void Simulation::settle(Trace& trace, Transition& t, Next& next) {
    const auto& e = trace.event;
    const auto& m = std::get<Instruction>(e.data);
    const auto& c = m.command;
    const auto at = e.key.time;
    t.service.complete(m.slot, at);
    t.exchange = std::make_unique<economy::ExchangeWorld>(exchange_);
    auto& exchange = *t.exchange;
    std::map<ActorId,std::vector<Update>> changes{{e.entity, {}}};
    auto snapshot = [&](OrderId order) {
        const auto& r = *exchange.receipt(order);
        changes[r.participant].push_back({order, r.current_status, r.cumulative_filled});
    };
    if (c.cancel) {
        const auto result = exchange.cancel(c.actor, c.order);
        if (!result) trace.outcome = "NOT_WORKING";
        else ++t.stats.cancelled;
    } else {
        const auto result = exchange.submit_instrument(t.actor.policy.instrument_id, c.actor, c.order,
            c.side, c.price, c.quantity, static_cast<TimestampNs>(at.count()), queue_.revision().value + 1,
            m.decision.value != 0);
        if (!result) trace.outcome = result.error().code + " " + result.error().message;
        else {
            ++t.stats.accepted;
            trace.trades = result.value().trades.size();
            t.stats.trades += trace.trades;
            for (const auto& fill : result.value().trades) snapshot(fill.trade.resting_order_id);
        }
    }
    if (trace.outcome.empty()) {
        snapshot(c.order);
        publish_market(trace, t, next, t.actor.policy.instrument_id);
    } else ++t.stats.rejected;
    notify(next, at, c.actor, m, trace.outcome, exchange, changes);
}

void Simulation::corporate(Trace& trace, Transition& t, Next& next) {
    const auto& e = trace.event;
    const auto at = e.key.time;
    if (e.key.phase == Phase::Publish) {
        const auto& news = std::get<Snapshot<Bulletin>>(e.data);
        for (auto id : markets_.at(news->market).subscribers) {
            const auto delivery = advance(at, sample(Path::Public, id, news->statement.period));
            next.add(delivery, Phase::Statement, id, 0, news);
        }
        return;
    }
    t.exchange = std::make_unique<economy::ExchangeWorld>(exchange_);
    const auto result = t.exchange->close_operations();
    if (!result) throw std::runtime_error(result.error().message);
    const auto& g = exchange_.ownership().genesis();
    const auto& records = t.exchange->operations();
    const auto publication = advance(at, scale(legacy_step, g.economy.publication_steps));
    for (std::size_t i=0; i<g.companies.size(); ++i) {
        const auto market = g.companies[i].instrument_id;
        Bulletin b{market, at, publication, records.reports.back().at(i), {}};
        for (auto it=records.reports.rbegin(); it!=records.reports.rend() && b.profits.size()<5; ++it)
            b.profits.push_back(it->at(i).profit);
        next.add(publication, Phase::Publish, market, 0, std::make_shared<const Bulletin>(std::move(b)));
    }
    // Settled distributions are private account information. These notices
    // contain only the recipient's resulting balances, never issuer reports.
    for (const auto& [id, actor] : actors_) {
        if (exchange_.ownership().accounts().at(id).cash == t.exchange->ownership().accounts().at(id).cash)
            continue;
        const auto wallet = balance(*t.exchange, id, at, Revision{queue_.revision().value + 1});
        const auto report = std::make_shared<const Notification>(Notification{wallet, {}, {}, {}, 0, {}});
        const auto lag = sample(Path::Report, id, stream(records.periods, 22, id, 0));
        next.add(advance(at, lag), Phase::Report, id, 0, report);
    }
    next.add(advance(at, scale(legacy_step, g.economy.period_steps)), Phase::Close, 0, 0, {});
}

} // namespace basalt::chronos
