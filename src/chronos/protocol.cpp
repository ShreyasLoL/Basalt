#include "basalt/chronos/protocol.hpp"
#include <set>

namespace basalt::chronos::protocol {

Json decode(std::string_view bytes) {
    if (bytes.size() > input_limit || bytes.find('\0') != bytes.npos)
        throw std::invalid_argument("invalid request size or NUL byte");
    std::array<std::set<std::string>, 25> keys;
    const auto callback = [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 24) throw std::invalid_argument("request nesting limit");
        if (event == Json::parse_event_t::object_start) keys.at(depth).clear();
        if (event == Json::parse_event_t::key && !keys.at(depth-1).insert(value.get<std::string>()).second)
            throw std::invalid_argument("duplicate key");
        return true;
    };
    return Json::parse(bytes, callback);
}

void fields(const Json& object, std::initializer_list<std::string_view> allowed) {
    if (!object.is_object()) throw std::invalid_argument("expected object");
    for (auto it=object.begin(); it!=object.end(); ++it)
        if (std::find(allowed.begin(), allowed.end(), it.key()) == allowed.end())
            throw std::invalid_argument("unknown field " + it.key().substr(0, 60));
}

std::uint64_t number(const Json& value, std::uint64_t maximum) {
    if (!value.is_number_unsigned() || value.get<std::uint64_t>() > maximum)
        throw std::invalid_argument("expected bounded unsigned integer");
    return value.get<std::uint64_t>();
}

namespace {
Delay ns(const Json& x) { return parse_ns<VirtualInterval>(x.get<std::string>()); }

Profile profile(const Json& object, Profile base = {}) {
    if (!object.is_object()) throw std::invalid_argument("expected latency profile");
    for (const auto& [key, value] : object.items()) {
        const auto it = std::find(path_names.begin(), path_names.end(), key);
        if (it == path_names.end()) throw std::invalid_argument("unknown latency path");
        auto& path = base.paths.at(static_cast<std::size_t>(it-path_names.begin()));
        path = {};
        if (value.is_string()) path.minimum = path.maximum = ns(value);
        else if (value.is_array()) {
            if (value.empty() || value.size()>256) throw std::invalid_argument("invalid empirical table");
            for (const auto& x : value) path.empirical.push_back(ns(x));
        } else {
            fields(value, {"min","max"});
            path.minimum = ns(value.at("min"));
            path.maximum = ns(value.at("max"));
        }
    }
    base.validate();
    return base;
}

Command instruction(const Json& j) {
    Command c;
    c.send = parse_ns<VirtualClock>(j.at("send_ns").get<std::string>());
    c.actor = number(j.at("actor"));
    c.order = number(j.at("order"), 9007199254740991ULL);
    const auto action = j.at("action").get<std::string>();
    if (action == "cancel") {
        fields(j, {"send_ns","actor","order","action"});
        c.cancel = true;
    } else {
        fields(j, {"send_ns","actor","order","action","price","quantity"});
        if (action != "buy" && action != "sell") throw std::invalid_argument("invalid command");
        c.side = action == "buy" ? Side::Buy : Side::Sell;
        c.price = static_cast<Price>(number(j.at("price"), MAX_ORDER_PRICE));
        c.quantity = number(j.at("quantity"), MAX_ORDER_QUANTITY);
    }
    return c;
}
} // namespace

Config configuration(const Json& j) {
    fields(j, {"version","scenario","population","economy_seed","latency_seed","tie_seed",
        "strategy_seed","autonomous","cadence_ns","capacity","cascade","service_limit",
        "defaults","profiles","commands","production","windows","rules"});
    Config c;
    if (number(j.at("version")) != 1) throw std::invalid_argument("unknown temporal version");
    if (j.contains("scenario")) c.scenario = j.at("scenario").get<std::string>();
    if (j.contains("population")) c.population = static_cast<std::uint32_t>(number(j.at("population"), 9987));
    if (j.contains("economy_seed")) c.economy_seed = number(j.at("economy_seed"));
    if (j.contains("strategy_seed")) c.strategy_seed = number(j.at("strategy_seed"));
    if (j.contains("latency_seed")) c.latency_seed = number(j.at("latency_seed"));
    if (j.contains("tie_seed")) c.tie_seed = number(j.at("tie_seed"));
    if (j.contains("autonomous")) c.autonomous = j.at("autonomous").get<bool>();
    if (j.contains("cadence_ns")) c.cadence_unit = ns(j.at("cadence_ns"));
    if (j.contains("capacity")) c.capacity = number(j.at("capacity"), 1000000);
    if (j.contains("cascade")) c.cascade = number(j.at("cascade"), 1000000);
    if (j.contains("service_limit")) c.service_limit = number(j.at("service_limit"), 100000);
    if (j.contains("defaults")) c.defaults = profile(j.at("defaults"));
    if (j.contains("rules")) {
        const auto& rules = j.at("rules");
        if (!rules.is_array() || rules.size() > c.population) throw std::invalid_argument("invalid policy list");
        for (const auto& row : rules) {
            fields(row,{"actor","strategy","risk_bps","horizon","sensitivity","reports","max_spread"});
            const auto id = number(row.at("actor"),c.population);
            StrategyRule rule{
                static_cast<economy::ParticipantStrategy>(number(row.at("strategy"),7)),
                static_cast<std::uint32_t>(number(row.at("risk_bps"),10000)),
                static_cast<std::uint32_t>(number(row.at("horizon"),5)),
                static_cast<std::uint32_t>(number(row.at("sensitivity"),10)),
                row.at("reports").get<bool>(), number(row.at("max_spread"),MAX_ORDER_PRICE)};
            if (!id || !rule.horizon || !c.rules.emplace(id,rule).second)
                throw std::invalid_argument("invalid or duplicate strategy actor");
        }
    }
    if (j.contains("windows")) {
        const auto& rows = j.at("windows");
        if (!rows.is_array() || rows.size()>16) throw std::invalid_argument("invalid event windows");
        for (const auto& x : rows) {
            fields(x, {"effect","actor","after","length","extra_ns"});
            const auto key = x.at("effect").get<std::string>();
            static const std::map<std::string,Effect> names{
                {"halt",Effect::Halt},{"withdraw",Effect::Withdraw},{"liquidate",Effect::Liquidate},
                {"service",Effect::Service},{"quotes",Effect::Quotes},{"reports",Effect::Reports},
                {"buy_freeze",Effect::BuyFreeze}};
            Window w{names.at(key),number(x.at("after"),1999999),number(x.at("length"),2000000),
                number(x.at("actor"),c.population),ns(x.at("extra_ns"))};
            const bool lag = w.effect==Effect::Service || w.effect==Effect::Quotes || w.effect==Effect::Reports;
            if (!w.length || (w.extra.count()>0) != lag) throw std::invalid_argument("invalid event window duration");
            c.windows.push_back(w);
        }
    }
    if (j.contains("production")) {
        const auto& x = j.at("production");
        fields(x, {"firm","start","periods","capacity_bps","demand_bps","overhead_bps"});
        auto& shock = c.production.emplace();
        shock.firm = number(x.at("firm"), 12);
        shock.start = static_cast<std::uint32_t>(number(x.at("start"), 10000));
        shock.periods = static_cast<std::uint32_t>(number(x.at("periods"), 10000));
        shock.capacity_bps = static_cast<std::uint32_t>(number(x.at("capacity_bps"), 20000));
        shock.demand_bps = static_cast<std::uint32_t>(number(x.at("demand_bps"), 20000));
        shock.overhead_bps = static_cast<std::uint32_t>(number(x.at("overhead_bps"), 40000));
        if (!shock.start || !shock.periods) throw std::invalid_argument("empty production window");
    }
    if (j.contains("profiles")) {
        const auto& rows = j.at("profiles");
        if (!rows.is_array() || rows.size()>c.population) throw std::invalid_argument("invalid profiles");
        for (const auto& row : rows) {
            fields(row, {"actor","paths"});
            if (!c.profiles.emplace(number(row.at("actor")), profile(row.at("paths"), c.defaults)).second)
                throw std::invalid_argument("duplicate profile");
        }
    }
    if (j.contains("commands")) {
        const auto& rows = j.at("commands");
        if (!rows.is_array() || rows.size()>10000) throw std::invalid_argument("invalid commands");
        for (const auto& row : rows) c.commands.push_back(instruction(row));
    }
    return c;
}

} // namespace basalt::chronos::protocol
