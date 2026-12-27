import { runTrial, type Waiting } from "./trial";
import { variants, type Axis } from "./sweep";
import type { Session } from "./useSession";
import { mark } from "./wealth";

export function evaluateWindows(arms: { label:string; samples:{ time:string; pnl:string }[] }[]) {
  if (!arms.length || arms.some(a => a.samples.length !== 4)) throw new Error("Four observations required for each variant.");
  return [0,1,2].map(i => {
    // Stable input order breaks ties. The next observation plays no role in selection.
    const best = arms.reduce((a,b) => BigInt(b.samples[i].pnl)>BigInt(a.samples[i].pnl) ? b : a);
    const now = best.samples[i], next = best.samples[i+1];
    return { label:best.label, cut:now.time, until:next.time, train:now.pnl,
      subsequent:(BigInt(next.pnl)-BigInt(now.pnl)).toString(),
      tied:arms.filter(a => a.samples[i].pnl === now.pnl).length };
  });
}

export async function walkForward(session: Session, actor:number, axis:Axis, text:string,
  signal:AbortSignal, progress:(n:number,total:number) => void, waiting?:Waiting) {
  const configs = variants(session,actor,axis,text);
  const end = BigInt(session.until);
  if (end < 4n) throw new Error("Choose a horizon of at least 4 ns.");
  const arms = [];
  for (const variant of configs) {
    const samples = [];
    for (let i=1;i<=4;i++) {
      signal.throwIfAborted();
      const time = String(end*BigInt(i)/4n);
      const result = await runTrial({ schema:1, config:variant.config, until_ns:time, trace_limit:0 },signal,waiting);
      if (result.status !== "horizon") throw new Error("Incomplete walk-forward window. Shorten the horizon.");
      const trader = result.inspection.actors.find(t => t.id===actor);
      if (!trader) throw new Error("Missing participant.");
      samples.push({ time, pnl:String(mark(trader,result.inspection.markets).pnl), digest:result.checkpoint.sha256 });
      signal.throwIfAborted();
      progress(arms.length*4+i, configs.length*4);
    }
    arms.push({ ...variant, samples });
  }
  return { schema:1, actor, axis, source:session.result.checkpoint.sha256, arms, windows:evaluateWindows(arms) };
}
