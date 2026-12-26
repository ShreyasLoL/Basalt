#pragma once

#include "basalt/chronos/calendar.hpp"
#include "basalt/chronos/effects.hpp"
#include "basalt/chronos/service.hpp"
#include "basalt/chronos/view.hpp"
#include "basalt/economy/exchange_world.hpp"
#include <variant>

namespace basalt::chronos {

inline constexpr std::uint64_t automatic_base = 1ULL << 62;
struct Command {
    Instant send{};
    ActorId actor{};
    OrderId order{};
    bool cancel{};
    Side side{Side::Buy};
    Price price{};
    Quantity quantity{};
};

struct StrategyRule {
    economy::ParticipantStrategy style{};
    std::uint32_t risk_bps{}, horizon{}, sensitivity{};
    bool reports{};
    std::uint64_t max_spread{};
};

struct Config {
    std::uint32_t version{1};
    std::string scenario{"equilibrium"};
    std::uint32_t population{96};
    std::uint64_t economy_seed{42}, latency_seed{42}, tie_seed{42}, strategy_seed{42};
    bool autonomous{true};
    Delay cadence_unit{legacy_step};
    std::size_t capacity{100000}, cascade{100000}, service_limit{1024};
    Profile defaults{};
    std::map<ActorId, Profile> profiles;
    std::vector<Command> commands;
    std::optional<economy::Intervention> production;
    std::vector<Window> windows;
    std::map<ActorId,StrategyRule> rules;
};

struct Instruction {
    Command command;
    std::uint64_t ordinal{};
    EventId decision{}, transmission{};
    Slot slot{};
};

struct Update {
    OrderId order{};
    OrderStatus status{};
    Quantity filled{};
};
struct Notification {
    Snapshot<Balance> balance;
    std::vector<Update> changes;
    EventId transmission{}, decision{};
    OrderId order{};
    std::string error;
};
using Payload = std::variant<std::monostate, Instruction, Snapshot<Notification>,
    Snapshot<Quote>, Snapshot<Bulletin>, Snapshot<Observation>>;
using Agenda = Calendar<Payload>;

struct Trace {
    Agenda::Item event;
    std::string outcome;
    std::uint64_t trades{};
    std::uint64_t waiting_ns{};
};

struct Statistics {
    std::uint64_t sent{}, admitted{}, overloaded{}, rejected{}, accepted{}, cancelled{},
        trades{}, quotes{}, deliveries{}, reports{}, acknowledgements{}, skipped{}, decisions{};
    std::size_t peak_pending{};
};

// One caller owns all mutation. Research accessors are privileged and are
// deliberately absent from the interface used by evaluate().
class Simulation {
public:
    explicit Simulation(Config config);
    [[nodiscard]] const Agenda& calendar() const noexcept { return queue_; }
    [[nodiscard]] const Config& config() const noexcept { return config_; }
    [[nodiscard]] const economy::ExchangeWorld& exchange() const noexcept { return exchange_; }
    [[nodiscard]] const Service& service() const noexcept { return service_; }
    [[nodiscard]] const Statistics& statistics() const noexcept { return stats_; }
    [[nodiscard]] const View& local(ActorId id) const { return actors_.at(id).view; }
    [[nodiscard]] bool busy(ActorId id) const { return actors_.at(id).busy(); }
    Trace step();

private:
    struct Actor {
        economy::ParticipantConfig policy;
        Price tick{};
        View view;
        std::uint64_t wakes{}, outstanding{};
        bool computing{};
        bool busy() const noexcept { return computing || outstanding; }
    };
    struct Market {
        FeedId sequence{};
        std::vector<ActorId> subscribers;
    };
    struct Transition {
        Service service;
        Statistics stats;
        Actor actor{};
        std::unique_ptr<economy::ExchangeWorld> exchange;
        Market* published{};
    };
    Config config_;
    Agenda queue_;
    Service service_;
    economy::ExchangeWorld exchange_;
    Statistics stats_;
    std::map<ActorId, Actor> actors_;
    std::map<MarketId, Market> markets_;

    Delay sample(Path, ActorId, std::uint64_t) const;
    bool active(Effect kind, ActorId id) const noexcept;
    Snapshot<Balance> balance(const economy::ExchangeWorld&, ActorId, Instant, Revision,
                              const std::vector<OrderId>* working_orders = nullptr) const;
    using Next = Agenda::Successors;
    void transport(Trace&, Transition&, Next&);
    void settle(Trace&, Transition&, Next&);
    void publish_market(Trace&, Transition&, Next&, MarketId);
    void corporate(Trace&, Transition&, Next&);
    void participant(Trace&, Transition&, Next&);
    void notify(Next&, Instant, ActorId, const Instruction&, std::string,
                const economy::ExchangeWorld&, const std::map<ActorId,std::vector<Update>>&) const;
};

} // namespace basalt::chronos
