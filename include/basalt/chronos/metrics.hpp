#pragma once

#include "basalt/chronos/simulation.hpp"

namespace basalt::chronos {

// Streaming observations of committed events only. Very long experiments
// can exceed 64 bits of cumulative waiting even when each interval fits.
struct Durations {
    std::uint64_t count{};
    Delay minimum{}, maximum{};
    std::optional<std::uint64_t> total{0};
    void record(Delay interval) noexcept {
        if (!count || interval < minimum) minimum = interval;
        if (interval > maximum) maximum = interval;
        ++count;
        const auto n = static_cast<std::uint64_t>(interval.count());
        if (total && *total > UINT64_MAX - n) total.reset();
        if (total) *total += n;
    }
};

struct Measurements {
    std::array<Durations, path_names.size()> paths{};
    Durations waiting, sent_to_completion, quote_age, news_age;
    std::map<std::string, std::uint64_t> rejections;

    void observe(const Trace& trace) {
        const auto& e = trace.event;
        // Decisions also carry explanatory outcomes, even when no order is sent.
        if ((e.key.phase == Phase::Arrival || e.key.phase == Phase::Settle) && !trace.outcome.empty())
            ++rejections[trace.outcome];
        const auto delay = elapsed(e.created, e.key.time);
        auto record = [&](Path path) { paths.at(static_cast<std::size_t>(path)).record(delay); };
        switch (e.key.phase) {
        case Phase::Statement: record(Path::Public); break;
        case Phase::Market: record(Path::Market); break;
        case Phase::Observe: record(Path::Observe); break;
        case Phase::Decide: {
            record(Path::Compute);
            const auto& o = *std::get<Snapshot<Observation>>(e.data);
            if (o.view.quote->sequence.value) quote_age.record(elapsed(o.view.quote->published, o.started));
            if (o.view.earnings) news_age.record(elapsed(o.view.earnings->published, o.started));
            break;
        }
        case Phase::Arrival:
            record(std::get<Instruction>(e.data).command.cancel ? Path::Cancel : Path::Order);
            break;
        case Phase::Service: waiting.record(delay); break;
        case Phase::Settle:
            record(Path::Service);
            sent_to_completion.record(elapsed(std::get<Instruction>(e.data).command.send, e.key.time));
            break;
        case Phase::Report: record(Path::Report); break;
        case Phase::Acknowledge: record(Path::Ack); break;
        default: break;
        }
    }
};

} // namespace basalt::chronos
