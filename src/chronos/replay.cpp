#include "basalt/chronos/protocol.hpp"
#include "basalt/chronos/metrics.hpp"
#include "basalt/economy/checkpoint.hpp"
#include "basalt/persistence/history.hpp"

namespace basalt::chronos::protocol {
namespace {
using persistence::HistoryStore;
constexpr std::uint64_t event_limit = 2000000;

// Chunk boundaries depend only on the records. Inspecting a checkpoint
// between chunks does not reset the stream or change the next digest.
class Digest {
    std::string block_;
public:
    void append(const Json& record) {
        block_ += record.dump();
        block_ += '\n';
        if (block_.size() >= 65536) block_ = HistoryStore::sha256(block_);
    }
    std::string value() const { return HistoryStore::sha256(block_); }
};

Json checkpoint(const Simulation& s, const Json& config, const Digest& history) {
    if (!s.exchange().verify_invariants()) throw std::logic_error("exchange invariant failure");
    const auto bytes = economy::serialize_exchange_state_json(s.exchange().capture_state());
    if (!bytes) throw std::runtime_error("exchange image validation failed");
    Digest queue, locals;
    for (const auto& e : s.calendar().pending()) queue.append(event_record(e));
    for (ActorId id=1; id<=s.config().population; ++id)
        locals.append(Json{{"busy",s.busy(id)},{"view",view_record(s.local(id))}});
    Json data{{"schema",1U},{"config",config},{"events",s.calendar().revision().value},
        {"time_ns",std::to_string(s.calendar().now().count())},{"history_sha256",history.value()},
        {"queue_sha256",queue.value()},{"local_sha256",locals.value()},
        {"exchange_sha256",HistoryStore::sha256(bytes.value())},
        {"busy",s.service().busy()},{"tail_ns",std::to_string(s.service().tail().count())}};
    data["sha256"] = HistoryStore::sha256(data.dump());
    return data;
}

Json summary(const Simulation& s) {
    const auto& m = s.statistics();
    return {{"sent",m.sent},{"admitted",m.admitted},{"overloaded",m.overloaded},{"rejected",m.rejected},
        {"accepted",m.accepted},{"cancelled",m.cancelled},{"trades",m.trades},{"quotes",m.quotes},
        {"deliveries",m.deliveries},{"reports",m.reports},{"acks",m.acknowledgements},
        {"skipped",m.skipped},{"decisions",m.decisions},{"peak_pending",m.peak_pending},
        {"pending",s.calendar().size()},{"periods",s.exchange().operations().periods}};
}

Json duration_record(const Durations& values) {
    if (!values.count) return Json{{"count",0}};
    return {{"count",values.count},{"min_ns",std::to_string(values.minimum.count())},
        {"max_ns",std::to_string(values.maximum.count())},
        {"sum_ns",values.total ? Json(std::to_string(*values.total)) : Json(nullptr)}};
}

Json measured(const Measurements& m) {
    Json result{{"rejection_reasons",m.rejections},
        {"waiting",duration_record(m.waiting)},{"sent_to_completion",duration_record(m.sent_to_completion)},
        {"quote_age",duration_record(m.quote_age)},{"news_age",duration_record(m.news_age)}};
    for (std::size_t i=0; i<path_names.size(); ++i)
        result[std::string(path_names[i])] = duration_record(m.paths[i]);
    return result;
}

Json step(Simulation& s, Digest& history, Measurements& metrics) {
    const auto t = s.step();
    metrics.observe(t);
    Json row = event_record(t.event);
    row["outcome"] = t.outcome;
    row["trades"] = t.trades;
    row["wait_ns"] = std::to_string(t.waiting_ns);
    history.append(row);
    return row;
}
} // namespace

Json run(const Json& request, const RunLimits& limits) {
    const auto ceiling = std::min(limits.events, event_limit);
    auto check = [&](std::uint64_t i) {
        if (limits.check && i % 128 == 0) limits.check();
    };
    fields(request, {"schema","config","resume","until_ns","max_events","trace_limit"});
    const auto resume = request.contains("resume");
    if (number(request.at("schema")) != 1 || resume == request.contains("config"))
        throw std::invalid_argument("expected schema 1 and exactly one config or resume");
    const auto until = parse_ns<VirtualClock>(request.at("until_ns").get<std::string>());
    const auto trace_limit = request.contains("trace_limit") ? number(request.at("trace_limit"), 4096) : 0;
    const auto max_events = request.contains("max_events") ? number(request.at("max_events"), event_limit) : event_limit;
    const auto& source = resume ? request.at("resume") : request;
    const auto& config = source.at("config");
    if (config.dump().size() > input_limit / 2) throw std::length_error("checkpoint config exceeds budget");
    Simulation s(configuration(config));
    if (limits.sample) limits.sample(s);
    Digest history;
    Measurements metrics;
    if (resume) {
        fields(source, {"schema","config","events","time_ns","history_sha256","queue_sha256",
                        "local_sha256","exchange_sha256","busy","tail_ns","sha256"});
        if (number(source.at("schema")) != 1 || !source.at("sha256").is_string())
            throw std::invalid_argument("invalid checkpoint format");
        const auto count = number(source.at("events"), ceiling);
        Json copy = source;
        copy.erase("sha256");
        if (source.at("sha256") != HistoryStore::sha256(copy.dump()))
            throw std::invalid_argument("invalid checkpoint checksum");
        for (std::uint64_t i=0; i<count; ++i) {
            check(i);
            step(s, history, metrics);
            if (limits.sample) limits.sample(s);
        }
        if (checkpoint(s, config, history) != source) throw std::invalid_argument("replay mismatch");
    }
    if (until < s.calendar().now()) throw std::invalid_argument("horizon before committed time");
    auto trace = Json::array();
    std::size_t trace_bytes{};
    bool paused = false;
    const auto due = [&] { return s.calendar().peek() && s.calendar().peek()->key.time <= until; };
    for (std::uint64_t i=0; i<max_events && due() && s.calendar().revision().value<ceiling; ++i) {
        check(i);
        auto row = step(s, history, metrics);
        if (limits.sample) limits.sample(s);
        paused = limits.pause && limits.pause(s, row);
        if (i >= limits.trace_skip && trace.size() < trace_limit && trace_bytes < 8*1024*1024) {
            trace_bytes += row.dump().size();
            trace.push_back(std::move(row));
        }
        if (paused) break;
    }
    check(0);
    Json result{{"schema",1U},{"status",due() ? "event_limit" : "horizon"},
        {"checkpoint",checkpoint(s,config,history)},{"summary",summary(s)},
        {"observed",measured(metrics)},{"trace",std::move(trace)}};
    if (paused) result["paused"] = true;
    if (limits.inspect) result["inspection"] = limits.inspect(s);
    return result;
}

} // namespace basalt::chronos::protocol
