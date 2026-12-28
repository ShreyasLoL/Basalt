import type { Entry } from "./archive";
import { execute, replayCheckpoint } from "./runApi";
import { edit } from "./plan";

export async function recover(entry: Entry, signal: AbortSignal) {
  if (entry.plan) {
    await execute({ ...entry.plan, max_events: 0 }, signal);
    return { draft: edit(entry.plan) };
  }
  const cp = entry.checkpoint!;
  // Rebuild with the original horizon so paused runs preserve their stop condition.
  const offset = Math.max(0, cp.events - 256);
  const result = await replayCheckpoint(cp, entry.until, { trace_limit: 256, trace_skip: offset }, signal);
  const draft = edit({ schema: 1, config: result.checkpoint.config, until_ns: entry.until === "0" ? "1" : entry.until });
  return { draft, session: { result, until: entry.until, offset, parent: entry.parent } };
}
