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

} // namespace basalt::chronos
