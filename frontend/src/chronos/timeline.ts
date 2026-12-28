import { runLimits } from "./limits";
import { sameCheckpoint } from "./checkpoint";
import { execute } from "./runApi";
import type { Result } from "./model";
import type { Session } from "./useSession";

export const breakpoints = { "": "End of horizon", trade: "Next fill", reject: "Order rejection", wait: "Service wait",
  close: "Operating close", decide: "Strategy decision", drop: "Price falls ≥10% at settlement" };

export async function seek(session: Session, revision: number, signal: AbortSignal): Promise<Session> {
  const cp = session.result.checkpoint;
  const tip = Math.max(cp.events, session.tip ?? 0);
  if (!Number.isInteger(revision) || revision < 0 || revision > tip) throw new Error("Choose a recorded revision.");
  const offset = Math.max(0, revision - 128);
  const result = await execute({ schema: 1, config: cp.config, max_events: revision, until_ns: session.until,
    trace_skip: offset, trace_limit: 128 }, signal);
  if (result.checkpoint.events !== revision) throw new Error("Replay did not reach the selected revision.");
  if (revision === cp.events && !sameCheckpoint(cp, result.checkpoint)) throw new Error("Checkpoint replay diverged.");
  return { ...session, tip, result, offset };
}

export function continuedSession(session: Session, result: Result, until: string): Session {
  const cp = session.result.checkpoint;
  const count = result.checkpoint.events;
  const unchanged = count === cp.events;
  if (!Number.isSafeInteger(count) || count < cp.events || (unchanged && !sameCheckpoint(cp, result.checkpoint)))
    throw new Error("Checkpoint replay diverged. The displayed result is unchanged.");
  // Native resumes return only new trace rows. No new commits means the
  // previously selected window still describes the verified checkpoint.
  return { ...session, until, offset: unchanged ? session.offset : cp.events,
    result: unchanged ? { ...result, trace: session.result.trace } : result,
    tip: Math.max(count, until === session.until ? (session.tip ?? cp.events) : cp.events) };
}

export async function advanceFrame(session: Session, until: string, speed: number, pause: string, signal: AbortSignal): Promise<Session> {
  const cp = session.result.checkpoint;
  if (BigInt(until) < BigInt(cp.time_ns)) throw new Error("Extend the horizon past the current event.");
  const result = await execute({ schema: 1, resume: cp, until_ns: until, max_events: speed,
    trace_limit: Math.min(speed, runLimits.traceRows), pause_on: pause }, signal);
  return continuedSession(session, result, until);
}

// Pace local requests independently of the deterministic simulation clock.
export function waitFrame(signal: AbortSignal) {
  return new Promise<void>((resolve, reject) => {
    signal.throwIfAborted();
    const timer = window.setTimeout(() => { signal.removeEventListener("abort", abort); resolve(); }, 1150);
    function abort() { window.clearTimeout(timer); reject(signal.reason); }
    signal.addEventListener("abort", abort, { once: true });
  });
}
