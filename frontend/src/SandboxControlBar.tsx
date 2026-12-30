import { useCallback, useEffect, useRef, useState } from "react";
import { ApiError, fetchOptional } from "./api";
import { fetchSandbox, isTransientSandboxReadError } from "./sandboxApi";
import { useSandboxPolling } from "./useSandboxPolling";
import { SANDBOX_CHANGED, SANDBOX_INSTANCE_CHANGED, SANDBOX_STATUS_CHANGED, SANDBOX_STATUS_UNAVAILABLE, sandboxScope, validSandboxInstance, validSandboxRoute, validPacingGeneration, type SandboxStatusChange } from "./sandboxSignals";
import { validSandboxNanoseconds, type SandboxNanoseconds } from "./sandboxTime";
import { matchesSandboxTarget, sandboxTargetPath, useSandboxSelection } from "./SandboxWorldSelection";

type WorldStatus = { environment: string; world_id: string; world_route_id?: string; instance_id?: string; pacing_generation?: string; scenario_name: string; seed: string;
  virtual_time_ns: SandboxNanoseconds; revision: number; durable: boolean; storage_uncertain?: boolean; clock_mode: "RUNNING" | "PAUSED";
  lifecycle_state?: "RUNNING" | "PAUSED" | "PAUSED_ERROR" | "RECOVERY_REQUIRED";
  speed: number; participant_count?: number; instrument_count?: number; accepted_order_count?: number; accepted_order_capacity?: number;
  journal_entry_count?: number; journal_entry_capacity?: number; command_capacity?: number; checkpoint_export_supported?: boolean;
  checkpoint_compaction_supported?: boolean; automatic_checkpoint_rollover_supported?: boolean; conditional_step_supported?: boolean;
  pacing_error: string; pacing_error_message?: string; observed_speed_milli?: number | null; controls: string[] };
const activePath = "/api/v1/sandbox/active";
const format = new Intl.NumberFormat();

function count(value: number | undefined) {
  return value === undefined ? "Unavailable" : format.format(value);
}

function capacity(used: number | undefined, limit: number | undefined) {
  return used === undefined || limit === undefined ? "Unavailable" : `${format.format(used)} / ${format.format(limit)}`;
}

function capability(value: boolean | undefined) {
  return value === undefined ? "Unavailable" : value ? "Supported" : "Unsupported";
}

function virtualTime(nanoseconds: SandboxNanoseconds): string {
  const seconds = BigInt(nanoseconds) / 1_000_000_000n;
  const day = seconds / 86_400n + 1n;
  const clock = [seconds / 3600n % 24n, seconds / 60n % 60n, seconds % 60n]
    .map(value => String(value).padStart(2, "0")).join(":");
  return `Day ${day} ${clock}`;
}

export function SandboxControlBar({ diagnostics = false }: { diagnostics?: boolean }) {
  const { target } = useSandboxSelection();
  const [status, setStatus] = useState<WorldStatus | null>(null);
  const [speed, setSpeed] = useState("1");
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const [commandError, setCommandError] = useState("");
  const sequence = useRef(0);
  const activeWorld = useRef<string | null>(null);
  const lastRevision = useRef<(SandboxStatusChange & { instance?: string }) | null>(null);
  const commandSequence = useRef(0);
  const busyRef = useRef(false);
  const refresh = useCallback(async (signal?: AbortSignal) => {
    const request = ++sequence.current;
    try {
      const next = target
        ? await fetchSandbox<WorldStatus>(sandboxTargetPath(target) + "/status", target.instanceId, { signal })
        : await fetchOptional<WorldStatus>(activePath + "/status", { signal });
      if (signal?.aborted) return;
      if (!matchesSandboxTarget(target, next.world_id, next.world_route_id, next.instance_id)) throw new Error("Sandbox world changed; refresh before continuing.");
      if (next.environment !== "SANDBOX" || !validSandboxRoute(next.world_id, next.world_route_id) || !validSandboxInstance(next.instance_id) || !validPacingGeneration(next.pacing_generation) || typeof next.seed !== "string" ||
          typeof next.scenario_name !== "string" || !Number.isSafeInteger(next.revision) || next.revision < 0 || !Number.isSafeInteger(next.speed) ||
          !validSandboxNanoseconds(next.virtual_time_ns) ||
          (next.storage_uncertain !== undefined && typeof next.storage_uncertain !== "boolean") ||
          [next.conditional_step_supported, next.checkpoint_export_supported, next.checkpoint_compaction_supported,
            next.automatic_checkpoint_rollover_supported].some(value => value !== undefined && typeof value !== "boolean") ||
          [next.participant_count, next.instrument_count, next.accepted_order_count, next.accepted_order_capacity,
            next.journal_entry_count, next.journal_entry_capacity, next.command_capacity].some(value => value !== undefined && (!Number.isSafeInteger(value) || value < 0)) ||
          (next.accepted_order_count !== undefined && next.accepted_order_capacity !== undefined && next.accepted_order_count > next.accepted_order_capacity) ||
          (next.journal_entry_count !== undefined && next.journal_entry_capacity !== undefined && next.journal_entry_count > next.journal_entry_capacity) ||
          (next.observed_speed_milli != null && (!Number.isSafeInteger(next.observed_speed_milli) || next.observed_speed_milli < 0)) ||
          typeof next.durable !== "boolean" || typeof next.pacing_error !== "string" ||
          (next.pacing_error_message !== undefined && typeof next.pacing_error_message !== "string") ||
          (next.lifecycle_state !== undefined && next.lifecycle_state !== (next.storage_uncertain ? "RECOVERY_REQUIRED" : next.pacing_error ? "PAUSED_ERROR" : next.clock_mode)) ||
          (next.lifecycle_state !== undefined && next.clock_mode === "RUNNING" && (next.storage_uncertain || next.pacing_error !== "")) ||
          !Array.isArray(next.controls) || (next.clock_mode !== "RUNNING" && next.clock_mode !== "PAUSED"))
        throw new Error("Sandbox status cannot be displayed safely.");
      if (request === sequence.current) {
        const scope = sandboxScope(next.world_id, next.instance_id);
        const previous = lastRevision.current;
        if (next.instance_id && previous?.scope === scope && (next.revision < previous.revision || (previous.pacing !== undefined && (next.pacing_generation === undefined || BigInt(next.pacing_generation) < BigInt(previous.pacing))))) return;
        const observation = {
          scope, revision: next.revision, instance: next.instance_id, clock: next.clock_mode,
          pacing: next.pacing_generation ?? (previous?.scope === scope ? previous.pacing : undefined)
        };
        lastRevision.current = observation;
        if (activeWorld.current !== scope) {
          activeWorld.current = scope; ++commandSequence.current;
          busyRef.current = false; setBusy(false); setCommandError(""); setSpeed(String(next.speed));
        }
        setStatus(next); setError("");
        if (previous?.instance && next.instance_id && previous.instance !== next.instance_id)
          window.dispatchEvent(new CustomEvent(SANDBOX_INSTANCE_CHANGED, { detail: previous.instance }));
        if (previous && (previous.scope !== scope || (signal &&
            (previous.clock !== observation.clock || (observation.clock === "PAUSED" &&
              (previous.revision !== observation.revision || previous.pacing !== observation.pacing)))))) {
          window.dispatchEvent(new CustomEvent<SandboxStatusChange>(SANDBOX_STATUS_CHANGED, { detail: observation }));
        }
      }
    } catch (cause) {
      if (!signal?.aborted && request === sequence.current) {
        const scope = activeWorld.current;
        activeWorld.current = null; ++commandSequence.current; busyRef.current = false; setBusy(false); setCommandError("");
        setStatus(null); setError(cause instanceof Error ? cause.message : "Sandbox status unavailable.");
        if (scope !== null && isTransientSandboxReadError(cause)) {
          window.dispatchEvent(new CustomEvent<string>(SANDBOX_STATUS_UNAVAILABLE, { detail: scope }));
        }
      }
    }
  }, [target]);
  useEffect(() => {
    const changed = (event?: Event) => {
      if (target && event instanceof CustomEvent && event.detail?.instanceMismatch) return;
      void refresh();
    };
    void refresh();
    window.addEventListener(SANDBOX_CHANGED, changed);
    return () => { ++sequence.current; ++commandSequence.current; window.removeEventListener(SANDBOX_CHANGED, changed); };
  }, [refresh]);
  useSandboxPolling(refresh);
  useEffect(() => { if (status) setSpeed(String(status.speed)); }, [status?.speed]);
  async function command(action: "play" | "pause" | "step") {
    if (busyRef.current) return;
    const worldId = activeWorld.current, request = ++commandSequence.current;
    busyRef.current = true;
    setBusy(true); setCommandError("");
    try {
      if (!status) throw new Error("Sandbox status unavailable.");
      const body = action === "play" ? { speed: Number(speed) } : action === "step" && status.conditional_step_supported ? { expected_revision: status.revision } : {};
      const result = await fetchSandbox<{ advanced_ns?: unknown }>(`/api/v1/sandbox/worlds/${encodeURIComponent(status.world_route_id ?? status.world_id)}/${action}`, status.instance_id, { method: "POST", body: JSON.stringify(body) });
      if (request !== commandSequence.current || worldId !== activeWorld.current) return;
      if (action === "step" && result?.advanced_ns !== 1_000_000_000) throw new Error("Step response could not be verified.");
      window.dispatchEvent(new Event(SANDBOX_CHANGED));
    } catch (cause) { if (request === commandSequence.current && worldId === activeWorld.current) {
      if (cause instanceof ApiError && cause.code === "REVISION_MISMATCH") {
        setCommandError("The world changed before the step. Review the refreshed state before advancing again.");
        window.dispatchEvent(new Event(SANDBOX_CHANGED));
      } else if (action === "step" && (!(cause instanceof ApiError) || cause.status < 400 || cause.status === 408 || cause.status >= 500)) {
        setCommandError("The step outcome is unknown. Review the refreshed world before advancing again.");
        window.dispatchEvent(new Event(SANDBOX_CHANGED));
      } else setCommandError(cause instanceof Error ? cause.message : "Sandbox command failed.");
    } }
    finally { if (request === commandSequence.current && worldId === activeWorld.current) { busyRef.current = false; setBusy(false); } }
  }
  return <><section className="sandbox-control-bar" aria-label="Sandbox world controls">
    {!status ? <div role="status">{error || "Loading Sandbox status…"} {error && <button className="text-button" onClick={() => void refresh()}>Retry</button>}</div> : <>
      <div className="sandbox-control-meta">
        <strong>{virtualTime(status.virtual_time_ns)}</strong>
        <span className="clock-state" data-running={status.clock_mode === "RUNNING"}>{status.storage_uncertain ? "Recovery required" : status.pacing_error ? "Paused after playback error" : status.clock_mode === "RUNNING" ? `Running at target ${status.speed}×` : "Paused"}</span>
        {status.clock_mode === "RUNNING" && status.observed_speed_milli != null && <span>Observed {(status.observed_speed_milli / 1000).toFixed(2)}× since play</span>}
        <details><summary>World info</summary>
          <div className="world-info">
            <strong>{status.world_id}</strong><span>Seed {status.seed}</span><span>Scenario {status.scenario_name}</span>
            <span>Participants {status.participant_count === undefined ? "unavailable" : format.format(status.participant_count)}</span>
            <span>{status.durable ? "Checkpoint-backed" : "Volatile"}</span>
          </div>
        </details>
      </div>
      <div className="sandbox-control-actions">
        {status.controls.includes("PLAY") && <><label>Speed <select value={speed} onChange={event => setSpeed(event.target.value)} disabled={busy || status.storage_uncertain}><option value="1">1×</option><option value="10">10×</option><option value="100">100×</option></select></label><button className={status.clock_mode === "RUNNING" ? "subtle-button" : "primary-button"} disabled={busy || status.storage_uncertain} onClick={() => void command("play")}><span aria-hidden="true">▶</span> Play</button></>}
        {status.controls.includes("PAUSE") && <button className={status.clock_mode === "RUNNING" ? "primary-button" : "subtle-button"} disabled={busy || status.clock_mode !== "RUNNING"} onClick={() => void command("pause")}>Pause</button>}
        {status.controls.includes("STEP") && <button className="subtle-button" disabled={busy || status.storage_uncertain || status.clock_mode === "RUNNING"} aria-label="Advance one second" title="Advance one second" onClick={() => void command("step")}>+1 sec</button>}
      </div>
      {status.storage_uncertain && <div role="alert">Checkpoint durability could not be confirmed. Reopen the Sandbox before advancing the world or submitting orders.</div>}
      {(commandError || (status.pacing_error && !status.storage_uncertain)) && <div role="alert">{commandError || `Automatic pacing stopped: ${status.pacing_error_message || status.pacing_error}`}</div>}
    </>}
  </section>{diagnostics && <section className="panel sandbox-runtime-diagnostics" aria-labelledby="sandbox-runtime-title">
    <h2 id="sandbox-runtime-title">Sandbox runtime</h2>
    {!status ? <p>{error ? "World diagnostics unavailable. Retry the status read above." : "Loading world diagnostics…"}</p> : <>
      <p>Local synthetic world · Revision {format.format(status.revision)}</p>
      <dl className="sandbox-runtime-facts">
        <div><dt>Instruments</dt><dd>{count(status.instrument_count)}</dd></div>
        <div><dt>Accepted order receipts</dt><dd>{capacity(status.accepted_order_count, status.accepted_order_capacity)}</dd></div>
        <div><dt>Journal entries</dt><dd>{capacity(status.journal_entry_count, status.journal_entry_capacity)}</dd></div>
        <div><dt>Current journal revision ceiling</dt><dd>{count(status.command_capacity)}</dd></div>
        <div><dt>Storage</dt><dd>{status.storage_uncertain ? "Recovery required" : status.durable ? "Checkpoint-backed" : "Volatile"}</dd></div>
        <div><dt>Checkpoint export</dt><dd>{capability(status.checkpoint_export_supported)}</dd></div>
        <div><dt>Manual compaction</dt><dd>{capability(status.checkpoint_compaction_supported)}</dd></div>
        <div><dt>Automatic journal rollover</dt><dd>{capability(status.automatic_checkpoint_rollover_supported)}</dd></div>
        <div><dt>Revision-checked stepping</dt><dd>{capability(status.conditional_step_supported)}</dd></div>
      </dl>
    </>}
  </section>}</>;
}
