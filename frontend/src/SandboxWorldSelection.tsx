import { createContext, useContext, useEffect, useMemo, useRef, useState, type FormEvent, type ReactNode } from "react";
import { ApiError, fetchOptional } from "./api";
import { fetchSandbox } from "./sandboxApi";
import { SANDBOX_INSTANCE_CHANGED, validSandboxInstance, validSandboxRoute } from "./sandboxSignals";

export type SandboxTarget = { worldId: string; routeId: string; instanceId: string };
type Selection = { target: SandboxTarget | null; select: (target: SandboxTarget | null) => void };
const Context = createContext<Selection>({ target: null, select: () => {} });
export const useSandboxSelection = () => useContext(Context);
export function SandboxWorldProvider({ children }: { children: ReactNode }) {
  const [target, select] = useState<SandboxTarget | null>(null);
  useEffect(() => {
    const invalidate = (event: Event) => {
      if (!(event instanceof CustomEvent) || typeof event.detail !== "string") return;
      select(current => current?.instanceId === event.detail ? null : current);
    };
    window.addEventListener(SANDBOX_INSTANCE_CHANGED, invalidate);
    return () => window.removeEventListener(SANDBOX_INSTANCE_CHANGED, invalidate);
  }, []);
  const value = useMemo(() => ({ target, select }), [target]);
  return <Context.Provider value={value}>{children}</Context.Provider>;
}
export const sandboxTargetPath = (target: SandboxTarget | null) => target ? `/api/v1/sandbox/worlds/${encodeURIComponent(target.routeId)}` : "/api/v1/sandbox/active";
export const matchesSandboxTarget = (target: SandboxTarget | null, worldId: string, routeId?: string, instanceId?: string) =>
  !target || (worldId === target.worldId && (routeId ?? worldId) === target.routeId && instanceId === target.instanceId);

type Entry = { world_id: string; world_route_id: string; durable: boolean; default: boolean };
type ArchiveMetadata = { world_id: string; revision: string; checkpoint_sha256: string | null };
type Registry = { environment: string; instance_id: string; durable_world_creation_supported?: boolean; genesis_import_supported?: boolean; genesis_chunk_import_supported?: boolean; genesis_transfer_id_supported?: boolean; scenario_presets?: string[]; scenario_seed_supported?: boolean; scenario_warmup_supported?: boolean; archived_checkpoint_export_supported?: boolean; world_registry_uncertain?: boolean; worlds: Entry[]; archived_worlds?: string[]; legacy_archived_worlds?: string[]; archived_world_metadata?: ArchiveMetadata[] };

export function SandboxWorldSelector() {
  const { target, select } = useSandboxSelection();
  const [registry, setRegistry] = useState<Registry | null>(null);
  const [error, setError] = useState("");
  const [creating, setCreating] = useState(false);
  const [creationError, setCreationError] = useState("");
  const [confirmDelete, setConfirmDelete] = useState(false);
  const [deleting, setDeleting] = useState(false);
  const [restoring, setRestoring] = useState(false);
  const [restoreError, setRestoreError] = useState("");
  const [deletionError, setDeletionError] = useState("");
  const [storage, setStorage] = useState<"VOLATILE" | "DURABLE">("VOLATILE");
  const [creationMode, setCreationMode] = useState<"SIMPLE" | "GENESIS" | "SCENARIO">("SIMPLE");
  const [scenario, setScenario] = useState("normal");
  const [scenarioSeed, setScenarioSeed] = useState("42");
  const [warmup, setWarmup] = useState("20");
  const [genesisFile, setGenesisFile] = useState<File | null>(null);
  const [uploadProgress, setUploadProgress] = useState("");
  const [uploading, setUploading] = useState(false);
  const [suffix, setSuffix] = useState("");
  const [cash, setCash] = useState("1000");
  const [assets, setAssets] = useState("10");
  const [currency, setCurrency] = useState("BSC");
  const [symbol, setSymbol] = useState("ORE");
  const [tick, setTick] = useState("1");
  const sequence = useRef(0);
  const instance = useRef<string | null>(null);
  const creationSequence = useRef(0);
  const deletionSequence = useRef(0);
  const restoreSequence = useRef(0);
  const actionBusyRef = useRef(false);
  const uploadController = useRef<AbortController | null>(null);
  const uploadCancelled = useRef(false);
  const currentTarget = useRef(target);
  currentTarget.current = target;

  async function refresh() {
    const request = ++sequence.current;
    try {
      const result = await fetchOptional<Registry>("/api/v1/sandbox/worlds");
      if (!result || result.environment !== "SANDBOX" || typeof result.instance_id !== "string" || !validSandboxInstance(result.instance_id) ||
          (result.durable_world_creation_supported !== undefined && typeof result.durable_world_creation_supported !== "boolean") ||
          (result.genesis_import_supported !== undefined && typeof result.genesis_import_supported !== "boolean") ||
          (result.genesis_chunk_import_supported !== undefined && typeof result.genesis_chunk_import_supported !== "boolean") ||
          (result.genesis_transfer_id_supported !== undefined && typeof result.genesis_transfer_id_supported !== "boolean") ||
          (result.scenario_seed_supported !== undefined && typeof result.scenario_seed_supported !== "boolean") ||
          (result.scenario_warmup_supported !== undefined && typeof result.scenario_warmup_supported !== "boolean") ||
          (result.archived_checkpoint_export_supported !== undefined && typeof result.archived_checkpoint_export_supported !== "boolean") ||
          (result.scenario_presets !== undefined && (!Array.isArray(result.scenario_presets) || result.scenario_presets.length > 20 ||
            !result.scenario_presets.every(name => typeof name === "string" && /^[a-z0-9-]{1,32}$/.test(name)) || new Set(result.scenario_presets).size !== result.scenario_presets.length)) ||
          (result.world_registry_uncertain !== undefined && typeof result.world_registry_uncertain !== "boolean") ||
          !Array.isArray(result.worlds) || result.worlds.length > 9 || result.worlds.filter(item => item?.default === true).length !== 1 ||
          !result.worlds.every(item => item && typeof item.world_id === "string" && validSandboxRoute(item.world_id, item.world_route_id) &&
            typeof item.durable === "boolean" && typeof item.default === "boolean" && (item.default || (item.world_id === item.world_route_id &&
              (item.durable ? /^d-[0-9a-f]{32}-[A-Za-z0-9_-]+$/.test(item.world_id) : item.world_id.startsWith(`v-${result.instance_id}-`))))) ||
          new Set(result.worlds.map(item => item.world_route_id)).size !== result.worlds.length ||
          (result.archived_worlds !== undefined && (!Array.isArray(result.archived_worlds) || result.archived_worlds.length > 1024 ||
            !result.archived_worlds.every(id => typeof id === "string" && /^d-[0-9a-f]{32}-[A-Za-z0-9_-]+$/.test(id) && id.length <= 128 && !result.worlds.some(item => item.world_route_id === id)) ||
            new Set(result.archived_worlds).size !== result.archived_worlds.length)) ||
          (result.legacy_archived_worlds !== undefined && (!Array.isArray(result.legacy_archived_worlds) ||
            !result.legacy_archived_worlds.every(id => typeof id === "string" && result.archived_worlds?.includes(id)) ||
            new Set(result.legacy_archived_worlds).size !== result.legacy_archived_worlds.length)) ||
          (result.archived_world_metadata !== undefined && (!Array.isArray(result.archived_world_metadata) ||
            result.archived_world_metadata.length !== result.archived_worlds?.length ||
            !result.archived_world_metadata.every(item => item && typeof item.world_id === "string" && result.archived_worlds?.includes(item.world_id) &&
              typeof item.revision === "string" && /^(0|[1-9]\d{0,19})$/.test(item.revision) && BigInt(item.revision) <= 18_446_744_073_709_551_615n &&
              (item.checkpoint_sha256 === null || (typeof item.checkpoint_sha256 === "string" && /^[0-9a-f]{64}$/.test(item.checkpoint_sha256))) &&
              (result.legacy_archived_worlds === undefined || result.legacy_archived_worlds.includes(item.world_id) === (item.checkpoint_sha256 === null))) ||
            new Set(result.archived_world_metadata.map(item => item.world_id)).size !== result.archived_world_metadata.length)))
        throw new Error("Sandbox world list cannot be displayed safely.");
      if (request !== sequence.current) return;
      if (instance.current !== null && instance.current !== result.instance_id) {
        ++creationSequence.current;
        ++deletionSequence.current;
        ++restoreSequence.current;
        uploadController.current?.abort();
        uploadController.current = null;
        actionBusyRef.current = false;
        currentTarget.current = null;
        setUploading(false); setUploadProgress(""); setCreating(false); setCreationError("");
        setDeleting(false); setDeletionError(""); setConfirmDelete(false);
        setRestoring(false); setRestoreError("");
        select(null);
      }
      instance.current = result.instance_id;
      setRegistry(result); setError("");
      if (!result.durable_world_creation_supported) setStorage("VOLATILE");
      if (!result.genesis_import_supported) setCreationMode(previous => previous === "GENESIS" ? "SIMPLE" : previous);
      if (!result.scenario_presets?.length) setCreationMode(previous => previous === "SCENARIO" ? "SIMPLE" : previous);
      if (result.scenario_presets?.length) setScenario(previous => result.scenario_presets!.includes(previous) ? previous : result.scenario_presets![0]);
      const selected = currentTarget.current;
      if (selected && (selected.instanceId !== result.instance_id || !result.worlds.some(item => item.world_id === selected.worldId && item.world_route_id === selected.routeId))) select(null);
    } catch (cause) {
      if (request === sequence.current) { setRegistry(null); setError(cause instanceof ApiError && cause.status === 404 ? "World selection is unavailable on this server." : cause instanceof Error ? cause.message : "World list unavailable."); }
    }
  }
  useEffect(() => {
    const changed = () => void refresh();
    void refresh();
    window.addEventListener(SANDBOX_INSTANCE_CHANGED, changed);
    return () => { ++sequence.current; ++creationSequence.current; ++deletionSequence.current; ++restoreSequence.current; uploadController.current?.abort(); window.removeEventListener(SANDBOX_INSTANCE_CHANGED, changed); };
  }, []);

  useEffect(() => { setConfirmDelete(false); }, [target?.routeId, target?.instanceId]);

  async function removeWorld() {
    if (!target || actionBusyRef.current || deleting || creating || restoring || !registry?.worlds.some(item => item.world_route_id === target.routeId && !item.default)) return;
    const durable = registry.worlds.some(item => item.world_route_id === target.routeId && item.durable);
    if (durable && registry.world_registry_uncertain) { setDeletionError("Restart the server before changing durable worlds."); return; }
    const selected = target, request = ++deletionSequence.current;
    actionBusyRef.current = true;
    setDeleting(true); setDeletionError("");
    try {
      const result = await fetchSandbox<{ world_id: string; deleted: boolean; archived?: boolean }>(sandboxTargetPath(selected), selected.instanceId, { method: "DELETE", body: "{}" });
      if (!result || result.world_id !== selected.worldId || result.deleted !== true || (durable && result.archived !== true)) throw new Error("Unverified deletion response");
      if (request !== deletionSequence.current) return;
      if (currentTarget.current?.routeId === selected.routeId && currentTarget.current?.instanceId === selected.instanceId) {
        currentTarget.current = null;
        select(null);
      }
      setConfirmDelete(false);
      void refresh();
    } catch (cause) {
      if (request === deletionSequence.current) {
        setDeletionError(cause instanceof ApiError && cause.status >= 400 && cause.status < 500 && cause.status !== 408
          ? cause.message : "World removal outcome is unknown. Refresh the world list before trying again.");
        setConfirmDelete(false);
        void refresh();
      }
    } finally { if (request === deletionSequence.current) { actionBusyRef.current = false; setDeleting(false); } }
  }

  async function restoreWorld(id: string) {
    if (!registry?.archived_worlds?.includes(id) || registry.world_registry_uncertain || actionBusyRef.current || creating || deleting || restoring) return;
    const currentInstance = registry.instance_id, request = ++restoreSequence.current;
    actionBusyRef.current = true;
    setRestoring(true); setRestoreError("");
    try {
      const result = await fetchSandbox<{ world_id: string; world_route_id: string; instance_id: string; restored: boolean }>(
        `/api/v1/sandbox/worlds/${encodeURIComponent(id)}/restore`, currentInstance, { method: "POST", body: "{}" });
      if (!result || result.world_id !== id || result.world_route_id !== id || result.instance_id !== currentInstance || result.restored !== true)
        throw new Error("Unverified restore response");
      if (request !== restoreSequence.current || instance.current !== currentInstance) return;
      ++sequence.current;
      const selected = { worldId: id, routeId: id, instanceId: currentInstance };
      currentTarget.current = selected; select(selected); void refresh();
    } catch (cause) {
      if (request === restoreSequence.current) {
        setRestoreError(cause instanceof ApiError && cause.status >= 400 && cause.status < 500 && cause.status !== 408 ? cause.message : "Restore outcome is unknown. Restart the server and review the world list before retrying.");
        void refresh();
      }
    } finally { if (request === restoreSequence.current) { actionBusyRef.current = false; setRestoring(false); } }
  }

  async function create(event: FormEvent) {
    event.preventDefault();
    if (!registry || actionBusyRef.current || creating || deleting || restoring || (storage === "DURABLE" && (!registry.durable_world_creation_supported || registry.world_registry_uncertain))) return;
    const positive = (value: string, max: bigint) => /^[1-9]\d{0,19}$/.test(value) && BigInt(value) <= max;
    const maxCash = 9_223_372_036_854_775_807n, maxAssets = 18_446_744_073_709_551_615n, maxTick = 1_000_000_000_000n;
    if (!/^[A-Za-z0-9_-]{1,32}$/.test(suffix) || (creationMode === "SIMPLE" && (!/^[A-Za-z0-9]{1,12}$/.test(currency) || !/^[A-Za-z0-9]{1,12}$/.test(symbol) ||
        !positive(cash, maxCash) || !positive(assets, maxAssets)))) { setCreationError("Use a URL-safe name, short alphanumeric symbols and positive whole numbers within the supported ranges."); return; }
    if (creationMode === "SIMPLE" && !positive(tick, maxTick)) { setCreationError("Price increment must be a positive whole number no greater than 1,000,000,000,000 minor units."); return; }
    const maxGenesisBytes = registry.genesis_chunk_import_supported ? 4 * 1024 * 1024 : 60_000;
    if (creationMode === "GENESIS" && (!registry.genesis_import_supported || !genesisFile || genesisFile.size === 0 || genesisFile.size > maxGenesisBytes)) {
      setCreationError(`Select a nonempty genesis JSON file no larger than ${maxGenesisBytes.toLocaleString()} bytes.`); return;
    }
    if (creationMode === "SCENARIO" && !registry.scenario_presets?.includes(scenario)) { setCreationError("Select an available scenario."); return; }
    if (creationMode === "SCENARIO" && registry.scenario_seed_supported && (!/^(0|[1-9]\d{0,19})$/.test(scenarioSeed) || BigInt(scenarioSeed) > 18_446_744_073_709_551_615n)) {
      setCreationError("Scenario seed must be an unsigned 64-bit whole number."); return;
    }
    if (creationMode === "SCENARIO" && registry.scenario_warmup_supported && (!/^(0|[1-9]\d{0,2})$/.test(warmup) || Number(warmup) > 200)) {
      setCreationError("Warm-up steps must be a whole number from 0 through 200."); return;
    }
    const currentInstance = registry.instance_id, request = ++creationSequence.current;
    const worldId = `${storage === "DURABLE" ? "d" : "v"}-${currentInstance}-${suffix}`;
    actionBusyRef.current = true;
    setCreating(true); setCreationError(""); setUploadProgress(""); uploadCancelled.current = false;
    let uploadHash = "", uploadTransfer = "", creationStarted = false, confirmed = false;
    try {
      // These validated decimal tokens may exceed JavaScript's exact number range.
      // Embed them directly so issuance and allocations arrive at the server unchanged.
      let body = `{"storage":${JSON.stringify(storage)},"genesis":{"version":1,"world_id":${JSON.stringify(worldId)},"seed":42,"start_time_ns":1,"currency":${JSON.stringify(currency)},"currency_decimals":2,"issued_cash":${cash},"instrument_id":1,"asset_symbol":${JSON.stringify(symbol)},"tick_size":${tick},"issued_assets":${assets},"allocations":[[1,${cash},0],[2,0,${assets}]]}}`;
      if (creationMode === "SCENARIO") body = JSON.stringify({ storage, name: suffix, scenario, ...(registry.scenario_seed_supported ? { seed: scenarioSeed } : {}), ...(registry.scenario_warmup_supported ? { warmup_steps: Number(warmup) } : {}) });
      if (creationMode === "GENESIS" && genesisFile) {
        if (genesisFile.size <= 60_000) {
          const raw = await genesisFile.text();
          if (request !== creationSequence.current || instance.current !== currentInstance) return;
          if (new TextEncoder().encode(raw).length > 60_000) throw new Error("Genesis JSON exceeds 60,000 bytes after decoding.");
          // Preserve full-width integer tokens exactly; the server validates the JSON
          // and replaces only its world_id after checking the requested name.
          body = `{"storage":${JSON.stringify(storage)},"name":${JSON.stringify(suffix)},"genesis":${raw}}`;
        } else {
          if (!globalThis.crypto?.subtle) throw new Error("SHA-256 is unavailable in this browser.");
          const controller = new AbortController();
          uploadController.current = controller; setUploading(true);
          const bytes = new Uint8Array(await genesisFile.arrayBuffer());
          if (bytes.length !== genesisFile.size || bytes.length > maxGenesisBytes) throw new Error("The genesis file size could not be verified.");
          const digest = await crypto.subtle.digest("SHA-256", bytes);
          uploadHash = Array.from(new Uint8Array(digest), byte => byte.toString(16).padStart(2, "0")).join("");
          if (registry.genesis_transfer_id_supported) uploadTransfer = Array.from(crypto.getRandomValues(new Uint8Array(16)), byte => byte.toString(16).padStart(2, "0")).join("");
          for (let offset = 0; offset < bytes.length; offset += 16384) {
            if (uploadCancelled.current) throw new Error("Genesis upload cancelled.");
            if (request !== creationSequence.current || instance.current !== currentInstance) return;
            const chunk = bytes.subarray(offset, Math.min(offset + 16384, bytes.length));
            const hex = Array.from(chunk, byte => byte.toString(16).padStart(2, "0")).join("");
            const progress = await fetchSandbox<{ received: number; complete: boolean }>("/api/v1/sandbox/worlds/genesis-import/chunk", currentInstance,
              { method: "POST", signal: controller.signal, body: JSON.stringify({ sha256: uploadHash, total: bytes.length, offset, hex, ...(uploadTransfer ? { transfer_id: uploadTransfer } : {}) }) });
            if (!progress || progress.received !== offset + chunk.length || progress.complete !== (progress.received === bytes.length))
              throw new Error("The server returned an invalid upload response.");
            if (request === creationSequence.current) setUploadProgress(`Uploaded ${progress.received.toLocaleString()} of ${bytes.length.toLocaleString()} bytes.`);
          }
          if (uploadCancelled.current) throw new Error("Genesis upload cancelled.");
          uploadController.current = null; setUploading(false);
          body = JSON.stringify({ storage, name: suffix, genesis_upload_sha256: uploadHash, ...(uploadTransfer ? { genesis_transfer_id: uploadTransfer } : {}) });
        }
      }
      if (request !== creationSequence.current || instance.current !== currentInstance) return;
      creationStarted = true;
      const result = await fetchSandbox<{ world_id: string; world_route_id: string; instance_id: string; durable: boolean; revision: number; warmup_steps?: number }>(
        "/api/v1/sandbox/worlds", currentInstance, { method: "POST", body });
      const expectedWarmup = creationMode === "SCENARIO" && registry.scenario_warmup_supported ? Number(warmup) : 0;
      if (!result || result.world_id !== worldId || result.world_route_id !== worldId || result.instance_id !== currentInstance || result.durable !== (storage === "DURABLE") || result.revision !== expectedWarmup ||
          (registry.scenario_warmup_supported && result.warmup_steps !== expectedWarmup))
        throw new Error("World creation response could not be verified. Refresh the world list before trying again.");
      if (request !== creationSequence.current || instance.current !== currentInstance) return;
      confirmed = true;
      ++sequence.current;
      const selected = { worldId, routeId: worldId, instanceId: currentInstance };
      currentTarget.current = selected;
      select(selected);
      setSuffix("");
      void refresh();
    } catch (cause) {
      if (request === creationSequence.current) {
        setCreationError(!creationStarted ? (uploadCancelled.current ? "Genesis upload cancelled." : cause instanceof Error ? cause.message : "Genesis upload failed.") : cause instanceof ApiError && cause.status >= 400 && cause.status < 500 && cause.status !== 408 ? cause.message :
          storage === "DURABLE" ? "World creation outcome is unknown. It may still be initializing; refresh the list and restart the server before trying again." : "World creation outcome is unknown. It may still be initializing; refresh the world list before trying again.");
        if (creationStarted) void refresh();
      }
    } finally {
      if (uploadHash && !confirmed) {
        try { await fetchSandbox("/api/v1/sandbox/worlds/genesis-import/cancel", currentInstance, { method: "POST", body: JSON.stringify({ sha256: uploadHash, ...(uploadTransfer ? { transfer_id: uploadTransfer } : {}) }) }); } catch { /* The bounded upload expires automatically. */ }
      }
      if (request === creationSequence.current) { actionBusyRef.current = false; uploadController.current = null; setUploading(false); setCreating(false); setUploadProgress(""); }
    }
  }
  return <section className="sandbox-world-selector" aria-label="Sandbox world selection">
    {registry ? <>
      {registry.world_registry_uncertain && <p role="alert">Durable world registry changes are unavailable until the server is restarted.</p>}
      <label>World <select value={target?.routeId ?? ""} disabled={creating || deleting || restoring} onChange={event => {
        const entry = registry.worlds.find(item => item.world_route_id === event.target.value);
        setDeletionError("");
        select(!entry || entry.default ? null : { worldId: entry.world_id, routeId: entry.world_route_id, instanceId: registry.instance_id });
      }}><option value="">Default world</option>{registry.worlds.filter(item => !item.default).map(item => <option key={item.world_route_id} value={item.world_route_id}>{item.world_id} · {item.durable ? "checkpoint-backed" : "volatile"}</option>)}</select></label>{" "}
      <button className="subtle-button" disabled={creating || deleting || restoring} onClick={() => void refresh()}>Refresh worlds</button>
      {target && registry.worlds.some(item => item.world_route_id === target.routeId && !item.default) && (confirmDelete ? <span>{registry.worlds.some(item => item.world_route_id === target.routeId && item.durable) ? `Archive ${target.worldId}? Its checkpoint remains on disk.` : `Remove ${target.worldId} and its simulated state?`} <button className="subtle-button" disabled={deleting} onClick={() => void removeWorld()}>{deleting ? "Removing…" : "Confirm removal"}</button>{" "}<button className="subtle-button" disabled={deleting} onClick={() => setConfirmDelete(false)}>Keep world</button></span> : <button className="subtle-button" disabled={creating || deleting || restoring} onClick={() => setConfirmDelete(true)}>Remove selected world</button>)}
      {deletionError && <p role="alert">{deletionError}</p>}
      <details><summary>Create a world</summary><p>Volatile worlds disappear when the server stops.</p>
        <form className="ticket-form sandbox-ticket" onSubmit={event => void create(event)}>
          {registry.durable_world_creation_supported && <label>Storage<select disabled={creating || deleting || restoring} value={storage} onChange={event => setStorage(event.target.value === "DURABLE" ? "DURABLE" : "VOLATILE")}><option value="VOLATILE">Volatile</option><option value="DURABLE">Checkpoint-backed</option></select></label>}
          <label>World name<input disabled={creating || deleting || restoring} value={suffix} onChange={event => setSuffix(event.target.value)} maxLength={32} required /></label>
          {(registry.genesis_import_supported || !!registry.scenario_presets?.length) && <label>Configuration<select disabled={creating || deleting || restoring} value={creationMode} onChange={event => setCreationMode(event.target.value === "GENESIS" ? "GENESIS" : event.target.value === "SCENARIO" ? "SCENARIO" : "SIMPLE")}><option value="SIMPLE">Two-participant economy</option>{registry.genesis_import_supported && <option value="GENESIS">Genesis JSON file</option>}{!!registry.scenario_presets?.length && <option value="SCENARIO">Scenario preset</option>}</select></label>}
          {creationMode === "GENESIS" ? <><label>Genesis JSON<input disabled={creating || deleting || restoring} type="file" accept="application/json,.json" onChange={event => setGenesisFile(event.target.files?.[0] ?? null)} required /></label><p>The selected name becomes the new world ID. All other configuration comes from the file.</p></> : <>
          {creationMode === "SCENARIO" ? <><label>Scenario<select disabled={creating || deleting || restoring} value={scenario} onChange={event => setScenario(event.target.value)}>{registry.scenario_presets?.map(name => <option key={name} value={name}>{name.replaceAll("-", " ")}</option>)}</select></label>{registry.scenario_seed_supported && <label>Scenario seed<input disabled={creating || deleting || restoring} inputMode="numeric" value={scenarioSeed} onChange={event => setScenarioSeed(event.target.value)} maxLength={20} required /></label>}{registry.scenario_warmup_supported && <label>Warm-up steps<input disabled={creating || deleting || restoring} inputMode="numeric" value={warmup} onChange={event => setWarmup(event.target.value)} maxLength={3} required /></label>}<p>Each warm-up step advances one virtual second using participant orders. Choose 0 to start before any activity.</p></> : <>
          <p>Participant 1 receives the cash and participant 2 receives the asset.</p>
          <label>Currency symbol<input value={currency} onChange={event => setCurrency(event.target.value)} maxLength={12} required /></label>
          <label>Cash supply (minor units)<input inputMode="numeric" value={cash} onChange={event => setCash(event.target.value)} required /></label>
          <label>Asset symbol<input value={symbol} onChange={event => setSymbol(event.target.value)} maxLength={12} required /></label>
          <label>Asset supply<input inputMode="numeric" value={assets} onChange={event => setAssets(event.target.value)} required /></label>
          <label>Price increment (minor units)<input inputMode="numeric" value={tick} onChange={event => setTick(event.target.value)} required /></label>
          </>}
          </>}
          <button className="subtle-button" disabled={creating || deleting || restoring || (storage === "DURABLE" && registry.world_registry_uncertain)}>{creating ? "Creating world…" : storage === "DURABLE" ? "Create checkpoint-backed world" : "Create volatile world"}</button>
        </form>{uploadProgress && <p role="status">{uploadProgress}</p>}{uploading && <button className="subtle-button" onClick={() => { uploadCancelled.current = true; uploadController.current?.abort(); }}>Cancel upload</button>}{creationError && <p role="alert">{creationError}</p>}
      </details>
      {!!registry.archived_worlds?.length && <details><summary>Archived worlds</summary><p>Archived checkpoints remain on disk and can be restored. {registry.legacy_archived_worlds ? "Checksums detect changes but do not authenticate a checkpoint." : "Archive checksum information is unavailable from this server."}</p>{registry.archived_worlds.map(id => {
        const metadata = registry.archived_world_metadata?.find(item => item.world_id === id);
        return <div className="sandbox-archive-entry" key={id}><p>{id} {registry.legacy_archived_worlds?.includes(id) && <span>· Legacy archive without a checkpoint checksum</span>} <button className="subtle-button" disabled={creating || deleting || restoring || registry.world_registry_uncertain} onClick={() => void restoreWorld(id)}>{restoring ? "Restoring…" : "Restore world"}</button>{registry.archived_checkpoint_export_supported && !registry.world_registry_uncertain && <> · <a href={`/api/v1/sandbox/worlds/${encodeURIComponent(id)}/archive/checkpoint.bcp?instance_id=${encodeURIComponent(registry.instance_id)}`} download>Download archived checkpoint</a></>}</p>{metadata && <p>Revision {metadata.revision}{metadata.checkpoint_sha256 && <> · SHA-256 <code>{metadata.checkpoint_sha256}</code></>}</p>}</div>;
      })}{restoreError && <p role="alert">{restoreError}</p>}</details>}
      {restoreError && !registry.archived_worlds?.length && <p role="alert">{restoreError}</p>}
    </> : <p role="status">{error || "Loading worlds…"} {error && <button className="text-button" onClick={() => void refresh()}>Retry worlds</button>}</p>}
  </section>;
}
