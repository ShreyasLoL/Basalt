import { runLimits } from "./limits";
import type { Entry } from "./archive";
import { execute, replayCheckpoint } from "./runApi";
import type { Plan } from "./model";
import { buildPlan, edit } from "./plan";

export async function restorePlan(plan: Plan, signal: AbortSignal) {
  const draft = edit(plan);
  // Check the original controls before the zero-event verification request
  // replaces the budget. The native worker still validates the original config.
  buildPlan(draft);
  await execute({ ...plan, max_events: 0 }, signal);
  return draft;
}

export async function recover(entry: Entry, signal: AbortSignal) {
  if (entry.plan) return { draft: await restorePlan(entry.plan, signal) };
  const cp = entry.checkpoint!;
  // Rebuild with the original horizon so paused runs preserve their stop condition.
  const offset = Math.max(0, cp.events - runLimits.pageRows);
  const result = await replayCheckpoint(cp, entry.until, { trace_limit: runLimits.pageRows, trace_skip: offset }, signal);
  const draft = edit({ schema: 1, config: result.checkpoint.config, until_ns: entry.until === "0" ? "1" : entry.until });
  return { draft, session: { result, until: entry.until, offset, parent: entry.parent } };
}
