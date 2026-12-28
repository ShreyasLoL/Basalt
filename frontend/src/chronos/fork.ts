import { runLimits } from "./limits";
import { execute } from "./runApi";
import type { Intervention } from "./model";
import { buildPlan, edit, ns } from "./plan";
import type { Session } from "./useSession";

export function branchPlan(session: Session, until: string, effect: Intervention) {
  const cp = session.result.checkpoint;
  if (BigInt(ns(until,"Branch horizon",true)) < BigInt(cp.time_ns)) throw new Error("The fork starts after this horizon.");
  const config = { ...cp.config, windows: [...(cp.config.windows ?? []), { ...effect, after:cp.events }] };
  return buildPlan(edit({ schema:1, until_ns:until, config, trace_limit: runLimits.pageRows }));
}

export async function fork(source: Session, until: string, effect: Intervention, signal: AbortSignal) {
  const cp = source.result.checkpoint;
  if (cp.events >= runLimits.events) throw new Error("Rewind before branching from the event ceiling.");
  const plan = branchPlan(source,until,effect);
  const prefix = (await execute({ ...plan, max_events:cp.events, trace_limit:0 },signal)).checkpoint;
  for (const k of ["events","time_ns","history_sha256","exchange_sha256","local_sha256","queue_sha256","busy","tail_ns"] as const)
    if (cp[k] === undefined || cp[k] !== prefix[k]) throw new Error("Fork diverged before intervention at " + k + ".");
  const follow = (resume: typeof cp) => execute({ schema:1, until_ns:until, resume, trace_limit: runLimits.pageRows },signal);
  const original = await follow(cp);
  signal.throwIfAborted();
  const changed = await follow(prefix);
  if (original.checkpoint.events === cp.events) throw new Error("No future events. Extend the horizon or rewind.");
  return { draft: edit(plan),
    baseline: { result:original, until, offset:cp.events, parent:cp.sha256 },
    branch: { result:changed, until, offset:cp.events, parent:cp.sha256 } };
}
