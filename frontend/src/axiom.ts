import { isSha256 } from "./hex";

export const reportLimit = 16 * 1024 ** 2;
const formatter = new Intl.NumberFormat("en-US", { maximumFractionDigits: 4 });
export const fmt = (n?: number | null, scale = 1) => n == null ? "—" : formatter.format(n * scale);

function check(ok: unknown, reason = "Invalid or unsupported Axiom snapshot."): asserts ok {
  if (!ok) throw new Error(reason);
}

function seeds(text: string) {
  const items = text.split(",").map(x => x.trim());
  check(items.length <= 128 && new Set(items).size === items.length &&
    items.every(x => /^(0|[1-9]\d{0,19})$/.test(x) && BigInt(x) < (1n << 64n)),
    "Enter up to 128 unique unsigned 64-bit seeds, separated by commas.");
  return items;
}

export function design(scenario: string, seedText: string, populations: string, steps: string, bonus: string) {
  const ids = seeds(seedText);
  const traders = populations.split(",").map(x => /^\d+$/.test(x.trim()) ? Number(x) : NaN);
  check(["steady", "equilibrium"].includes(scenario));
  check(/^\d+$/.test(steps) && +steps >= 1 && +steps <= 1000000, "Use 1 to 1,000,000 steps.");
  check(/^\d+$/.test(bonus) && +bonus > 0 && +bonus <= 10000, "Use 1 to 10,000 basis points.");
  check(traders.length <= 64 && traders.every(x => x >= 12 && x <= 9987) &&
    new Set(traders).size === traders.length, "Enter distinct populations from 12 to 9,987.");
  check(ids.length * traders.length <= 256, "Reduce the sweep to at most 512 runs.");
  check(Math.max(...traders) * +steps <= 30000000, "Reduce steps or population to fit the worker budget.");
  const positions = (Math.max(...traders) + 13) * 12;
  check(Math.floor(+steps / 30) <= Math.min(10000, Math.floor(20000000 / positions)),
    "Reduce the horizon to fit the operating history budget.");
  const plan = { schema: 1, base: { scenario, steps: +steps, sample: 60 },
    sweep: { traders }, cases: [{ name: "control" }, { name: "bonus", bonus_bps: +bonus }] };
  // JavaScript numbers cannot represent every native seed. Splice validated decimal tokens only.
  return JSON.stringify(plan).slice(0, -1) + ',"seeds":[' + ids.join(",") + "]}";
}

function record(x: unknown): Record<string, unknown> {
  check(x && typeof x === "object" && !Array.isArray(x));
  return x as Record<string, unknown>;
}
function list(x: unknown, max = 512) {
  check(Array.isArray(x) && x.length <= max);
  return x.map(record);
}
function label(x: unknown, limit = 256) {
  check(typeof x === "string" && x.length <= limit);
  return x;
}
function hash(x: unknown) {
  check(isSha256(label(x)));
  return String(x);
}
function value(x: unknown) {
  check(typeof x === "number" && Number.isFinite(x) && Math.abs(x) <= 1e30);
  return x;
}
function count(x: unknown, max = 100000000) {
  check(Number.isInteger(value(x)) && Number(x) >= 0 && Number(x) <= max);
  return Number(x);
}
function opt(x: unknown) {
  return x === null ? null : value(x);
}
function stat(x: unknown) {
  const s = record(x);
  return { mean: opt(s.mean), median: opt(s.median), n: count(s.n), missing: count(s.missing) };
}

function diagnostics(d: Record<string, unknown>) {
  const markets = Object.entries(record(d.markets));
  check(markets.length <= 128);
  return {
    markets: markets.map(([id, raw]) => {
      const m = record(raw), t = record(m.metrics), v = record(m.discovery);
      const refs = record(v.references);
      check(/^\d{1,20}$/.test(id));
      return { id, symbol: label(m.symbol), fills: count(t.fills), paired: value(t.paired),
        costs: [t.spread, t.depth, t.effective, t.realized, t.impact].map(stat),
        slip: opt(t.slippage), stale: count(t.stale), worst: opt(v.worst_price), anchor: value(m.anchor),
        gaps: [refs.anchor, refs.book, refs.earnings, refs.payout].map(r => stat(record(r).gap)) };
    }),
    flows: list(d.flows, 240).map(f => ({ step: count(f.step), household: value(f.household),
      consumption: value(f.consumption), labour: value(f.labour), failed: count(f.failed) })),
    companies: list(d.companies, 128).map(c => {
      const f = c.financials === null ? null : record(c.financials);
      if (f) check(typeof f.failed === "boolean");
      return { id: count(c.id), name: label(c.name), sector: label(c.sector),
        constrained: count(record(c.exposure).constrained),
        close: f && { revenue: value(f.revenue), margin: opt(f.margin), cash: value(f.cash),
          runway: opt(f.runway), supplier: count(f.supplier), failed: Boolean(f.failed) } };
    }),
    cohorts: list(d.cohorts, 8).map(c => ({ style: count(c.style, 7), n: count(c.count),
      pnl: stat(c.pnl), dividends: value(c.dividends), fees: value(c.fees),
      passive: opt(record(c.shares).passive), units: opt(record(c.shares).units), wealth: opt(c.wealth_share) })),
    wealth: list(d.wealth, 240).map(w => ({ step: count(w.step), priced: count(w.priced),
      wealth_hhi: opt(w.wealth_hhi), top: opt(w.top) })),
    correlations: list(d.correlations, 120).map(c => ({ x: value(c.x), y: value(c.y),
      r: opt(c.pearson), n: count(c.n) })),
  };
}

export function snapshot(text: string) {
  check(new TextEncoder().encode(text).length <= reportLimit, "Snapshot exceeds 16 MiB.");
  const r = record(JSON.parse(text));
  check(r.schema === 1 && r.kind === "axiom" && typeof r.plan === "string");
  check(record(JSON.parse(r.plan)).schema === 1);
  const runs = list(r.runs).map((run, i) => {
    const c = record(run.config), status = label(run.status);
    check(["pending", "interrupted", "failed", "invalid", "complete"].includes(status) && run.index === i);
    const seed = label(run.seed);
    check(seeds(seed)[0] === seed && !seed.includes(","));
    const complete = status === "complete";
    return { status, seed, name: label(run.case), point: count(run.point), scenario: label(c.scenario),
      steps: count(c.steps), sample: count(c.sample), traders: count(c.traders),
      error: run.error === undefined ? "" : label(run.error, 640),
      state: complete ? hash(run.state) : "", build: complete ? label(run.build) : "",
      source: complete ? label(record(run.source).revision) : "",
      dirty: complete && record(run.source).dirty !== false,
      metrics: complete ? record(run.metrics) : {} as Record<string, unknown> };
  });
  const selected = count(r.selected, runs.length - 1);
  check((runs[selected].status === "complete") === (r.detail !== null));
  const groups = list(r.groups).map(g => {
    const n = count(g.n, runs.length), name = label(g.case), point = count(g.point);
    const matches = runs.filter(run => run.name === name && run.point === point);
    check(n > 0 && matches.length === n);
    const effects = record(g.effects);
    const metrics = new Map(Object.entries(record(g.metrics)).map(([key, raw]) => {
      const summary = stat(raw), e = effects[key] ? record(effects[key]) : null;
      check(summary.n + summary.missing === n);
      const ci = e?.mean_ci95;
      if (e) check(ci === null || (Array.isArray(ci) && ci.length === 2));
      return [label(key), { ...summary, q1: opt(record(raw).q1), q3: opt(record(raw).q3),
        pairs: e ? count(e.n, n) : 0, delta: e ? opt(e.mean) : null,
        ci: Array.isArray(ci) ? ci.map(value) : null }] as const;
    }));
    return { n, name, point, traders: matches[0].traders, metrics };
  });
  check(groups.reduce((total, g) => total + g.n, 0) === runs.length &&
    new Set(groups.map(g => JSON.stringify([g.name, g.point]))).size === groups.length);
  return { text, runs, groups, plan: r.plan, collection: hash(r.collection), worker: hash(r.worker),
    currency: label(r.currency), multiple: count(r.multiple), selected,
    detail: r.detail === null ? null : diagnostics(record(r.detail)) };
}

export type Snapshot = ReturnType<typeof snapshot>;
