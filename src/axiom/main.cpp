#include "basalt/economy/checkpoint.hpp"
#include "basalt/economy/circulation.hpp"
#include "basalt/economy/conditions.hpp"
#include "basalt/economy/default_genesis.hpp"
#include "basalt/persistence/history.hpp"
#include <nlohmann/json.hpp>
#include <charconv>
#include <chrono>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

namespace basalt::axiom {
using namespace economy;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

Json peak_bytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) return memory.PeakWorkingSetSize;
#elif defined(__linux__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024;
#endif
    return nullptr;
}

unsigned number(std::string_view arg, unsigned min, unsigned max) {
    unsigned n{};
    const auto [ptr, error] = std::from_chars(arg.data(), arg.data() + arg.size(), n);
    if (error != std::errc{} || ptr != arg.data() + arg.size() || n < min || n > max)
        throw std::invalid_argument("invalid numeric argument");
    return n;
}

struct Output {
    std::size_t bytes{};
    void write(const Json& row) {
        auto line = row.dump();
        bytes += line.size() + 1;
        if (bytes > 128U * 1024U * 1024U) throw std::runtime_error("trace limit exceeded");
        if (!(std::cout << line << '\n')) throw std::runtime_error("trace write failed");
    }
};

void audit_close(Output& out, const RuntimeSnapshot& s, Circulation& prior) {
    const auto& rows = s.operations.reports.back();
    auto c = circulation(s.genesis, s.accounts, rows, prior);
    if (!c.reconciled) throw std::runtime_error("cash flows do not reconcile");
    prior = c;
    Json firms = Json::array();
    for (const auto& r : rows)
        firms.push_back({r.company_id, r.capacity, r.demand, r.produced, r.final_units,
            r.sales, r.input_sales, r.costs, r.wages, r.overhead, r.profit, r.dividends,
            r.cash, r.payable, r.writeoff, r.missed, r.failed});
    const auto event = conditions(s.genesis, s.operations.periods);
    out.write({{"kind","close"},{"step",s.revision},{"period",s.operations.periods},
        {"event",{static_cast<int>(event.cause),event.company_id,event.start,event.duration}},
        {"firms",std::move(firms)},{"household",c.household},{"investors",c.investors},
        {"companies",c.companies},{"claims",c.claims},{"consumption",c.consumption},
        {"labour",c.labour},{"inputs",c.inputs},{"dividends",c.dividends},{"relief",c.relief}});
}

double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void actions(Output& out, unsigned t, const CycleTrace& trace) {
    if (trace.cancelled.empty() && trace.submitted.empty()) return;
    Json orders = Json::array();
    for (const auto& o : trace.submitted) {
        const auto& r = o.result;
        Json fills = Json::array();
        for (const auto& x : r.trades)
            fills.push_back({x.trade.resting_order_id,x.trade.price,x.trade.quantity,x.buyer_fee_minor});
        orders.push_back({r.order_id,o.participant,r.instrument_id,o.side == Side::Buy ? 1 : -1,
            o.limit,r.initial_quantity,o.before.bid.value_or(0),o.before.ask.value_or(0),std::move(fills)});
    }
    out.write({{"kind","cycle"},{"step",t},{"cancel",trace.cancelled},{"orders",std::move(orders)}});
}

void sample_world(Output& out, const RuntimeSnapshot& s) {
    Json markets = Json::array(), accounts = Json::array();
    const auto emit = [&](std::uint64_t id, const auto& m) {
        const auto& b = m.book;
        std::uint64_t bids = 0, asks = 0;
        for (const auto& l : b.bids) bids += l.total_volume;
        for (const auto& l : b.asks) asks += l.total_volume;
        markets.push_back({id,b.bids.empty() ? 0 : b.bids.front().price,
            b.asks.empty() ? 0 : b.asks.front().price,bids,asks,
            m.market_totals.execution_count.value(),m.market_totals.volume.value()});
    };
    emit(s.genesis.instrument_id,s);
    for (const auto& [id,m] : s.additional_markets) emit(id,m);
    for (const auto& p : s.genesis.participants) {
        const auto& a = s.accounts.at(p.participant_id);
        accounts.push_back({p.participant_id,a.cash,a.reserved_cash});
    }
    out.write({{"kind","sample"},{"step",s.revision},{"markets",std::move(markets)},
        {"accounts",std::move(accounts)}});
}

int run(const GenesisConfig& g, unsigned steps, unsigned sample, unsigned restart) {
    auto w = World::create(g);
    if (!w || g.version < 7 || steps / g.economy.period_steps > operating_period_limit(w.value()) ||
        g.participants.size() * steps > 30000000ULL ||
        g.participants.size() * (1 + (steps - 1) / sample) > 800000ULL ||
        restart >= steps) throw std::invalid_argument("invalid operating world, horizon or restart");
    auto runtime = std::make_unique<WorldRuntime>(std::move(w.value()));
    auto prior = opening_stocks(g);
    Output out;
    out.write({{"kind","start"},{"schema",1},{"build",AXIOM_BUILD},{"steps",steps},
        {"sample",sample},{"genesis_sha256",persistence::HistoryStore::sha256(serialize_genesis_json(g))}});
    double step_ms = 0, observe_ms = 0, restore_ms = 0;
    std::size_t checkpoint_bytes = 0;
    CycleTrace trace;
    for (unsigned t = 1; t <= steps; ++t) {
        const auto start = Clock::now();
        if (t > 1 && (t-1) % WorldRuntime::max_commands == 0 && !runtime->compact_checkpoint())
            throw std::runtime_error("journal window rollover failed");
        const auto ok = runtime->step_impl(t - 1, &trace);
        step_ms += elapsed(start);
        if (!ok) {
            out.write({{"kind","failed"},{"step",t},{"reason",ok.error().code}});
            return 3;
        }
        const auto observed = Clock::now();
        const bool close = t % g.economy.period_steps == 0;
        const bool sampled = t % sample == 0 || t == steps;
        if (close || sampled) {
            const auto integrity = runtime->integrity();
            if (!integrity.exchange_ok || !integrity.ledger_ok) throw std::runtime_error("invariant failure");
            auto state = runtime->snapshot();
            if (close) audit_close(out, state, prior);
            actions(out,t,trace);
            if (sampled) sample_world(out,state);
        } else actions(out,t,trace);
        observe_ms += elapsed(observed);
        if (t == restart) {
            const auto before = runtime->capture_state_image();
            const auto bytes = serialize_runtime_state_json(before);
            if (!bytes) throw std::runtime_error("image encoding failed");
            checkpoint_bytes = bytes.value().size();
            const auto started = Clock::now();
            const auto parsed = parse_runtime_state_json(bytes.value());
            if (!parsed) throw std::runtime_error("image decoding failed");
            auto resumed = WorldRuntime::restore_state_image(parsed.value());
            if (!resumed) throw std::runtime_error("restore failed");
            runtime = std::move(resumed.value());
            restore_ms = elapsed(started);
            const auto check = serialize_runtime_state_json(runtime->capture_state_image());
            if (!check || check.value() != bytes.value()) throw std::runtime_error("image round trip changed state");
        }
    }
    const auto image = runtime->capture_state_image();
    const auto encoded = serialize_runtime_state_json(image);
    if (!encoded) throw std::runtime_error("terminal image encoding failed");
    out.write({{"kind","end"},{"step",steps},{"orders",image.exchange.receipts.size()},
        {"state_sha256",persistence::HistoryStore::sha256(encoded.value())},{"image_bytes",encoded.value().size()},
        {"peak_bytes",peak_bytes()},{"checkpoint_bytes",checkpoint_bytes},
        {"step_ms",step_ms},{"observe_ms",observe_ms},{"restore_ms",restore_ms}});
    return 0;
}

int command(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "preset") {
        const auto g = operating_genesis(argv[2], number(argv[3],12,9987));
        if (!g) throw std::invalid_argument("unknown preset");
        std::cout << serialize_genesis_json(*g) << '\n';
        return 0;
    }
    if (argc != 5 || std::string_view(argv[1]) != "run")
        throw std::invalid_argument("use preset NAME COUNT or run STEPS SAMPLE RESTART_STEP < genesis.json");
    std::string input(4U * 1024U * 1024U + 1, '\0');
    std::cin.read(input.data(), static_cast<std::streamsize>(input.size()));
    input.resize(static_cast<std::size_t>(std::cin.gcount()));
    const auto g = parse_genesis_json(input);
    if (!g || std::cin.bad()) throw std::invalid_argument("invalid genesis");
    return run(g.value(),number(argv[2],1,1000000),number(argv[3],1,100000),number(argv[4],0,999999));
}
} // namespace basalt::axiom

int main(int argc, char** argv) {
    try {
        return basalt::axiom::command(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::cerr << e.what() << '\n';
        return 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 3;
    }
}
