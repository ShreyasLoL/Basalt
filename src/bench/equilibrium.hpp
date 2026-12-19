#pragma once

#include "basalt/economy/default_genesis.hpp"
#include "basalt/economy/market_quality.hpp"
#include "basalt/economy/portfolio_observation.hpp"
#include <chrono>
#include <iostream>
#include <set>

namespace basalt::economy::experiment {

struct Path {
    std::uint64_t opening{}, peak{}, latest{}, observations{};
    double drawdown{};
    void update(std::uint64_t value) {
        if (!observations++) opening = value;
        peak = std::max(peak, value);
        latest = value;
        if (peak) drawdown = std::max(drawdown, static_cast<double>(peak - value) / static_cast<double>(peak));
    }
};

struct Sample {
    std::map<std::uint64_t, Path> traders;
    std::map<std::uint64_t, std::uint64_t> last_volume;
    std::map<ParticipantStrategy, std::uint64_t> activity;
    std::set<std::uint64_t> trader_ids;
    std::uint64_t books{}, paired{}, inactive{}, volume{}, stale{}, complete{}, first_mark{}, last_mark{};
    double spreads{}, depth{}, largest_return{}, hhi{}, top_share{}, sales_hhi{};
    std::uint64_t sales_samples{};
    bool truncated{};

    explicit Sample(const GenesisConfig& g) {
        for (const auto& p : g.participants) trader_ids.insert(p.participant_id);
    }

    void record(const RuntimeSnapshot& s) {
        if (!s.operations.reports.empty() && s.revision % s.genesis.economy.period_steps == 0) {
            double sales = 0, squares = 0;
            for (const auto& firm : s.operations.reports.back()) {
                const auto v = static_cast<double>(firm.sales);
                sales += v;
                squares += v * v;
            }
            if (sales > 0) {
                sales_hhi += squares / (sales * sales);
                ++sales_samples;
            }
        }
        const auto observe = [&](std::uint64_t id, const auto& market) {
            const auto q = market_quality(market.book, market.trades);
            ++books;
            if (q.spread) { ++paired; spreads += static_cast<double>(*q.spread); }
            depth += static_cast<double>(q.ask_depth + q.bid_depth);
            const auto total = market.market_totals.volume.value();
            if (total == last_volume[id]) ++inactive;
            volume += total - last_volume[id];
            last_volume[id] = total;
            truncated |= market.trades_truncated;
            for (const auto& x : market.trades) {
                const auto reference = static_cast<double>(s.genesis.companies.at(
                    static_cast<std::size_t>(id - 9001)).fundamental_ticks);
                largest_return = std::max(largest_return, std::abs(static_cast<double>(x.trade.price) / reference - 1.0));
            }
        };
        observe(s.genesis.instrument_id, s);
        for (const auto& [id, m] : s.additional_markets) observe(id, m);
        const auto holdings = observe_portfolios(s);
        for (const auto& item : holdings) {
            if (!trader_ids.contains(item.participant_id)) continue;
            if (!item.total_value || !item.unknown_age_instruments.empty() || !item.stale_instruments.empty()) {
                ++stale;
                return; // Only compare the whole population at a common, fully marked step.
            }
        }
        if (!complete) first_mark = s.revision;
        last_mark = s.revision;
        ++complete;
        double total = 0, squares = 0, largest = 0;
        for (const auto& item : holdings) {
            if (!trader_ids.contains(item.participant_id)) continue;
            traders[item.participant_id].update(*item.total_value);
            const double v = static_cast<double>(*item.total_value);
            total += v;
            squares += v * v;
            largest = std::max(largest, v);
        }
        if (total > 0) { hhi = squares / (total * total); top_share = largest / total; }
    }

    void finish(const RuntimeSnapshot& s, double elapsed) {
        // One observation per market at the final revision. Do not count
        // overlapping retained executions again at every sampling point.
        struct Average {
            double sum{};
            std::size_t n{};
            void add(std::optional<double> value) {
                if (value) { sum += *value; ++n; }
            }
            void print() const {
                std::cout << ',' << n << ',';
                if (n) std::cout << sum / static_cast<double>(n);
            }
        };
        Average volatility, sweep, move;
        const auto observe = [&](const auto& market) {
            const auto q = market_quality(market.book, market.trades);
            volatility.add(q.volatility_bps);
            sweep.add(q.sweep_cost);
            move.add(q.signed_move);
        };
        observe(s);
        for (const auto& [id, market] : s.additional_markets) observe(market);
        // All orders in this harness are autonomous. Use the complete receipt
        // stream in the caller for activity, independent of the retained tape.
        std::uint64_t sides = 0, dominant = 0;
        std::optional<ParticipantStrategy> leader;
        for (const auto& [style, quantity] : activity) {
            sides += quantity;
            if (quantity > dominant) {
                dominant = quantity;
                leader = style;
            }
        }
        double worst = 0;
        std::int64_t max_gain = INT64_MIN, min_gain = INT64_MAX;
        for (const auto& [id, path] : traders) {
            worst = std::max(worst, path.drawdown);
            const auto change = static_cast<std::int64_t>(path.latest) - static_cast<std::int64_t>(path.opening);
            min_gain = std::min(min_gain, change);
            max_gain = std::max(max_gain, change);
        }
        const auto ratio = [](double a, std::uint64_t n) { return n ? a / static_cast<double>(n) : 0.0; };
        std::cout << "scenario,seed,traders,steps,periods,volume,paired,idle,mean_spread,mean_depth,max_deviation,"
                     "leader_side_share,marked_samples,missing_samples,wealth_hhi,top_share,worst_drawdown,"
                     "min_pnl,max_pnl,tape_truncated,leader_style,first_mark,last_mark,mean_sales_hhi,"
                     "volatility_markets,mean_volatility_bps,sweep_markets,mean_sweep_cost,"
                     "move_markets,mean_signed_move,household_cash,failed_firms,elapsed_ms\n";
        std::cout << s.genesis.scenario_name << ',' << s.genesis.seed << ',' << trader_ids.size() << ','
                  << s.revision << ',' << s.operations.periods << ',' << volume << ','
                  << ratio(static_cast<double>(paired), books) << ',' << ratio(static_cast<double>(inactive), books) << ',';
        if (paired) std::cout << ratio(spreads, paired);
        std::cout << ',' << ratio(depth, books) << ',';
        if (volume) std::cout << largest_return;
        std::cout << ',';
        if (sides) std::cout << ratio(static_cast<double>(dominant), sides);
        std::cout << ',' << complete << ',' << stale << ',';
        if (complete) std::cout << hhi << ',' << top_share;
        else std::cout << ',';
        std::cout << ',';
        if (complete > 1) std::cout << worst << ',' << min_gain << ',' << max_gain;
        else std::cout << ",,";
        std::cout << ',' << truncated << ',';
        if (leader) std::cout << static_cast<unsigned>(*leader);
        std::cout << ',';
        if (complete) std::cout << first_mark << ',' << last_mark;
        else std::cout << ',';
        std::cout << ',';
        if (sales_samples) std::cout << ratio(sales_hhi, sales_samples);
        volatility.print();
        sweep.print();
        move.print();
        std::cout << ',' << s.accounts.at(s.genesis.economy.household).cash << ',';
        if (!s.operations.reports.empty()) {
            const auto& firms = s.operations.reports.back();
            std::cout << std::count_if(firms.begin(), firms.end(), [](const auto& r) { return r.failed; });
        }
        std::cout << ',' << elapsed << '\n';
    }
};

inline int run(std::string_view name, std::uint64_t seed, std::uint32_t count, std::uint64_t steps) {
    auto scenario = operating_genesis(name, count);
    if (!scenario) return 2;
    scenario->seed = seed;
    auto w = World::create(*scenario);
    if (!w) return 2;
    WorldRuntime runtime(std::move(w.value()));
    Sample sample(*scenario);
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t i = 1; i <= steps; ++i) {
        const auto result = runtime.step();
        if (!result) {
            std::cerr << "Step " << i << " aborted: " << result.error().message << '\n';
            return 1;
        }
        if (i % 30 == 0 || i == steps) {
            const auto integrity = runtime.integrity();
            if (!integrity.ledger_ok || !integrity.exchange_ok) return 1;
            sample.record(runtime.snapshot());
        }
    }
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto image = runtime.capture_state_image();
    std::map<std::uint64_t, ParticipantStrategy> strategies;
    for (const auto& p : scenario->participants) strategies.emplace(p.participant_id, p.strategy);
    for (const auto& [id, r] : image.exchange.receipts)
        sample.activity[strategies.at(r.participant)] += r.cumulative_filled;
    auto restored = WorldRuntime::restore_state_image(image);
    if (!restored || restored.value()->snapshot().operations != runtime.snapshot().operations) return 1;
    sample.finish(runtime.snapshot(), elapsed);
    return 0;
}
} // namespace basalt::economy::experiment
