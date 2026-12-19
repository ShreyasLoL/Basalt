#include "basalt/chronos/simulation.hpp"
#include <chrono>
#include <iostream>

using namespace basalt;
using namespace basalt::chronos;

int main() {
    using Clock = std::chrono::steady_clock;
    std::cout << "population,subscribers,publications,deliveries,peak_pending,settle_host_us,delivery_host_us\n";
    for (auto population : {24U, 96U, 960U, 9987U}) {
        Config config;
        config.autonomous = false;
        config.population = population;
        for (OrderId id=1; id<=50; ++id) {
            const auto at = static_cast<std::int64_t>(2*id);
            config.commands.push_back({Instant(at), 1, id, false, Side::Sell, 50, 1});
            config.commands.push_back({Instant(at+1), 1, id, true});
        }
        Simulation sim(config);
        Measurement settle{}, delivery{};
        Snapshot<Quote> current;
        while (sim.calendar().peek()->key.time < Instant(102)) {
            const auto start = Clock::now();
            const auto row = sim.step();
            const auto cost = Clock::now() - start;
            if (row.event.key.phase == Phase::Settle) {
                settle += cost;
                current.reset();
            } else if (row.event.key.phase == Phase::Market) {
                delivery += cost;
                const auto q = std::get<Snapshot<Quote>>(row.event.data);
                if (current && current != q) return 1;
                current = q;
            }
        }
        const auto& stats = sim.statistics();
        const auto subscribers = (population + 11) / 12;
        if (stats.quotes != 100 || stats.deliveries != 100*subscribers ||
            !sim.exchange().verify_invariants()) return 1;
        std::cout << population << ',' << subscribers << ',' << stats.quotes << ',' << stats.deliveries << ','
                  << stats.peak_pending << ',' << std::chrono::duration_cast<std::chrono::microseconds>(settle).count()
                  << ',' << std::chrono::duration_cast<std::chrono::microseconds>(delivery).count() << '\n';
    }
}
