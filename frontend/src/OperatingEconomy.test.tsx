import { cleanup, render, screen } from "@testing-library/react";
import { afterEach, expect, it } from "vitest";
import { MarketQuality, OperatingCompanies, OperatingEvents } from "./OperatingEconomy";
import { operatingRole, validOperations, validSnapshotNumbers, type Operations } from "./operatingData";

afterEach(cleanup);

function sample(): Operations {
  return {
    schema: 1, step: 30, period_steps: 30, household: "3", household_cash: 110,
    firms: [{ company: "1", supplier: "0", treasury: "4", cash: 90, payout_bps: 0, unit_price: 2 }],
    markets: [{ symbol: "ORE", spread: null, volume: 0, bid_depth: 1, ask_depth: 0, truncated: false,
      fills: 0, signed_move: null, sweep_cost: null, volatility_bps: null }],
    history: [{ period: 1, cause: "Supplier outage", affected: "1", start: 1, duration: 2, publish_step: 32,
      consumption: 0, payable: 0, profit: -10, statements: [{ company: "1", capacity: 0, demand: 5,
        produced: 0, final_units: 0, sales: 0, input_sales: 0, inputs: 0, wages: 0, overhead: 10,
        profit: -10, dividends: 0, cash: 90, payable: 0, writeoff: 0, equity: 90, failed: false }] }],
  };
}

it("admits fractional execution analytics without relaxing ledger or book validation", () => {
  const operations = sample();
  const market = operations.markets[0];
  Object.assign(market, { fills: 9, volume: 9, spread: 2, signed_move: -0.75, sweep_cost: 0.5, volatility_bps: 773.994 });
  expect(validSnapshotNumbers({ operations })).toBe(true);
  expect(validSnapshotNumbers({ operations, accounts: [{ cash: 0.5 }] })).toBe(false);
  expect(validSnapshotNumbers({ operations, signed_move: -0.75 })).toBe(false);
  market.spread = 0.5;
  expect(validSnapshotNumbers({ operations })).toBe(false);
  market.spread = 2;
  market.volatility_bps = Infinity;
  expect(validSnapshotNumbers({ operations })).toBe(false);
});

it("rejects mismatched company ledgers and unsafe cash", () => {
  const data = sample();
  expect(validOperations(data)).toBe(true);
  expect(operatingRole(data, 4)).toBe("Company 1 treasury");
  expect(operatingRole(data, "3")).toBe("Household");
  data.history[0].statements[0].profit = 0;
  expect(validOperations(data)).toBe(false);
  expect(validOperations({ ...sample(), household_cash: 2 ** 54 })).toBe(false);
});

it("distinguishes researcher statements from the earnings release", () => {
  const props = { data: sample(), companies: [], currency: "BSC", revision: 33 };
  render(<><OperatingCompanies {...props}/><OperatingEvents {...props}/></>);
  expect(screen.getByText(/Pending publication at step 32/)).toBeTruthy();
  expect(screen.getByText("Supplier outage")).toBeTruthy();
  expect(screen.getByRole("region", { name: "Income and balance sheets" }).tabIndex).toBe(0);
});

it("does not invent a spread or volatility when only a bid exists", () => {
  render(<MarketQuality data={sample()} revision={35} />);
  expect(screen.getAllByText("Unavailable")).toHaveLength(4);
});

it("explains how to reach the first close", () => {
  render(<OperatingCompanies data={{ ...sample(), step: 0, history: [] }} companies={[]} currency="BSC" revision={0} />);
  expect(screen.getByText(/Advance to step 30/)).toBeTruthy();
});
