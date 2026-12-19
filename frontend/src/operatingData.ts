import { validSandboxId, validSandboxAmount } from "./sandboxAmount";

export type Mandate = {
  risk_bps: number; horizon: number; decision_steps: number; feed_steps: number;
  reports: boolean; eligible_period: number | null; sensitivity: number;
};
type Firm = {
  company: string; supplier: string; treasury: string; cash: number; payout_bps: number; unit_price: number;
};
type Statement = {
  company: string; capacity: number; demand: number; produced: number; final_units: number;
  sales: number; input_sales: number; inputs: number; wages: number; overhead: number;
  profit: number; dividends: number; cash: number; payable: number; writeoff: number; equity: number; failed: boolean;
};
type Release = {
  period: number; cause: string; affected: string; start: number; duration: number; publish_step: number;
  consumption: number; profit: number; payable: number; statements: Statement[];
};
type Quality = {
  symbol: string; spread: number | null; bid_depth: number; ask_depth: number; volume: number;
  fills: number; truncated: boolean; volatility_bps: number | null; sweep_cost: number | null; signed_move: number | null;
};
export type Operations = {
  schema: number; step: number; period_steps: number; household: string; household_cash: number;
  firms: Firm[]; history: Release[]; markets: Quality[];
};

const count = (n: number) => Number.isSafeInteger(n) && n >= 0;
const id = (n: string) => typeof n === "string" && validSandboxId(n);
export function validMandate(m: Mandate) {
  return !!m && typeof m.reports === "boolean" && [m.risk_bps, m.horizon, m.decision_steps, m.feed_steps, m.sensitivity].every(count)
    && m.risk_bps <= 10000 && m.horizon > 0 && m.horizon <= 5 && (m.eligible_period === null || (m.reports && count(m.eligible_period)));
}

export function validOperations(o: Operations) {
  if (!o || o.schema !== 1 || !count(o.step) || !count(o.period_steps) || !o.period_steps ||
      !count(o.household_cash) || !id(o.household) || !Array.isArray(o.firms) || !o.firms.length || o.firms.length > 64 ||
      !o.firms.every(f => f && id(f.company) && id(f.treasury) && validSandboxAmount(f.supplier) &&
        [f.cash, f.payout_bps, f.unit_price].every(count) && f.payout_bps <= 10000)) return false;
  const companies = new Set(o.firms.map(f => f.company));
  const closes = Math.floor(o.step / o.period_steps);
  return companies.size === o.firms.length && o.firms.every(f => f.supplier === "0" || companies.has(f.supplier))
    && Array.isArray(o.history) && o.history.length === Math.min(closes, 8)
    && o.history.every((h, i) => h && h.period === closes - o.history.length + i + 1 &&
      typeof h.cause === "string" && (h.affected === "0" || companies.has(h.affected)) &&
      [h.start, h.duration, h.publish_step, h.consumption, h.payable].every(count) && Number.isSafeInteger(h.profit) &&
      Array.isArray(h.statements) && h.statements.length === o.firms.length &&
      h.statements.every((s, j) => s && s.company === o.firms[j].company && typeof s.failed === "boolean" &&
        [s.capacity, s.demand, s.produced, s.final_units, s.sales, s.input_sales, s.inputs, s.wages, s.overhead,
         s.dividends, s.cash, s.payable, s.writeoff].every(count) && s.produced <= s.capacity && s.final_units <= s.produced &&
        s.equity === s.cash - s.payable && s.profit === s.sales + s.input_sales - s.inputs - s.wages - s.overhead))
    && Array.isArray(o.markets) && o.markets.length <= 257 &&
      o.markets.every(m => m && typeof m.symbol === "string" && typeof m.truncated === "boolean" &&
        [m.bid_depth, m.ask_depth, m.volume, m.fills].every(count) &&
        (m.spread === null || count(m.spread)) &&
        [m.volatility_bps, m.sweep_cost, m.signed_move].every(n => n === null ||
          (Number.isFinite(n) && Math.abs(n) <= Number.MAX_SAFE_INTEGER)));
}

function safeIntegers(value: unknown): boolean {
  if (typeof value === "number") return Number.isSafeInteger(value);
  if (Array.isArray(value)) return value.every(safeIntegers);
  if (value && typeof value === "object") return Object.values(value).every(safeIntegers);
  return true;
}

// Preserve exact integer checks everywhere except the three derived statistics.
export function validSnapshotNumbers<T extends { operations?: Operations }>(snapshot: T) {
  if (!snapshot || typeof snapshot !== "object") return false;
  const { operations, ...rest } = snapshot;
  if (!safeIntegers(rest)) return false;
  if (operations === undefined) return true;
  if (!validOperations(operations)) return false;
  const { markets, ...ledger } = operations;
  return safeIntegers(ledger) && markets.every(({ volatility_bps, sweep_cost, signed_move, ...book }) =>
    safeIntegers(book));
}

export function operatingRole(data: Operations | undefined, account: number | string) {
  if (data?.household === String(account)) return "Household";
  const firm = data?.firms.find(f => f.treasury === String(account));
  return firm ? "Company " + firm.company + " treasury" : undefined;
}
