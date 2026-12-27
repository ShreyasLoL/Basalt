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
    for (const auto& [id,rule] : c.rules) {
        if (!id || id > preset->participants.size()) throw std::invalid_argument("invalid policy owner");
        auto& p = preset->participants.at(id-1);
        if (p.participant_id != id) throw std::logic_error("unexpected participant ordering");
        p.strategy = rule.style;
        p.mandate.risk_bps = rule.risk_bps;
        p.mandate.horizon = rule.horizon;
        p.mandate.sensitivity = rule.sensitivity;
        p.mandate.reports = rule.reports;
    }
    if (c.production) {
        preset->version = 8;
        preset->participant_model_version = 12;
        preset->economy.trial = *c.production;
    }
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
    if (Instant(g.start_time_ns) != origin || !g.events.empty() || g.version != (config_.production ? 8U : 7U))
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

bool Simulation::active(Effect kind, ActorId id) const noexcept {
    return std::any_of(config_.windows.begin(), config_.windows.end(), [&](const Window& window) {
        return window.applies(kind,queue_.revision(),id);
    });
}

Delay Simulation::sample(Path path, ActorId id, std::uint64_t serial) const {
    const auto found = config_.profiles.find(id);
    const auto& profile = found == config_.profiles.end() ? config_.defaults : found->second;
    auto delay = profile.sample(path, config_.latency_seed, id, serial);
    for (const auto& w : config_.windows) {
        if ((path == Path::Market && w.applies(Effect::Quotes,queue_.revision(),id)) ||
            (path == Path::Report && w.applies(Effect::Reports,queue_.revision(),id)) ||
            (path == Path::Service && w.applies(Effect::Service,queue_.revision(),id)))
            delay = extend_delay(delay,w.extra);
    }
    return delay;
}

Snapshot<Balance> Simulation::balance(const economy::ExchangeWorld& exchange, ActorId id,
                                      Instant time, Revision revision,
                                      const std::vector<OrderId>* working_orders) const {
    const auto& account = exchange.ownership().accounts().at(id);
    const auto instrument = actors_.at(id).policy.instrument_id;
    Balance b{id, revision, time, account.cash, account.reserved_cash, account.asset_quantity,
              account.reserved_assets, 0, {}};
    if (instrument != exchange.ownership().genesis().instrument_id) {
        const auto& holding = account.additional_assets.at(instrument);
        b.assets = holding.quantity;
        b.reserved_assets = holding.reserved;
    }
    const auto collect = [&](const std::vector<OrderId>& orders) {
        for (auto order : orders) {
            const auto& r = *exchange.receipt(order);
            if (r.instrument_id != instrument) continue;
            if (r.autonomous) b.automatic_orders.push_back(order);
            if (r.side == Side::Buy) b.pending_buys += r.quantity - r.cumulative_filled;
        }
    };
    if (working_orders) collect(*working_orders);
    else collect(exchange.working_order_ids(id));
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
        auto report = std::make_shared<Notification>();
        report->balance = balance(exchange, id, at, revision);
        report->changes = updates;
        report->error = ack->error;
        if (id == sender) {
            report->transmission = request.transmission;
            report->decision = request.decision;
            report->order = request.command.order;
        }
        const auto serial = stream(request.ordinal, 21, sender, 0);
        next.add(advance(at, sample(Path::Report, id, serial)), Phase::Report, id, 0, std::move(report));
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
    if (!c.cancel && (active(Effect::Halt,c.actor) ||
        (c.side == Side::Buy && active(Effect::BuyFreeze,c.actor)))) {
        trace.outcome = active(Effect::Halt,c.actor) ? "TRADING_HALT" : "BUY_FREEZE";
        ++t.stats.rejected;
        notify(next, at, c.actor, m, trace.outcome, exchange_, {{c.actor, {}}});
        return;
    }
    auto result = c.cancel ? exchange_.preview_cancel(c.actor, c.order) :
        exchange_.preview_limit(t.actor.policy.instrument_id, c.actor, c.order, c.side, c.price,
            c.quantity, static_cast<TimestampNs>(at.count()), queue_.revision().value + 1,
            m.decision.value != 0);
    if (!result) {
        trace.outcome = c.cancel ? "NOT_WORKING" : result.error().code + " " + result.error().message;
        ++t.stats.rejected;
        notify(next, at, c.actor, m, trace.outcome, exchange_, {{c.actor, {}}});
        return;
    }
    t.exchange = std::move(result.value());
    std::map<ActorId,std::vector<Update>> changes;
    auto snapshot = [&](OrderId order) {
        const auto& r = *t.exchange->receipt(order);
        changes[r.participant].push_back({order, r.current_status, r.cumulative_filled});
    };
    if (c.cancel) ++t.stats.cancelled;
    else {
        ++t.stats.accepted;
        const auto& fills = t.exchange->receipt(c.order)->result.trades;
        trace.trades = fills.size();
        t.stats.trades += trace.trades;
        for (const auto& fill : fills) snapshot(fill.trade.resting_order_id);
    }
    snapshot(c.order);
    publish_market(trace, t, next, t.actor.policy.instrument_id);
    notify(next, at, c.actor, m, {}, *t.exchange, changes);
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
    std::optional<std::map<std::uint64_t, std::vector<OrderId>>> working_by_actor;
    const std::vector<OrderId> empty_orders;
    for (const auto& [id, actor] : actors_) {
        if (exchange_.ownership().accounts().at(id).cash == t.exchange->ownership().accounts().at(id).cash)
            continue;
        if (!working_by_actor) working_by_actor = t.exchange->working_order_ids_by_participant();
        const auto found = working_by_actor->find(id);
        const auto* orders = found == working_by_actor->end() ? &empty_orders : &found->second;
        const auto wallet = balance(*t.exchange, id, at, Revision{queue_.revision().value + 1}, orders);
        const auto report = std::make_shared<const Notification>(Notification{wallet, {}, {}, {}, 0, {}});
        const auto lag = sample(Path::Report, id, stream(records.periods, 22, id, 0));
        next.add(advance(at, lag), Phase::Report, id, 0, report);
    }
    next.add(advance(at, scale(legacy_step, g.economy.period_steps)), Phase::Close, 0, 0, {});
}

void Simulation::participant(Trace& trace, Transition& t, Next& next) {
    const auto& e = trace.event;
    const auto id = e.entity;
    const auto at = e.key.time;
    auto& a = t.actor;
    const auto& policy = a.policy;
    switch (e.key.phase) {
    case Phase::Market:
        a.view.receive(std::get<Snapshot<Quote>>(e.data), at);
        ++t.stats.deliveries;
        break;
    case Phase::Statement:
        a.view.receive(std::get<Snapshot<Bulletin>>(e.data), at);
        break;
    case Phase::Report: {
        const auto& report = *std::get<Snapshot<Notification>>(e.data);
        a.view.receive(report.balance, at);
        if (report.decision.value) {
            if (!a.outstanding) throw std::logic_error("unexpected decision response");
            --a.outstanding; // even an overtaken snapshot completes its own request
        }
        ++t.stats.reports;
        break;
    }
    case Phase::Acknowledge:
        ++t.stats.acknowledgements;
        break;
    case Phase::Wake:
        next.add(advance(at, scale(config_.cadence_unit, policy.interval_steps)), Phase::Wake, id, 0, {});
        ++a.wakes;
        if (a.busy()) { ++t.stats.skipped; break; }
        a.computing = true;
        next.add(advance(at, sample(Path::Observe, id, a.wakes)), Phase::Observe, id, 0, {});
        break;
    case Phase::Observe: {
        const auto frame = std::make_shared<const Observation>(Observation{at, e.key.id, a.view, a.wakes});
        next.add(advance(at, sample(Path::Compute, id, a.wakes)), Phase::Decide, id, 0, frame);
        break;
    }
    case Phase::Decide: {
        const auto& frame = *std::get<Snapshot<Observation>>(e.data);
        ++t.stats.decisions;
        a.computing = false;
        auto issue = [&](Command command) {
            if (a.outstanding >= 2 || frame.slot >= (1ULL << 47))
                throw std::overflow_error("decision instruction budget exhausted");
            const auto ordinal = automatic_base + 2 * frame.slot + a.outstanding;
            if (!command.cancel)
                command.order = automatic_base + (frame.slot << 15) + (id << 1) + a.outstanding;
            next.add(at, Phase::Send, id, 0, Instruction{command, ordinal, frame.decision});
            ++a.outstanding;
        };
        const auto& working = frame.view.wallet->automatic_orders;
        if (!working.empty()) {
            for (auto order : working) issue(Command{at, id, order, true});
        } else if (active(Effect::Withdraw,id)) {
            trace.outcome = "WITHDRAW";
        } else if (active(Effect::Liquidate,id)) {
            const auto& wallet = *frame.view.wallet;
            const auto free = wallet.assets - wallet.reserved_assets;
            if (free) issue(Command{at,id,0,false,Side::Sell,a.tick,free});
            trace.outcome = free ? "LIQUIDATE" : "NO_INVENTORY";
        } else {
            const auto rule = config_.rules.find(id);
            if (rule != config_.rules.end() && rule->second.max_spread) {
                // Only the quote available when observation began may gate entry.
                const auto& quote = *frame.view.quote;
                if (!quote.bid || !quote.ask || *quote.ask < *quote.bid ||
                    static_cast<std::uint64_t>(*quote.ask - *quote.bid) > rule->second.max_spread) {
                    trace.outcome = "SPREAD_FILTER";
                    break;
                }
            }
            const auto seed = stream(config_.strategy_seed, 23, id, 0);
            const auto decisions = evaluate(policy, a.tick, exchange_.ownership().genesis().buyer_fee_bps, seed, frame);
            for (const auto& d : decisions)
                if (d) issue(Command{at, id, 0, false, d->side, d->limit, d->quantity});
        }
        break;
    }
    default: throw std::logic_error("invalid participant phase");
    }
}

Trace Simulation::step() {
    Trace trace{};
    queue_.step([&](const Agenda::Item& e, Next& next) {
        trace.event = e;
        Transition t{service_, stats_, {}, {}, nullptr};
        const auto corporate_event = e.key.phase == Phase::Close || e.key.phase == Phase::Publish;
        auto* actor = corporate_event ? nullptr : &actors_.at(e.entity);
        if (actor) t.actor = *actor;
        switch (e.key.phase) {
        case Phase::Close:
        case Phase::Publish: corporate(trace, t, next); break;
        case Phase::Send:
        case Phase::Arrival:
        case Phase::Service: transport(trace, t, next); break;
        case Phase::Settle: settle(trace, t, next); break;
        default: participant(trace, t, next); break;
        }
        return [this, actor, t=std::move(t)]() mutable noexcept {
            static_assert(std::is_nothrow_move_assignable_v<Actor>);
            if (t.exchange) exchange_.swap(*t.exchange);
            if (t.published) ++t.published->sequence.value;
            if (actor) *actor = std::move(t.actor);
            service_ = t.service;
            stats_ = t.stats;
            stats_.peak_pending = std::max(stats_.peak_pending, queue_.size());
        };
    });
    return trace;
}

} // namespace basalt::chronos
