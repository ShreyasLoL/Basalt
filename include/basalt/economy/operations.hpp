#pragma once

#include "basalt/economy/world.hpp"
#include <deque>

namespace basalt::economy {

// Flows cover a single period. Cash and labour payable are closing stocks.
struct Statement {
    std::uint64_t period{}, company_id{};
    std::int64_t capacity{}, demand{}, produced{}, final_units{}, sales{}, input_sales{};
    std::int64_t costs{}, wages{}, overhead{}, profit{}, dividends{}, cash{}, payable{}, writeoff{};
    std::uint32_t missed{};
    bool failed{};
    [[nodiscard]] std::int64_t equity() const noexcept { return cash - payable; }
    friend bool operator==(const Statement&, const Statement&) = default;
};

struct Operations {
    std::uint64_t periods{};
    std::deque<std::vector<Statement>> reports{};
    friend bool operator==(const Operations&, const Operations&) = default;
};

// Account-instrument work budget shared by live progression and replay.
[[nodiscard]] std::uint64_t operating_period_limit(const World& ledger);

// Only publish the new ledger and its reports together after all payments succeed.
[[nodiscard]] common::Result<void> close_period(World& ledger, Operations& history);

} // namespace basalt::economy
