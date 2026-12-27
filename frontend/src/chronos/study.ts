import type { Config, Result } from "./model";
import { runTrial, type Waiting } from "./trial";
import type { Session } from "./useSession";
import { adjustHolm, describePairs, correlation } from "./inference";

export type PairMode = "ties" | "all";
const outcomes = ["trades","rejected","sent","decisions","skipped"] as const;

export function pairedConfig(config: Config, seed: number, mode: PairMode): Config {
  return mode === "ties" ? { ...config, tie_seed: seed } :
    { ...config, economy_seed: seed, latency_seed: seed, strategy_seed: seed, tie_seed: seed };
}
function record(result: Result) {
  if (result.status !== "horizon") throw new Error("A study run reached the event ceiling. Shorten the horizon and retry.");
  // Dropping a missing outcome silently changes the family of Holm tests.
  if (outcomes.some(key => !Number.isSafeInteger(result.summary[key]) || result.summary[key] < 0))
    throw new Error("Incomplete trial measurements. Check the local Chronos server and rerun this study.");
  return {
    digest: result.checkpoint.sha256, trades: result.summary.trades, rejected: result.summary.rejected,
    skipped: result.summary.skipped, decisions: result.summary.decisions, sent: result.summary.sent,
    latestBuyer: result.inspection.fills[0]?.buyer ?? null,
    waiting: result.observed.waiting, reasons: result.observed.rejection_reasons,
  };
}

export async function study(baseline: Session, current: Session, first: number, count: number, mode: PairMode,
  signal: AbortSignal, progress: (completed: number) => void, waiting?:Waiting) {
  if (baseline.until !== current.until || [baseline, current].some(s => s.result.status !== "horizon"))
    throw new Error("Complete both runs through the same horizon before pairing seeds.");
  if (!Number.isSafeInteger(first) || first < 0 || !Number.isInteger(count) || count < 1 || count > 24 ||
      first > Number.MAX_SAFE_INTEGER - (count-1)) throw new Error("Choose 1–24 seeds within the safe integer range.");
  type Arm = ReturnType<typeof record>;
  const rows: { seed:number; baseline: Arm; current: Arm }[] = [];
  let completed = 0;
  const run = async (config: Config, seed: number) => {
    signal.throwIfAborted();
    const result = record(await runTrial({ schema: 1, until_ns: baseline.until,
      trace_limit: 0, config: pairedConfig(config,seed,mode) }, signal,waiting));
    signal.throwIfAborted();
    progress(++completed);
    return result;
  };
  const a = baseline.result.checkpoint.config;
  const b = current.result.checkpoint.config;
  for (let i = 0; i < count; ++i) {
    const seed = first + i;
    rows.push({ seed, baseline: await run(a, seed), current: await run(b, seed) });
  }
  const metrics = outcomes.map(name => ({ name, values:rows.map(r => r.current[name] - r.baseline[name]) }));
  const raw = metrics.map(({name,values}) => ({ name, ...describePairs(values),
    correlations: metrics.map(m => correlation(values,m.values)) }));
  const corrected = adjustHolm(raw.map(row => row.p));
  const analysis = raw.map((row,i) => ({ ...row, holm:corrected[i] }));
  return { schema: 1, until_ns: baseline.until, mode, baseline: a, current: b, rows, analysis };
}

export type Study = Awaited<ReturnType<typeof study>>;
