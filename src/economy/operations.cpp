#include "basalt/economy/operations.hpp"
#include "basalt/economy/conditions.hpp"
#include <algorithm>

namespace basalt::economy {
namespace {
using Amount = std::int64_t;
using Id = std::uint64_t;

Amount balance(const World& world, Id id) {
    return world.accounts().at(id).available_cash();
}

bool pay(World& world, Id from, Id to, Amount amount) {
    return amount == 0 || static_cast<bool>(world.transfer_cash(from, to, amount));
}

bool payroll(World& world, const FirmPolicy& f, Statement& row) {
    const auto amount = std::min(row.payable, balance(world, f.treasury));
    row.payable -= amount;
    return pay(world, f.treasury, world.genesis().economy.household, amount);
}

// Both seller and supplier must pre-fund production. Service units are consumed
// immediately, so there is no goods inventory to mark or carry across periods.
bool produce(World& world, std::vector<Statement>& rows, std::size_t i) {
    const auto& p = world.genesis().economy;
    const auto& f = p.firms[i];
    auto& r = rows[i];
    if (r.failed || r.payable) return true;
    Amount units = std::min({r.demand, r.capacity - r.produced, balance(world, p.household) / f.price});
    Amount cost = f.unit_wage;
    const auto source = std::find_if(p.firms.begin(), p.firms.end(),
        [&](const auto& supplier) { return supplier.company_id == f.supplier; });
    if (source != p.firms.end()) {
        const auto& s = rows[static_cast<std::size_t>(source - p.firms.begin())];
        if (s.failed || s.payable) return true;
        units = std::min(units, s.capacity - s.produced);
        if (source->unit_wage) units = std::min(units, balance(world, source->treasury) / source->unit_wage);
        cost += source->price;
    }
    if (cost) units = std::min(units, balance(world, f.treasury) / cost);
    if (!units) return true;
    if (source != p.firms.end()) {
        auto& s = rows[static_cast<std::size_t>(source - p.firms.begin())];
        const Amount labour = units * source->unit_wage;
        const Amount bill = units * source->price;
        if (!pay(world, source->treasury, p.household, labour) ||
            !pay(world, f.treasury, source->treasury, bill)) return false;
        s.produced += units;
        s.input_sales += bill;
        s.wages += labour;
        r.costs += bill;
    }
    r.final_units = units;
    r.produced += units;
    r.sales = units * f.price;
    r.wages += units * f.unit_wage;
    return pay(world, f.treasury, p.household, units * f.unit_wage) && pay(world, p.household, f.treasury, r.sales);
}

bool distribute(World& world, std::size_t i, Statement& r) {
    const auto& g = world.genesis();
    const auto& f = g.economy.firms[i];
    if (r.payable || r.failed || r.profit <= 0 || !f.dividend_bps) return true;
    const Id symbol = g.companies[i].instrument_id;
    const auto shares = [&](const Account& a) {
        return symbol == g.instrument_id ? a.asset_quantity : a.additional_assets.at(symbol).quantity;
    };
    const auto budget = std::min(balance(world, f.treasury), r.profit * f.dividend_bps / 10000);
    std::uint64_t issued = 0;
    if (symbol == g.instrument_id) issued = g.issued_assets;
    else for (const auto& instrument : g.additional_instruments)
        if (instrument.instrument_id == symbol) { issued = instrument.issued_assets; break; }
    if (!issued) return true;
    const auto rate = static_cast<std::uint64_t>(budget) / issued;
    if (!rate) return true;
    for (const auto& [id, account] : world.accounts()) {
        const auto held = shares(account);
        if (!held) continue;
        const auto credit = static_cast<Amount>(rate * held);
        if (!pay(world, f.treasury, id, credit)) return false;
        r.dividends += credit;
    }
    return true;
}

bool operate(World& world, Operations& history) {
    const auto& p = world.genesis().economy;
    std::vector<Statement> rows(p.firms.size());
    std::vector<Amount> opening(rows.size());
    const auto event = conditions(world.genesis(), history.periods + 1);
    // After interventions at most 30,000 units at 10,000, overhead 4M
    // and 120 cycles of arrears. All period products fit in int64.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& f = p.firms[i];
        auto& r = rows[i];
        r.period = history.periods + 1;
        r.company_id = f.company_id;
        if (!history.reports.empty()) {
            const auto& prior = history.reports.back()[i];
            r.payable = prior.payable;
            r.failed = prior.failed;
            r.missed = prior.missed;
        }
        opening[i] = balance(world, f.treasury) - r.payable;
        if (r.failed) continue;
        r.capacity = f.capacity;
        r.demand = f.demand;
        if (event.cause == Cause::DemandSlump) r.demand /= 2;
        if (event.company_id == f.company_id) {
            if (event.cause == Cause::InputOutage) r.capacity /= 4;
            if (event.cause == Cause::Expansion) {
                r.capacity += r.capacity / 2;
                r.demand += r.demand / 2;
            }
        }
        r.overhead = f.overhead;
        const auto& x = p.trial;
        if (x.active(r.period) && (!x.firm || x.firm == f.company_id)) {
            r.capacity = r.capacity * x.capacity_bps / 10000;
            r.demand = r.demand * x.demand_bps / 10000;
            r.overhead = r.overhead * x.overhead_bps / 10000;
        }
        r.payable += r.overhead;
        if (!payroll(world, f, r)) return false;
    }
    const auto offset = p.trial.rotate ? history.periods % rows.size() : 0;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (!produce(world, rows, (i + offset) % rows.size())) return false;

    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& f = p.firms[i];
        auto& r = rows[i];
        r.profit = r.sales + r.input_sales - r.costs - r.wages - r.overhead;
        if (!payroll(world, f, r)) return false;
        if (!r.failed) {
            r.missed = r.payable ? r.missed + 1 : 0;
            if (r.missed >= p.failure_periods) {
                r.failed = true;
                r.writeoff = r.payable;
                r.payable = 0;
            }
        }
        if (p.trial.bonus_bps && !r.failed && !r.payable && r.profit > 0) {
            const auto bonus = std::min(balance(world, f.treasury), r.profit * p.trial.bonus_bps / 10000);
            if (!pay(world, f.treasury, p.household, bonus)) return false;
            r.wages += bonus;
            r.profit -= bonus;
        }
        if (!distribute(world, i, r)) return false;
        r.cash = balance(world, f.treasury);
        if (r.equity() != opening[i] + r.profit + r.writeoff - r.dividends) return false;
    }
    ++history.periods;
    history.reports.push_back(std::move(rows));
    if (history.reports.size() > 8) history.reports.pop_front();
    return true;
}
} // namespace

std::uint64_t operating_period_limit(const World& world) {
    const auto positions = world.accounts().size() * (1 + world.genesis().additional_instruments.size());
    return positions ? std::min<std::uint64_t>(10000, 20'000'000 / positions) : 0;
}

common::Result<void> close_period(World& ledger, Operations& history) {
    using Result = common::Result<void>;
    if (ledger.genesis().version < 7 || (history.periods == 0) != history.reports.empty() ||
        (!history.reports.empty() && history.reports.back().size() != ledger.genesis().economy.firms.size()))
        return Result::failure({"INVALID_PERIOD", "Operating state does not match the world"});
    // Recovery rebuilds the ledger from receipts and period boundaries. Bound
    // work for a hostile image and refuse to create an unrecoverable world.
    if (history.periods >= operating_period_limit(ledger))
        return Result::failure({"PERIOD_LIMIT", "Operating history reached its replay capacity"});
    auto candidate = ledger;
    auto reports = history;
    if (!operate(candidate, reports) || !candidate.verify_invariants())
        return Result::failure({"CLOSE_FAILED", "Operating payments did not reconcile"});
    ledger = std::move(candidate);
    history = std::move(reports);
    return Result::success();
}
} // namespace basalt::economy
