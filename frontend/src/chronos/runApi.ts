// Transport and verification belong here so the wire types stay independent of fetch.
import { fetchOptional } from "../api";
import { isCheckpoint, sameCheckpoint, sameConfig } from "./checkpoint";
import { isNanoseconds } from "./config";
import type { Checkpoint, Request, Result } from "./model";

function withinTimeline(request: Request, result: Result) {
  const start = "resume" in request ? request.resume : undefined;
  const { events, time_ns } = result.checkpoint;
  // The budget is incremental on Resume. Times are absolute, and events
  // sharing a timestamp are ordered by the calendar rather than clock ticks.
  const committed = events - (start?.events ?? 0);
  const now = BigInt(time_ns);
  const horizon = BigInt(request.until_ns);
  if (committed < 0 || (request.max_events !== undefined && committed > request.max_events) ||
      now < BigInt(start?.time_ns ?? "1") || now > horizon) return false;

  // replay.cpp reports event_limit exactly when an event is still due.
  const next = result.inspection.next_ns;
  if (next === null) return result.status === "horizon";
  if (!isNanoseconds(next)) return false;
  const scheduled = BigInt(next);
  return scheduled >= now && (scheduled <= horizon) === (result.status === "event_limit");
}

export async function execute(request: Request, signal: AbortSignal) {
  const result = await fetchOptional<Result>("/api/v1/research/chronos/run", {
    method: "POST", body: JSON.stringify(request), signal, cache: "no-store",
  });
  if (!result || result.schema !== 1 || !["horizon", "event_limit"].includes(result.status) ||
      !isCheckpoint(result.checkpoint) ||
      !result.observed?.waiting ||
      (result.observed.rejection_reasons !== undefined && (!result.observed.rejection_reasons || typeof result.observed.rejection_reasons !== "object" || Array.isArray(result.observed.rejection_reasons))) ||
      !result.summary || typeof result.summary !== "object" || Array.isArray(result.summary) || !Array.isArray(result.trace) ||
      !Array.isArray(result.inspection?.actors) || !result.inspection.actors.length ||
      !Array.isArray(result.inspection?.markets) || !Array.isArray(result.inspection?.fills) ||
      !Array.isArray(result.inspection?.orders)) {
    throw new Error("Incomplete Chronos response. Reconnect to a current BASALT server and try again.");
  }
  // The worker preserves the exact input even when a setting has a default.
  // A stale reply must never be labelled with another seed or intervention.
  const requested = "resume" in request ? request.resume.config : request.config;
  if (!sameConfig(requested, result.checkpoint.config))
    throw new Error("Checkpoint verification failed. The returned configuration differs from the request.");
  if (!withinTimeline(request, result))
    throw new Error("Invalid Chronos timeline. Check the returned event count, clock and next event.");
  return result;
}

// Rebuild exactly this revision. A trace window, actor path or lookup changes
// the extra data the worker collects, never the state it must reproduce.
type ReplayOptions = Pick<Request, "trace_skip" | "trace_limit" | "track_actor" | "lookup">;
export async function replayCheckpoint(cp: Checkpoint, until: string, options: ReplayOptions, signal: AbortSignal) {
  const result = await execute({ ...options, schema: 1, config: cp.config, until_ns: until, max_events: cp.events }, signal);
  if (!sameCheckpoint(cp, result.checkpoint))
    throw new Error("Trace replay diverged. The displayed result is unchanged.");
  return result;
}
