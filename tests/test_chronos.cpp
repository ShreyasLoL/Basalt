#include "basalt/chronos/calendar.hpp"
#include "basalt/chronos/latency.hpp"
#include "basalt/chronos/service.hpp"
#include "basalt/chronos/view.hpp"
#include "basalt/chronos/simulation.hpp"
#include "basalt/chronos/metrics.hpp"
#include "basalt/chronos/time.hpp"
#include <gtest/gtest.h>
#include <type_traits>

namespace basalt::chronos {
static_assert(!std::is_convertible_v<Measurement, Delay>);
static_assert(!std::is_convertible_v<Instant, WallTime>);
static_assert(!std::is_convertible_v<EventId, FeedId>);
static_assert(!std::is_convertible_v<Revision, EventId>);

TEST(Chronos, ExactTimeDomainsAndBounds) {
    const auto end = parse_ns<VirtualClock>("9223372036854775807");
    EXPECT_EQ(display(end), "9223372036.854775807 s");
    EXPECT_EQ(advance(Instant(7), scale(legacy_step, 30)), Instant(30000000007LL));
    EXPECT_EQ(elapsed(Instant(8), Instant(9)), Delay(1));
    EXPECT_THROW((void)elapsed(end, Instant()), std::invalid_argument);
    EXPECT_THROW((void)advance(end, Delay(1)), std::overflow_error);
    EXPECT_THROW((void)scale(legacy_step, UINT64_MAX), std::overflow_error);
    EXPECT_THROW((void)Delay(-1), std::invalid_argument);
    for (auto bad : {"", "-0", "-1", "+2", "01", "1.5", "3us", "9223372036854775808"})
        EXPECT_THROW((void)parse_ns<VirtualInterval>(bad), std::invalid_argument);
}
TEST(Chronos, SkipEmptyTimeAndRespectCausalRounds) {
    Calendar<int> q(Instant(12), 16, 10);
    auto at = Instant(1'000'000'000'012);
    const auto parent = q.seed(at, Phase::Decide, 1, 3, 1);
    q.seed(at, Phase::Arrival, 2, 4, 3);
    q.seed(at, Phase::Arrival, 3, 1, 2);
    EXPECT_EQ(q.pending().front().key.id, parent);
    std::vector<int> order;
    while (q.peek()) {
        q.step([&](const auto& e, auto& children) {
            order.push_back(e.data);
            if (e.data == 1) {
                children.add(at, Phase::Wake, 1, 0, 5);
                children.add(at, Phase::Settle, 1, 0, 4);
            }
            if (e.data >= 4) EXPECT_EQ(e.parent, parent);
            return []() noexcept {};
        });
    }
    EXPECT_EQ(order, (std::vector<int>{1,2,3,4,5}));
    EXPECT_EQ(q.now(), at);
    EXPECT_EQ(q.revision().value, 5U);
}

TEST(Chronos, ScratchStorageReleasesRolledBackDescendantsBeforeRetry) {
    Calendar<std::shared_ptr<int>> q(Instant(1), 3, 10);
    q.seed(Instant(2), Phase::Wake, 1, 0, {});
    std::weak_ptr<int> probe;
    auto fail = [&](const auto&, auto& next) {
        auto data = std::make_shared<int>(1);
        probe = data;
        next.add(Instant(3), Phase::Wake, 1, 0, data);
        next.add(Instant(1), Phase::Wake, 1, 0, data);
        return []() noexcept {};
    };
    EXPECT_THROW(q.step(fail), std::invalid_argument);
    EXPECT_TRUE(probe.expired());
    q.step([](const auto&, auto& next) {
        next.add(Instant(3), Phase::Wake, 1, 0, std::make_shared<int>(2));
        return []() noexcept {};
    });
    ASSERT_EQ(q.size(),1U);
    EXPECT_EQ(*q.peek()->data,2);
}

TEST(Chronos, FailedPreparationPreservesHeadClockAndSequence) {
    Calendar<int> q(Instant(0), 1, 2);
    q.seed(Instant(8), Phase::Wake, 7, 0, 1);
    const auto before = q.peek()->key;
    auto bad = [&](const auto&, auto& children) {
        children.add(Instant(8), Phase::Wake, 7, 0, 2);
        children.add(Instant(8), Phase::Wake, 7, 0, 3);
        return []() noexcept {};
    };
    EXPECT_THROW(q.step(bad), std::length_error);
    EXPECT_EQ(q.peek()->key, before);
    EXPECT_EQ(q.now(), Instant(0));
    auto repeat = [](const auto& e, auto& children) {
        children.add(e.key.time, Phase::Wake, 7, 0, 2);
        return []() noexcept {};
    };
    q.step(repeat);
    EXPECT_EQ(q.peek()->key.id.value, 2U);
    q.step(repeat);
    EXPECT_THROW(q.step(repeat), std::length_error);
    EXPECT_EQ(q.revision().value, 2U);
    EXPECT_EQ(q.peek()->key.id.value, 3U);
}

TEST(Chronos, RejectCausalInversionAndReentrantMutation) {
    Calendar<int> q(Instant(1), 4, 4);
    EXPECT_THROW(q.seed(Instant(0), Phase::Send, 1, 0, 1), std::invalid_argument);
    q.seed(Instant(2), Phase::Send, 1, 0, 1);
    auto bad = [&](const auto&, auto& children) {
        EXPECT_THROW(q.seed(Instant(1), Phase::Arrival, 2, 0, 2), std::logic_error);
        children.add(Instant(1), Phase::Arrival, 1, 0, 2);
        return []() noexcept {};
    };
    EXPECT_THROW(q.step(bad), std::invalid_argument);
    EXPECT_EQ(q.revision().value, 0U);
    EXPECT_EQ(q.size(), 1U);
}
TEST(Chronos, IndependentBoundedLatencySamples) {
    Profile p;
    p.paths[0] = {Delay(30), Delay(33)};
    p.paths[1].empirical = {Delay(8), Delay(15), Delay(15)};
    p.paths[2] = {Delay(17), Delay(17)};
    p.validate();
    std::array<unsigned,4> buckets{};
    for (unsigned i=0; i<1000; ++i) {
        const auto a = p.sample(Path::Public, 42, 1, i);
        const auto b = p.sample(Path::Market, 42, 1, i);
        ASSERT_TRUE(b == Delay(8) || b == Delay(15));
        ASSERT_EQ(p.sample(Path::Observe, 42, 1, i), Delay(17));
        ASSERT_EQ(a, p.sample(Path::Public, 42, 1, i));
        ++buckets.at(static_cast<std::size_t>(a.count()-30));
    }
    for (const auto n : buckets) EXPECT_GT(n, 180U);
    p.paths[0].minimum = Delay(34);
    EXPECT_THROW(p.validate(), std::invalid_argument);
    p.paths[0] = {};
    p.paths[1].maximum = Delay(1);
    EXPECT_THROW(p.validate(), std::invalid_argument);
    p.paths[1].maximum = Delay();
    p.paths[1].empirical.resize(257);
    EXPECT_THROW(p.validate(), std::invalid_argument);
}
TEST(Chronos, BusyServiceRejectsWithoutChangingReservations) {
    Service s(2);
    auto a = s.admit(Instant(5), Delay(7)).value();
    auto b = s.admit(Instant(6), Delay()).value();
    EXPECT_EQ(elapsed(b.arrival, b.start), Delay(6));
    EXPECT_FALSE(s.admit(Instant(12), Delay(3)));
    EXPECT_THROW(s.complete(b, b.finish), std::logic_error);
    EXPECT_EQ(s.busy(), 2U);
    s.complete(a, Instant(12));
    s.complete(b, Instant(12));
    EXPECT_THROW((void)s.admit(Instant(INT64_MAX), Delay(1)), std::overflow_error);
    EXPECT_EQ(s.busy(), 0U);
    EXPECT_EQ(s.tail(), Instant(12));
    EXPECT_EQ(s.admit(Instant(17), Delay(3))->finish, Instant(20));
}

TEST(Chronos, BothParticipantsWinEqualTimeLottery) {
    unsigned first = 0;
    for (unsigned seed=0; seed<4096; ++seed)
        first += arrival_rank(seed, Instant(42), 1, 1) < arrival_rank(seed, Instant(42), 2, 1);
    EXPECT_GT(first, 1850U);
    EXPECT_LT(first, 2246U);
}
TEST(Chronos, FrozenViewsSurviveGapsAndOutOfOrderDelivery) {
    View v{};
    v.quote = std::make_shared<Quote>(Quote{9001, {}, Instant(1), {}, {}, {}, {}});
    v.wallet = std::make_shared<Balance>(Balance{1, {}, Instant(1), 1000, 0, 10, 0, 0, {}});
    auto q = std::make_shared<Quote>(*v.quote);
    q->sequence = {3};
    q->published = Instant(4);
    q->ask = 50;
    EXPECT_THROW(v.receive(q, Instant(3)), std::logic_error);
    const Observation before{Instant(3), {1}, v, 1};
    v.receive(q, Instant(4));
    v.receive(before.view.quote, Instant(5));
    EXPECT_EQ(v.stale, 1U);
    EXPECT_EQ(v.gaps, 2U);
    economy::ParticipantConfig p{1, 1, 0, 50, 20, economy::ParticipantStrategy::Retail, 9001};
    EXPECT_FALSE(evaluate(p, 1, 0, 1, before)[0]);
    EXPECT_TRUE(evaluate(p, 1, 0, 1, {Instant(4), {2}, v, 2})[0]);
    auto private_data = std::make_shared<Balance>(*v.wallet);
    private_data->owner = 2;
    EXPECT_THROW(v.receive(private_data, Instant(5)), std::logic_error);
}
Config manual() {
    Config c;
    c.autonomous = false;
    c.population = 24;
    return c;
}

TEST(Chronos, WorldStartsFromUnmodifiedEquilibriumAndRejectsInvalidRoots) {
    auto c = manual();
    Simulation sim(c);
    EXPECT_EQ(sim.calendar().peek()->key.time, Instant(30000000001LL));
    EXPECT_EQ(sim.local(1).wallet->cash, sim.exchange().ownership().accounts().at(1).cash);
    EXPECT_EQ(sim.local(2).wallet->assets, sim.exchange().ownership().accounts().at(2).additional_assets.at(9002).quantity);
    c.commands = {{Instant(2), 1, 42}, {Instant(3), 13, 42}};
    EXPECT_THROW((void)Simulation(c), std::invalid_argument);
    c.commands.clear();
    c.profiles[10001] = {};
    EXPECT_THROW((void)Simulation(c), std::invalid_argument);
}
std::vector<Trace> through(Simulation& sim, std::int64_t ns) {
    std::vector<Trace> result;
    while (sim.calendar().peek()->key.time <= Instant(ns)) {
        if (result.size() >= 100000) throw std::logic_error("test budget exhausted");
        result.push_back(sim.step());
    }
    return result;
}

void fixed(Profile& p, Path path, std::int64_t ns) {
    p.paths.at(static_cast<std::size_t>(path)) = {Delay(ns), Delay(ns)};
}

TEST(Chronos, ExchangeActsOnlyAtCompletionAndParticipantsLearnLater) {
    auto c = manual();
    c.commands = {{Instant(10), 1, 1, false, Side::Sell, 50, 3},
                  {Instant(11), 13, 2, false, Side::Buy, 51, 2}};
    fixed(c.defaults, Path::Order, 3);
    fixed(c.defaults, Path::Service, 5);
    fixed(c.defaults, Path::Report, 7);
    fixed(c.defaults, Path::Market, 10);
    Simulation s(c);
    const auto& x = s.exchange();
    through(s, 17);
    EXPECT_EQ(s.service().busy(), 2U);
    EXPECT_FALSE(x.receipt(1));
    through(s, 18);
    EXPECT_EQ(x.ownership().accounts().at(1).reserved_assets, 3U);
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 0U);
    EXPECT_EQ(s.statistics().acknowledgements, 1U);
    through(s, 23);
    EXPECT_EQ(x.receipt(1)->current_status, OrderStatus::PartiallyFilled);
    EXPECT_EQ(x.receipt(2)->current_status, OrderStatus::Filled);
    EXPECT_EQ(x.ownership().accounts().at(1).reserved_assets, 1U);
    EXPECT_TRUE(x.verify_invariants());
    through(s, 28);
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 3U);
    EXPECT_EQ(s.local(13).quote->ask, 50);
    EXPECT_FALSE(s.local(13).quote->last);
    through(s, 33);
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 1U);
    EXPECT_EQ(s.local(1).quote->last, 50);
    EXPECT_EQ(s.local(1).quote, s.local(13).quote);
    EXPECT_FALSE(s.local(2).quote->last);
    EXPECT_EQ(s.statistics().trades, 1U);
}

TEST(Chronos, FillReportsKeepTheIncomingOrderAndTransmissionPrivateToTheSender) {
    auto c = manual();
    c.commands = {{Instant(1), 1, 41, false, Side::Sell, 50, 3},
                  {Instant(2), 13, 42, false, Side::Buy, 50, 2}};
    Simulation s(c);
    through(s, 1);
    EventId sent{};
    Snapshot<Notification> maker, taker;
    for (const auto& t : through(s, 2)) {
        const auto& event = t.event;
        if (event.key.phase == Phase::Send) sent = event.key.id;
        if (event.key.phase != Phase::Report) continue;
        auto& report = event.entity == 1 ? maker : taker;
        ASSERT_FALSE(report);
        report = std::get<Snapshot<Notification>>(event.data);
        ASSERT_TRUE(report && report->balance);
        EXPECT_EQ(report->balance->owner, event.entity);
        ASSERT_EQ(report->changes.size(), 1U);
        EXPECT_EQ(report->changes.front().filled, 2U);
    }
    ASSERT_TRUE(maker && taker);
    ASSERT_NE(sent, EventId{});
    EXPECT_EQ(maker->changes.front().order, 41U);
    EXPECT_EQ(maker->order, 0U);
    EXPECT_EQ(maker->transmission, EventId{});
    EXPECT_EQ(taker->changes.front().order, 42U);
    EXPECT_EQ(taker->order, 42U);
    EXPECT_EQ(taker->transmission, sent);
}

std::string timeline(const std::vector<Trace>& events) {
    std::string output;
    for (const auto& row : events) {
        const auto& e = row.event;
        output += "\n" + std::to_string(e.key.time.count()) + "ns round " + std::to_string(e.key.round) +
            " phase " + std::to_string(static_cast<int>(e.key.phase)) + " event " + std::to_string(e.key.id.value) +
            " parent " + std::to_string(e.parent.value) + " actor " + std::to_string(e.entity) + " " + row.outcome;
        if (const auto* m = std::get_if<Instruction>(&e.data))
            output += " order " + std::to_string(m->command.order);
    }
    return output;
}

TEST(Chronos, CancelCanOvertakeSubmitButCannotReserveOrTombstone) {
    auto c = manual();
    fixed(c.defaults, Path::Order, 8);
    c.commands = {{Instant(2), 1, 15, false, Side::Sell, 50, 5}, {Instant(3), 1, 15, true},
                  {Instant(4), 1, 99, true}, {Instant(11), 13, 15, true}};
    Simulation s(c);
    SCOPED_TRACE(timeline(through(s, 11)));
    EXPECT_EQ(s.statistics().rejected, 3U);
    EXPECT_TRUE(s.exchange().can_cancel(1, 15));
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 5U);
    EXPECT_TRUE(s.exchange().verify_invariants());
}

TEST(Chronos, CancelReleasesOnlyUnfilledRemainderOnce) {
    for (Quantity take : {2U, 5U}) {
        auto c = manual();
        c.commands = {{Instant(2), 1, 10, false, Side::Sell, 50, 5},
                      {Instant(3), 13, 11, false, Side::Buy, 55, take},
                      {Instant(4), 1, 10, true}, {Instant(5), 1, 10, true}};
        fixed(c.defaults, Path::Report, 10);
        Simulation s(c);
        const auto opening = *s.local(1).wallet;
        SCOPED_TRACE(timeline(through(s, 5)));
        ASSERT_EQ(s.statistics().acknowledgements, 4U);
        EXPECT_EQ(s.statistics().reports, 0U);
        EXPECT_EQ(s.statistics().cancelled, take < 5 ? 1U : 0U);
        auto* receipt = s.exchange().receipt(10);
        ASSERT_TRUE(receipt);
        EXPECT_EQ(receipt->cumulative_filled, take);
        EXPECT_EQ(receipt->current_status, take < 5 ? OrderStatus::Cancelled : OrderStatus::Filled);
        const auto updates = through(s, 15);
        SCOPED_TRACE(timeline(updates));
        EXPECT_EQ(s.local(1).wallet->cash, opening.cash + static_cast<std::int64_t>(take)*50);
        EXPECT_EQ(s.local(1).wallet->assets, opening.assets - take);
        EXPECT_EQ(s.local(1).wallet->reserved_assets, 0U);
        EXPECT_EQ(s.local(13).wallet->reserved_cash, 0);
        EXPECT_TRUE(s.exchange().verify_invariants());
    }
}

TEST(Chronos, SimultaneousCancelAndFillFollowLotteryAcrossInsertionOrders) {
    unsigned fills{};
    for (unsigned seed=0; seed<64; ++seed) {
        auto c = manual();
        c.tie_seed = seed;
        c.commands = {{Instant(1), 1, 10, false, Side::Sell, 50, 1},
                      {Instant(2), 13, 11, false, Side::Buy, 50, 1}, {Instant(2), 1, 10, true}};
        const auto buy_first = arrival_rank(seed, Instant(2), 13, 1) < arrival_rank(seed, Instant(2), 1, 2);
        fills += buy_first;
        for (int order=0; order<2; ++order) {
            std::swap(c.commands[1], c.commands[2]);
            Simulation s(c);
            SCOPED_TRACE(timeline(through(s, 2)));
            ASSERT_EQ(s.statistics().trades, buy_first ? 1U : 0U);
            ASSERT_EQ(s.statistics().cancelled, buy_first ? 0U : 1U);
            ASSERT_TRUE(s.exchange().verify_invariants());
        }
    }
    EXPECT_GT(fills, 0U);
    EXPECT_LT(fills, 64U);
}
TEST(Chronos, SaturatedServiceRejectsAtArrivalAndSendsPrivateResponse) {
    auto c = manual();
    c.service_limit = 1;
    fixed(c.defaults, Path::Service, 10);
    c.commands = {{Instant(2), 1, 10, false, Side::Sell, 50, 2},
                  {Instant(12), 13, 11, false, Side::Buy, 50, 1}};
    Simulation s(c);
    const auto events = through(s, 13);
    SCOPED_TRACE(timeline(events));
    ASSERT_EQ(s.statistics().overloaded, 1U);
    EXPECT_EQ(s.statistics().acknowledgements, 2U);
    EXPECT_EQ(s.local(13).wallet->reserved_cash, 0);
    EXPECT_FALSE(s.exchange().receipt(11));
    EXPECT_EQ(s.statistics().trades, 0U);
}

TEST(Chronos, FullCalendarRollsBackTentativeFinancialAdmission) {
    auto c = manual();
    c.capacity = 3;
    c.commands = {{Instant(2), 1, 10, false, Side::Sell, 50, 2}};
    Simulation s(c);
    while (s.calendar().peek()->key.phase != Phase::Settle) s.step();
    auto head = s.calendar().peek()->key;
    for (int i=0; i<2; ++i) {
        EXPECT_THROW(s.step(), std::length_error);
        EXPECT_EQ(head, s.calendar().peek()->key);
        EXPECT_EQ(s.calendar().size(), 2U);
        EXPECT_EQ(s.service().busy(), 1U);
        EXPECT_EQ(s.statistics().accepted, 0U);
        EXPECT_FALSE(s.exchange().receipt(10));
        EXPECT_EQ(s.exchange().ownership().accounts().at(1).reserved_assets, 0U);
        EXPECT_TRUE(s.exchange().verify_invariants());
    }
}

TEST(Chronos, StalePrivateCashAndInventoryCannotBypassAdmission) {
    auto c = manual();
    fixed(c.defaults, Path::Report, 30);
    c.commands = {{Instant(2), 1, 10, false, Side::Sell, 1000, 80},
                  {Instant(3), 1, 11, false, Side::Sell, 1000, 80},
                  {Instant(4), 13, 12, false, Side::Buy, 500, 80},
                  {Instant(5), 13, 13, false, Side::Buy, 500, 80}};
    Simulation s(c);
    SCOPED_TRACE(timeline(through(s, 6)));
    EXPECT_EQ(s.statistics().rejected, 2U);
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 0U);
    EXPECT_EQ(s.local(13).wallet->reserved_cash, 0);
    through(s, 36);
    EXPECT_EQ(s.local(1).wallet->reserved_assets, 80U);
    EXPECT_EQ(s.local(13).wallet->reserved_cash, 40000);
    EXPECT_TRUE(s.exchange().verify_invariants());
}

TEST(Chronos, OverflowDuringSendLeavesSealedCommandPending) {
    auto c = manual();
    fixed(c.defaults, Path::Order, INT64_MAX);
    c.commands = {{Instant(2), 1, 10, false, Side::Sell, 1000, 80}};
    Simulation s(c);
    EXPECT_THROW(s.step(), std::overflow_error);
    EXPECT_EQ(s.calendar().revision().value, 0U);
    EXPECT_EQ(s.calendar().now(), Instant(1));
    EXPECT_EQ(s.statistics().sent, 0U);
}
TEST(Chronos, CorporateTruthPrecedesPublicationAndStaggeredDelivery) {
    auto c = manual();
    fixed(c.profiles[13], Path::Public, 40);
    Simulation s(c);
    constexpr auto close = 30000000001LL;
    constexpr auto release = close + 2000000000LL;
    through(s, close);
    ASSERT_EQ(s.exchange().operations().periods, 1U);
    EXPECT_FALSE(s.local(1).earnings);
    through(s, release);
    ASSERT_TRUE(s.local(1).earnings);
    EXPECT_FALSE(s.local(13).earnings);
    EXPECT_EQ(s.local(1).earnings->closed, Instant(close));
    EXPECT_EQ(s.local(1).earnings->published, Instant(release));
    EXPECT_EQ(s.local(1).earnings->statement, s.exchange().operations().reports.back().at(0));
    through(s, release+40);
    EXPECT_EQ(s.local(1).earnings, s.local(13).earnings);
    EXPECT_EQ(s.local(13).news_received, Instant(release+40));
    through(s, 182000000041LL);
    EXPECT_EQ(s.local(1).earnings->profits.size(), 5U);
    EXPECT_EQ(s.local(1).earnings->statement.period, 6U);
    EXPECT_TRUE(s.exchange().verify_invariants());
}

TEST(Chronos, ComputationFreezesQuotesAndBusyWakesDoNotOverlap) {
    auto c = manual();
    c.autonomous = true;
    c.cadence_unit = Delay(10);
    fixed(c.profiles[1], Path::Observe, 2);
    fixed(c.profiles[1], Path::Compute, 85);
    fixed(c.profiles[1], Path::Report, 55);
    c.commands = {{Instant(64), 13, 12, false, Side::Sell, 85, 1}};
    Simulation s(c);
    through(s, 62);
    EXPECT_TRUE(s.busy(1));
    through(s, 147);
    ASSERT_TRUE(s.local(1).quote->ask);
    const auto trace = s.step();
    EXPECT_EQ(trace.event.key.phase, Phase::Decide);
    EXPECT_EQ(trace.event.entity, 1U);
    auto frame = std::get<Snapshot<Observation>>(trace.event.data);
    EXPECT_EQ(frame->started, Instant(63));
    EXPECT_FALSE(frame->view.quote->ask);
    EXPECT_EQ(frame->slot, 1U);
    through(s, 180);
    EXPECT_TRUE(s.busy(1));
    EXPECT_GT(s.statistics().skipped, 0U);
    through(s, 205);
    EXPECT_FALSE(s.busy(1));
}

TEST(Chronos, AutonomousEconomyTradesAndReconcilesAfterManyIndependentCadences) {
    Config c;
    for (auto& d : c.defaults.paths) d = {Delay(1), Delay(50000000)};
    Simulation s(c);
    through(s, 240000000001LL);
    EXPECT_EQ(s.exchange().operations().periods, 8U);
    EXPECT_GT(s.statistics().decisions, 1000U);
    EXPECT_GT(s.statistics().trades, 0U);
    EXPECT_GT(s.statistics().cancelled, 0U);
    EXPECT_TRUE(s.exchange().verify_invariants());
}
TEST(Chronos, PriceTimePriorityStartsAtAdmissionAcrossDifferentRoutes) {
    auto c = manual();
    c.population = 48;
    fixed(c.profiles[1], Path::Order, 9);
    c.commands = {{Instant(1), 1, 1, false, Side::Sell, 50, 1},
                  {Instant(2), 13, 2, false, Side::Sell, 50, 1},
                  {Instant(11), 25, 3, false, Side::Sell, 49, 1},
                  {Instant(12), 37, 4, false, Side::Buy, 52, 2}};
    Simulation s(c);
    SCOPED_TRACE(timeline(through(s, 12)));
    const auto trades = s.exchange().recent_trades(9001);
    ASSERT_EQ(trades.size(), 2U);
    EXPECT_EQ(trades[0].trade.resting_order_id, 3U);
    EXPECT_EQ(trades[1].trade.resting_order_id, 2U);
    EXPECT_EQ(trades[0].trade.timestamp_ns, 12U);
    EXPECT_TRUE(s.exchange().can_cancel(1, 1));
    EXPECT_TRUE(s.exchange().verify_invariants());
}

TEST(Chronos, OlderReportCannotReinstateCancelledReservations) {
    auto c = manual();
    c.commands = {{Instant(1), 1, 10, false, Side::Sell, 50, 5},
                  {Instant(2), 13, 11, false, Side::Buy, 50, 2},
                  {Instant(3), 1, 10, true}};
    c.profiles[1].paths[static_cast<std::size_t>(Path::Report)].empirical = {Delay(0), Delay(50)};
    for (unsigned seed=0; seed<64; ++seed) {
        c.latency_seed = seed;
        Simulation s(c);
        const auto events = through(s, 53);
        std::vector<Update> updates;
        for (const auto& t : events) {
            if (t.event.entity != 1 || t.event.key.phase != Phase::Report) continue;
            const auto& report = *std::get<Snapshot<Notification>>(t.event.data);
            updates.push_back(report.changes.at(0));
        }
        if (updates.back().status != OrderStatus::PartiallyFilled) continue;
        SCOPED_TRACE(timeline(events));
        EXPECT_GT(s.local(1).stale, 0U);
        EXPECT_EQ(s.local(1).wallet->reserved_assets, 0U);
        EXPECT_EQ(s.local(1).wallet->as_of, Instant(3));
        EXPECT_EQ(s.local(1).wallet->cash, s.exchange().ownership().accounts().at(1).cash);
        return;
    }
    FAIL() << "did not exercise delayed partial fill";
}
TEST(Chronos, DecisionOutcomesDoNotInflateRejectionCounts) {
    Config c;
    c.population = 12;
    c.windows = {{Effect::Withdraw,0,1000,0,Delay(0)}, {Effect::Halt,0,1000,0,Delay(0)}};
    c.service_limit = 1;
    fixed(c.defaults, Path::Service, 20);
    c.commands = {{Instant(1), 1, 10, false, Side::Sell, 50, 1},
                  {Instant(2), 1, 11, false, Side::Sell, 50, 1}};
    Simulation s(c);
    Measurements metrics;
    bool withdrew = false;
    for (const auto& t : through(s, 12'000'000'001LL)) {
        if (t.outcome == "WITHDRAW") withdrew = true;
        metrics.observe(t);
    }
    ASSERT_TRUE(withdrew);
    EXPECT_EQ(s.statistics().sent, 2U);
    EXPECT_EQ(metrics.rejections.size(), 2U);
    EXPECT_EQ(metrics.rejections.at("SERVICE_FULL"), 1U);
    EXPECT_EQ(metrics.rejections.at("TRADING_HALT"), 1U);
}

TEST(Chronos, ObservedServiceAndWaitingAreSeparateFromTransmission) {
    auto c = manual();
    fixed(c.defaults, Path::Order, 7);
    fixed(c.defaults, Path::Service, 20);
    c.commands = {{Instant(1), 1, 10, false, Side::Sell, 50, 1},
                  {Instant(2), 13, 11, false, Side::Buy, 50, 1}};
    Simulation s(c);
    Measurements metrics;
    for (const auto& t : through(s, 100)) metrics.observe(t);
    EXPECT_EQ(metrics.waiting.total, 19U);
    EXPECT_EQ(metrics.paths.at(static_cast<std::size_t>(Path::Service)).total, 40U);
    EXPECT_EQ(metrics.sent_to_completion.minimum, Delay(27));
    EXPECT_EQ(metrics.sent_to_completion.maximum, Delay(46));
    Durations large;
    for (int i=0; i<3; ++i) large.record(Delay(INT64_MAX));
    EXPECT_FALSE(large.total);
    EXPECT_EQ(large.count, 3U);
}
} // namespace basalt::chronos
