#include "basalt/chronos/protocol.hpp"
#include <gtest/gtest.h>

namespace basalt::chronos::protocol {

TEST(ChronosProtocol, RequireExactUnitsAndRejectAmbiguousOrExpensiveInput) {
    for (auto raw : {R"({"version":1,"version":1})", R"({"version":2})",
        R"({"version":1,"latency":0})", R"({"version":1,"autonomous":1})",
        R"({"version":1,"defaults":{"market":0}})", R"({"version":1,"defaults":{"ack":[]}})",
        R"({"version":1,"defaults":{"report":{"min":"5","max":"1"}}})",
        R"({"version":1,"commands":[{"actor":1,"order":1,"action":"cancel","send_ns":1}]})",
        R"({"version":1,"profiles":[{"actor":1,"paths":{}},{"actor":1,"paths":{}}]})"}) {
        SCOPED_TRACE(raw);
        EXPECT_ANY_THROW((void)configuration(decode(raw)));
    }
    EXPECT_THROW((void)decode(std::string(50, '[')), std::invalid_argument);
    EXPECT_THROW((void)decode(std::string(input_limit+1, ' ')), std::invalid_argument);
    EXPECT_THROW((void)decode(std::string("{}\0", 3)), std::invalid_argument);
}

TEST(ChronosProtocol, OverrideOnePathWithoutResettingTheRest) {
    const auto c = configuration(decode(R"({"version":1,"defaults":{"market":"13","ack":"6"},
        "profiles":[{"actor":2,"paths":{"ack":["7","8"]}}]})"));
    EXPECT_EQ(c.profiles.at(2).sample(Path::Market, 1, 2, 3), Delay(13));
    EXPECT_GE(c.profiles.at(2).sample(Path::Ack, 1, 2, 3), Delay(7));
    EXPECT_EQ(c.defaults.sample(Path::Ack, 1, 2, 3), Delay(6));
}

TEST(ChronosProtocol, EveryCutInTwoOrderTimelineReproducesTheSameSuffix) {
    auto request = decode(R"({"schema":1,"until_ns":"150","trace_limit":200,
        "config":{"version":1,"population":24,"autonomous":false,
            "defaults":{"market":["0","8","12"],"service":"9","report":{"min":"0","max":"30"}},
            "commands":[{"actor":1,"order":11,"action":"sell","send_ns":"2","price":45,"quantity":3},
                        {"actor":13,"order":12,"action":"buy","send_ns":"3","price":46,"quantity":2}]}})");
    const auto whole = run(request);
    ASSERT_EQ(whole.at("summary").at("trades"), 1);
    const auto& events = whole.at("trace");
    for (std::size_t i=0; i<=events.size(); ++i) {
        SCOPED_TRACE(i);
        request["max_events"] = i;
        const auto first = run(request);
        auto resumed = run(decode(Json{{"schema",1},{"until_ns","150"},{"trace_limit",200},
                                        {"resume",first.at("checkpoint")}}.dump()));
        EXPECT_EQ(whole.at("checkpoint"), resumed.at("checkpoint"));
        EXPECT_EQ(whole.at("summary"), resumed.at("summary"));
        EXPECT_EQ(whole.at("observed"), resumed.at("observed"));
        ASSERT_EQ(events.size()-i, resumed.at("trace").size());
        for (std::size_t j=i; j<events.size(); ++j)
            ASSERT_EQ(events[j], resumed.at("trace")[j-i]);
    }
}

TEST(ChronosProtocol, AutonomousReplayIgnoresTraceSettingsAndRejectsTampering) {
    auto request = decode(R"({"schema":1,"until_ns":"65000000001","config":{"version":1,
        "population":24,"defaults":{"order":"5","ack":"17","compute":["1","2"]}}})");
    const auto whole = run(request);
    request["trace_limit"] = 5U;
    request["max_events"] = 173U;
    auto first = run(request);
    EXPECT_EQ(first.at("status"), "event_limit");
    request.erase("config");
    request.erase("max_events");
    request["resume"] = first.at("checkpoint");
    const auto resumed = run(request);
    EXPECT_EQ(whole.at("checkpoint"), resumed.at("checkpoint"));
    request["resume"]["config"]["population"] = 36U;
    EXPECT_THROW((void)run(request), std::invalid_argument);
}

TEST(ChronosProtocol, HostBudgetsIncludeReplayAndCannotChangeACompletedWorld) {
    auto spec = decode(R"({"schema":1,"config":{"version":1,"population":24},"until_ns":"90000000001"})");
    const auto direct = run(spec);
    const auto cut = run(spec, {100, {}});
    EXPECT_EQ(cut.at("status"), "event_limit");
    EXPECT_EQ(cut.at("checkpoint").at("events"), 100);
    spec.erase("config");
    spec["resume"] = cut.at("checkpoint");
    EXPECT_THROW((void)run(spec, {99, {}}), std::invalid_argument);
    EXPECT_THROW((void)run(spec, {100000, [] { throw std::runtime_error("stopped"); }}), std::runtime_error);
    EXPECT_EQ(run(spec, {100000, [] {}}), direct);
}

TEST(ChronosProtocol, InspectionAndTraceWindowsLeaveWorkerIdentityIntact) {
    const auto spec = decode(R"({"schema":1,"config":{"version":1,"population":24},"trace_limit":10,"until_ns":"20000000000"})");
    const auto direct = run(spec);
    const auto window = run(spec, {100000, {}, [](const Simulation& s) {
        return Json(s.calendar().revision().value);
    }, 5});
    EXPECT_EQ(window.at("checkpoint"), direct.at("checkpoint"));
    EXPECT_EQ(window.at("inspection"), direct.at("checkpoint").at("events"));
    EXPECT_EQ(window.at("trace").at(0), direct.at("trace").at(5));
    EXPECT_FALSE(direct.contains("inspection"));
}

TEST(ChronosProtocol, RejectsMalformedResumeCheckpointBeforeReplaying) {
    auto spec = decode(R"({"schema":1,"config":{"version":1,"population":24},"until_ns":"20000000000"})");
    const auto cut = run(spec, {5, {}});
    auto base = cut.at("checkpoint");
    for (int i = 0; i < 4; ++i) {
        auto bad = base;
        if (i == 0) bad["extra"] = 1U;
        else if (i == 1) bad["schema"] = 2U;
        else if (i == 2) bad["sha256"] = 123U;
        else bad.erase("history_sha256");
        Json req = decode(Json{{"schema", 1U}, {"until_ns", "20000000000"}, {"resume", bad}}.dump());
        EXPECT_THROW((void)run(req, {0, [] { FAIL() << "should not start replay"; }}), std::invalid_argument);
    }
}

TEST(ChronosProtocol, DividendCloseWithWorkingOrdersMatchesAcrossGroupedBalanceLookup) {
    auto spec = decode(R"({"schema":1,"until_ns":"35000000001","config":{
        "version":1,"population":24,"autonomous":true,
        "defaults":{"order":"5","service":"5","report":"10","market":"10","public":"10"}}})");
    const auto res = run(spec);
    EXPECT_GE(res.at("summary").at("periods").get<std::uint64_t>(), 1U);
    EXPECT_GT(res.at("summary").at("reports").get<std::uint64_t>(), 0U);
}

TEST(ChronosProtocol, PauseDoesNotTriggerOnReplayedEventsOrDependOnTraceSize) {
    auto spec = decode(R"({"schema":1,"until_ns":"90","config":{"version":1,"population":24,
        "autonomous":false,"commands":[{"actor":1,"order":1,"action":"sell","send_ns":"2","price":45,"quantity":3},
        {"actor":13,"order":2,"action":"buy","send_ns":"3","price":46,"quantity":2}]}})");
    RunLimits host;
    host.pause = [](const Simulation&, const Json& row) { return row.at("trades") != 0; };
    const auto paused = run(spec, host);
    ASSERT_TRUE(paused.at("paused"));
    EXPECT_TRUE(paused.at("trace").empty());
    const auto resumed = run(Json{{"schema",1U},{"until_ns","90"},{"resume",paused.at("checkpoint")}}, host);
    EXPECT_FALSE(resumed.contains("paused"));
    EXPECT_EQ(resumed.at("checkpoint"), run(spec).at("checkpoint"));
}

TEST(ChronosProtocol, HaltForkPreservesPastAndAllowsCancellation) {
    auto spec = decode(R"({"schema":1,"until_ns":"100","trace_limit":200,"config":{
        "version":1,"population":24,"autonomous":false,"commands":[
        {"actor":1,"action":"sell","price":45,"quantity":1,"order":1,"send_ns":"2"},
        {"actor":13,"action":"buy","price":45,"quantity":1,"order":2,"send_ns":"40"},
        {"actor":1,"action":"cancel","order":1,"send_ns":"70"}]}})");
    const auto normal = run(spec);
    EXPECT_EQ(normal.at("summary").at("trades"),1);
    spec["until_ns"]="20";
    const auto prefix = run(spec).at("checkpoint");
    auto shock = decode(R"({"effect":"halt","actor":0,"after":1,"length":100,"extra_ns":"0"})");
    shock["after"] = prefix.at("events");
    spec["config"]["windows"] = Json::array({shock});
    const auto fork = run(spec).at("checkpoint");
    for (auto name : {"history_sha256","exchange_sha256","local_sha256","queue_sha256"})
        EXPECT_EQ(prefix.at(name),fork.at(name));
    spec["until_ns"]="100";
    const auto changed = run(spec);
    EXPECT_EQ(changed.at("summary").at("trades"),0);
    EXPECT_EQ(changed.at("summary").at("cancelled"),1);
    EXPECT_EQ(changed.at("summary").at("rejected"),1);
    EXPECT_EQ(run(Json{{"schema",1U},{"until_ns","100"},{"resume",fork}}).at("checkpoint"),changed.at("checkpoint"));
}

TEST(ChronosProtocol, SupplyInterventionClosesOnlyTargetPeriodAndCompany) {
    const auto config = decode(R"({"version":1,"population":24,"autonomous":false,"scenario":"steady",
      "production":{"firm":1,"start":2,"periods":1,"capacity_bps":0,"demand_bps":10000,"overhead_bps":10000}})");
    Simulation world(configuration(config));
    while (world.exchange().operations().periods < 3) world.step();
    const auto& reports = world.exchange().operations().reports;
    EXPECT_GT(reports[0][0].capacity,0);
    EXPECT_EQ(reports[1][0].capacity,0);
    EXPECT_GT(reports[1][1].capacity,0);
    EXPECT_GT(reports[2][0].capacity,0);
    EXPECT_TRUE(world.exchange().verify_invariants());
    const auto spec = Json{{"schema",1U},{"config",config},{"until_ns","90000000001"}};
    const auto cp = run(spec).at("checkpoint");
    EXPECT_EQ(run(Json{{"schema",1U},{"until_ns","90000000001"},{"resume",cp}}).at("checkpoint"), cp);
}

TEST(ChronosProtocol, ShockWindowsRespectBoundsActorAndRevision) {
    const Window window{Effect::Reports,37,2,9,Delay(5)};
    EXPECT_FALSE(window.applies(Effect::Reports,Revision{36},9));
    EXPECT_TRUE(window.applies(Effect::Reports,Revision{37},9));
    EXPECT_FALSE(window.applies(Effect::Reports,Revision{38},8));
    EXPECT_FALSE(window.applies(Effect::Reports,Revision{39},9));
    EXPECT_THROW((void)extend_delay(Delay(INT64_MAX),Delay(1)),std::overflow_error);
    const auto bad = decode(R"({"version":1,"windows":[{"effect":"reports","actor":0,"after":0,"length":10,"extra_ns":"0"}]})");
    EXPECT_ANY_THROW((void)configuration(bad));
}

TEST(ChronosProtocol, PolicySpreadGateUsesFrozenQuotesAndRetainsWakeSchedule) {
    auto config = decode(R"({"version":1,"population":24,"rules":[{"actor":1,"strategy":2,"risk_bps":3000,
        "horizon":3,"sensitivity":2,"reports":true,"max_spread":3}]})");
    Simulation s(configuration(config));
    const auto& actor = s.exchange().ownership().genesis().participants.front();
    EXPECT_EQ(actor.mandate.risk_bps,3000);
    EXPECT_EQ(actor.interval_steps,6);
    EXPECT_EQ(actor.mandate.horizon,3);
    config["rules"].push_back(config.at("rules").front());
    EXPECT_ANY_THROW((void)configuration(config));
    config["rules"].erase(1);
    config["rules"][0]["strategy"] = 8U;
    EXPECT_ANY_THROW((void)configuration(config));
    Config solo;
    solo.population = 12;
    solo.rules.emplace(1,StrategyRule{economy::ParticipantStrategy::MarketMaker,3000,3,2,true,3});
    Simulation first(solo);
    bool filtered = false;
    for (int i=0;i<300 && !filtered;++i) {
        const auto event = first.step();
        filtered = event.event.entity == 1 && event.outcome == "SPREAD_FILTER";
    }
    EXPECT_TRUE(filtered);
}

} // namespace basalt::chronos::protocol
