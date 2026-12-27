import { useEffect, useRef, useState } from "react";
import { ApiError } from "../api";
import { execute, type Result, type Request } from "./model";
import { buildPlan, controls, edit, preset, type Draft } from "./plan";
import { continuedSession } from "./timeline";

export interface Session {
  tip?: number;
  parent?: string;
  result: Result;
  offset: number;
  until: string;
}

export function useSession() {
  const [draft, setDraft] = useState<Draft>(() => preset("race"));
  const [session, setSession] = useState<Session>();
  const [baseline, pin] = useState<Session>();
  const [edited, setEdited] = useState(false);
  const [pending, setPending] = useState("");
  const [error, warn] = useState("");
  const [notice, inform] = useState("");
  const current = useRef<AbortController | null>(null);

  useEffect(() => () => { current.current?.abort(); current.current = null; }, []);

  function change(patch: Partial<Draft>) {
    if (session && ("world" in patch || "defaults" in patch || "profiles" in patch || "commands" in patch))
      setEdited(true);
    setDraft(old => ({ ...old, ...patch }));
    warn("");
    inform("");
  }

  function restoreSettings() {
    if (!session) return;
    try {
      const { world, defaults, profiles, commands } = edit({
        schema: 1, config: session.result.checkpoint.config, until_ns: session.until,
      });
      setDraft(old => ({ ...old, world, defaults, profiles, commands }));
      setEdited(false);
      warn("");
      inform("Restored the experiment settings. Horizon, budget and trace controls are unchanged.");
    } catch (e) {
      warn(e instanceof Error ? e.message : "Could not restore checkpoint settings.");
    }
  }

  function openCheckpoint(next: Draft, verified: Session) {
    setDraft(next);
    setEdited(false);
    setSession(verified);
  }

  function stop() {
    current.current?.abort();
    current.current = null;
    setPending("");
    inform("Stopped. The last completed result is retained.");
  }

  async function work(label: string, task: (signal: AbortSignal) => Promise<() => void>) {
    if (current.current) return;
    const controller = new AbortController();
    current.current = controller;
    setPending(label);
    warn("");
    inform("");
    try {
      const publish = await task(controller.signal);
      if (!controller.signal.aborted) publish();
    } catch (e) {
      if (controller.signal.aborted) return;
      if (e instanceof ApiError && e.status !== 404) warn(e.message);
      else if (e instanceof TypeError || e instanceof ApiError)
        warn("Chronos is unavailable. Start the updated local BASALT server and retry.");
      else warn(e instanceof Error ? e.message : "Unable to complete this operation.");
    } finally {
      if (current.current === controller) {
        current.current = null;
        setPending("");
      }
    }
  }

  function run(resume = false, step = false) {
    return work(resume ? "Replaying checkpoint and advancing…" : "Running native simulation…", async signal => {
      const checkpoint = resume ? session?.result.checkpoint : undefined;
      const request: Request = checkpoint ? { ...controls(draft), resume: checkpoint } : buildPlan(draft);
      const next = checkpoint && session?.result.inspection.next_ns;
      if (step) {
        request.max_events = 1;
        if (next && BigInt(request.until_ns) < BigInt(next)) request.until_ns = next;
      }
      if (checkpoint && BigInt(request.until_ns) < BigInt(checkpoint.time_ns))
        throw new Error("Choose a horizon at or after the checkpoint time.");
      let result = await execute(request, signal);
      // Before the first checkpoint, only the native calendar knows the next
      // event time. Keep an empty prefix private until the step commits.
      const first = result.inspection.next_ns;
      if (step && !checkpoint && result.checkpoint.events === 0 && first && BigInt(first) > BigInt(request.until_ns)) {
        signal.throwIfAborted();
        request.until_ns = first;
        result = await execute({ schema:1, resume:result.checkpoint, until_ns:first,
          max_events:1, trace_limit:request.trace_limit }, signal);
      }
      const nextSession = session && checkpoint ? continuedSession(session, result, request.until_ns)
        : { result, offset: 0, until: request.until_ns };
      return () => {
        if (step && request.until_ns !== draft.until) change({ until: request.until_ns });
        if (!checkpoint) setEdited(false);
        setSession(nextSession);
        if (checkpoint && checkpoint.events === result.checkpoint.events)
          inform("No event was due. Extend the horizon to the next event.");
        else inform("Committed " + result.checkpoint.events.toLocaleString() + " events.");
      };
    });
  }

  function windowAt(offset: number) {
    if (!session) return;
    return work("Replaying trace window…", async signal => {
      const cp = session.result.checkpoint;
      const response = await execute({ schema: 1, config: cp.config, until_ns: session.until,
        max_events: cp.events, trace_skip: offset, trace_limit: controls(draft).trace_limit || 256 }, signal);
      if (response.checkpoint.sha256 !== cp.sha256) throw new Error("Trace replay diverged. The displayed result is unchanged.");
      return () => setSession({ ...session, offset, result: { ...session.result, trace: response.trace } });
    });
  }

  return { draft, change, session, baseline, pin, openCheckpoint, edited, restoreSettings, display: setSession,
    pending, error, notice, work, warn, inform, stop, run, windowAt };
}

export type Controller = ReturnType<typeof useSession>;
