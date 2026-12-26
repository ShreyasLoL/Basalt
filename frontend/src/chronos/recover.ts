import type { Entry } from "./archive";
import { execute } from "./model";
import { edit } from "./plan";

// Compare every replay field, including the component hashes and service cursor.
// Object member order is immaterial. Command and latency sample order matter.
function canonical(value: unknown) {
  return JSON.stringify(value, (_, item) => {
    if (item === null || typeof item !== "object" || Array.isArray(item)) return item;
    return Object.fromEntries(Object.keys(item).sort().map(key => [key, item[key]]));
  });
}

export async function recover(entry: Entry, signal: AbortSignal) {
  if (entry.plan) {
    await execute({ ...entry.plan, max_events: 0 }, signal);
    return { draft: edit(entry.plan) };
  }
  const cp = entry.checkpoint!;
  // Rebuild with the original horizon so paused runs preserve their stop condition.
  const result = await execute({ schema: 1, config: cp.config, until_ns: entry.until,
    max_events: cp.events, trace_limit: 256, trace_skip: Math.max(0, cp.events - 256) }, signal);
  if (canonical(result.checkpoint) !== canonical(cp))
    throw new Error("Saved run diverged during replay. The current experiment is unchanged.");
  const draft = edit({ schema: 1, config: result.checkpoint.config, until_ns: entry.until === "0" ? "1" : entry.until });
  return { draft, session: { result, until: entry.until, offset: Math.max(0, cp.events - 256), parent: entry.parent } };
}
