import type { Config, StrategyRule } from "./model";
import { runTrial, type Waiting } from "./trial";
import type { Session } from "./useSession";
import { mark, styles } from "./wealth";

export const axes = {
  strategy:"Strategy tournament", risk_bps:"Risk budget (bps)", order:"Order latency (ns)",
  service:"Service latency (ns)", report:"Report latency (ns)", market:"Market data latency (ns)",
};
export type Axis = keyof typeof axes;
type Point = { label:string; config:Config };

export function variants(session: Session, actor: number, axis: Axis, text: string): Point[] {
  const { inspection, checkpoint, status } = session.result;
  if (status !== "horizon") throw new Error("Complete the run through its horizon before sweeping parameters.");
  const c = checkpoint.config;
  const trader = inspection.actors.find(t => t.id === actor);
  if (!trader) throw new Error("Select a trader in this run.");
  const policy = axis === "strategy" || axis === "risk_bps";
  if (policy && c.autonomous === false) throw new Error("Run an autonomous economy before comparing policies.");
  const candidates = axis === "strategy" ? styles.map((_,i) => String(i)) : text.split(",").map(s => s.trim());
  if (candidates.length < 2 || candidates.length > 8 || new Set(candidates).size !== candidates.length ||
    candidates.some(s => !/^(0|[1-9]\d{0,18})$/.test(s) || BigInt(s) > (axis === "risk_bps" ? 10000n : 9223372036854775807n)))
    throw new Error("Use 2–8 distinct whole numbers within the selected parameter range.");
  const initial: StrategyRule = c.rules?.find(r => r.actor === actor) ?? {
    actor, strategy:trader.strategy, risk_bps:trader.risk, reports:trader.reports, sensitivity:trader.sensitivity,
    horizon:trader.horizon, max_spread:0,
  };
  return candidates.map(value => {
    const config = structuredClone(c);
    if (policy) config.rules = [...(config.rules ?? []).filter(r => r.actor !== actor),{ ...initial, [axis]:Number(value) }];
    else {
      const prior = config.profiles?.find(p => p.actor === actor);
      config.profiles = [...(config.profiles ?? []).filter(p => p.actor !== actor),
        { actor, paths:{ ...prior?.paths,[axis]:value } }];
    }
    return { label:axis === "strategy" ? styles[Number(value)] : value, config };
  });
}

export async function sweep(session: Session, actor: number, axis: Axis, text: string, first: number,
  signal: AbortSignal, report: (n:number,total:number) => void, waiting?:Waiting) {
  const arms = variants(session,actor,axis,text);
  if (!Number.isSafeInteger(first) || first < 0 || first > Number.MAX_SAFE_INTEGER-2) throw new Error("Choose three consecutive safe seeds.");
  const rows = [];
  for (const arm of arms) {
    const samples = [];
    for (let i=0;i<3;i++) {
      signal.throwIfAborted();
      const seed = first+i;
      const result = await runTrial({ schema:1, until_ns: session.until, trace_limit:0,
        config:{ ...arm.config, economy_seed:seed, strategy_seed:seed, latency_seed:seed, tie_seed:seed } },signal,waiting);
      signal.throwIfAborted();
      if (result.status !== "horizon") throw new Error("A variant hit the event ceiling. Choose a shorter horizon.");
      const participant = result.inspection.actors.find(t => t.id === actor);
      if (!participant) throw new Error("Participant missing from sweep.");
      const { pnl } = mark(participant,result.inspection.markets);
      samples.push({ seed, pnl:pnl.toString(), trades:result.summary.trades, rejected:result.summary.rejected,
        digest:result.checkpoint.sha256 });
      report(rows.length*3+i+1,arms.length*3);
    }
    rows.push({ ...arm, samples, score:(BigInt(samples[0].pnl)+BigInt(samples[1].pnl)).toString() });
  }
  rows.sort((a,b) => BigInt(a.score) === BigInt(b.score) ? 0 : BigInt(a.score) > BigInt(b.score) ? -1 : 1);
  return { schema:1, axis, actor, until:session.until, source:session.result.checkpoint.sha256, rows };
}
export type Campaign = Awaited<ReturnType<typeof sweep>>;
