#pragma once

#include "basalt/economy/operations.hpp"

namespace basalt::economy {

// Stocks include reserves. Dividends are the only net transfer from
// operating accounts to investors in the closed service model.
struct Circulation {
    std::int64_t household{}, companies{}, investors{}, claims{};
    std::int64_t consumption{}, inputs{}, labour{}, dividends{}, relief{};
    bool reconciled{};
};

inline Circulation opening_stocks(const GenesisConfig& g) {
    Circulation c;
    for (const auto& a : g.allocations) {
        if (a.participant_id == g.economy.household) c.household = a.cash;
        for (const auto& f : g.economy.firms)
            if (f.treasury == a.participant_id) c.companies += a.cash;
    }
    c.investors = g.issued_cash - c.household - c.companies;
    c.reconciled = true;
    return c;
}

// Input is a validated runtime close, never client-supplied statements.
inline Circulation circulation(const GenesisConfig& g, const std::map<std::uint64_t, Account>& accounts,
                               const std::vector<Statement>& rows, const Circulation& prior) {
    Circulation c;
    if (!prior.reconciled || rows.size() != g.economy.firms.size()) return c;
    c.household = accounts.at(g.economy.household).cash;
    std::int64_t receipts = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const auto& firm = g.economy.firms[i];
        if (firm.company_id != row.company_id || accounts.at(firm.treasury).cash != row.cash) return c;
        c.companies += row.cash;
        c.claims += row.payable;
        c.consumption += row.sales;
        c.inputs += row.costs;
        receipts += row.input_sales;
        c.labour += row.wages + row.overhead;
        c.dividends += row.dividends;
        c.relief += row.writeoff;
    }
    c.labour += prior.claims - c.claims - c.relief;
    for (const auto& [id, account] : accounts) {
        if (id == g.economy.household) continue;
        bool treasury = false;
        for (const auto& f : g.economy.firms) treasury |= f.treasury == id;
        if (!treasury) c.investors += account.cash;
    }
    c.reconciled = c.labour >= 0 && receipts == c.inputs &&
        c.household == prior.household + c.labour - c.consumption &&
        c.companies == prior.companies + c.consumption - c.labour - c.dividends &&
        c.investors == prior.investors + c.dividends &&
        c.household + c.companies + c.investors == g.issued_cash;
    return c;
}
} // namespace basalt::economy
