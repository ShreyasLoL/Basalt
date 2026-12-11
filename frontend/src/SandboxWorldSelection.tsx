import { createContext, useContext, useEffect, useRef, useState, type FormEvent, type ReactNode } from "react";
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
  return <Context.Provider value={{ target, select }}>{children}</Context.Provider>;
}
export const sandboxTargetPath = (target: SandboxTarget | null) => target ? `/api/v1/sandbox/worlds/${encodeURIComponent(target.routeId)}` : "/api/v1/sandbox/active";
export const matchesSandboxTarget = (target: SandboxTarget | null, worldId: string, routeId?: string, instanceId?: string) =>
  !target || (worldId === target.worldId && (routeId ?? worldId) === target.routeId && instanceId === target.instanceId);

type Entry = { world_id: string; world_route_id: string; durable: boolean; default: boolean };
type Registry = { environment: string; instance_id: string; worlds: Entry[] };

export function SandboxWorldSelector() {
  const { target, select } = useSandboxSelection();
  const [registry, setRegistry] = useState<Registry | null>(null);
  const [error, setError] = useState("");
  const [creating, setCreating] = useState(false);
  const [creationError, setCreationError] = useState("");
  const [suffix, setSuffix] = useState("");
  const [cash, setCash] = useState("1000");
  const [assets, setAssets] = useState("10");
  const [currency, setCurrency] = useState("BSC");
  const [symbol, setSymbol] = useState("ORE");
  const [tick, setTick] = useState("1");
  const sequence = useRef(0);
  const instance = useRef<string | null>(null);
  const creationSequence = useRef(0);
  const currentTarget = useRef(target);
  currentTarget.current = target;

  async function refresh() {
    const request = ++sequence.current;
    try {
      const result = await fetchOptional<Registry>("/api/v1/sandbox/worlds");
      if (!result || result.environment !== "SANDBOX" || typeof result.instance_id !== "string" || !validSandboxInstance(result.instance_id) ||
          !Array.isArray(result.worlds) || result.worlds.length > 9 || result.worlds.filter(item => item?.default === true).length !== 1 ||
          !result.worlds.every(item => item && typeof item.world_id === "string" && validSandboxRoute(item.world_id, item.world_route_id) &&
            typeof item.durable === "boolean" && typeof item.default === "boolean" && (item.default || (!item.durable && item.world_id === item.world_route_id && item.world_id.startsWith(`v-${result.instance_id}-`)))) ||
          new Set(result.worlds.map(item => item.world_route_id)).size !== result.worlds.length)
        throw new Error("Sandbox world list cannot be displayed safely.");
      if (request !== sequence.current) return;
      if (instance.current !== null && instance.current !== result.instance_id) { ++creationSequence.current; setCreating(false); setCreationError(""); select(null); }
      instance.current = result.instance_id;
      setRegistry(result); setError("");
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
    return () => { ++sequence.current; ++creationSequence.current; window.removeEventListener(SANDBOX_INSTANCE_CHANGED, changed); };
  }, []);

  async function create(event: FormEvent) {
    event.preventDefault();
    if (!registry || creating) return;
    const positive = (value: string) => /^[1-9]\d*$/.test(value) && Number.isSafeInteger(Number(value));
    if (!/^[A-Za-z0-9_-]{1,32}$/.test(suffix) || !/^[A-Za-z0-9]{1,12}$/.test(currency) || !/^[A-Za-z0-9]{1,12}$/.test(symbol) ||
        !positive(cash) || !positive(assets) || !positive(tick)) { setCreationError("Use a URL-safe name, short alphanumeric symbols and positive whole numbers within the safe range."); return; }
    const currentInstance = registry.instance_id, request = ++creationSequence.current;
    const worldId = `v-${currentInstance}-${suffix}`;
    const genesis = { version: 1, world_id: worldId, seed: 42, start_time_ns: 1, currency, currency_decimals: 2,
      issued_cash: Number(cash), instrument_id: 1, asset_symbol: symbol, tick_size: Number(tick), issued_assets: Number(assets),
      allocations: [[1, Number(cash), 0], [2, 0, Number(assets)]] };
    setCreating(true); setCreationError("");
    try {
      const result = await fetchSandbox<{ world_id: string; world_route_id: string; instance_id: string; durable: boolean; revision: number }>(
        "/api/v1/sandbox/worlds", currentInstance, { method: "POST", body: JSON.stringify({ storage: "VOLATILE", genesis }) });
      if (!result || result.world_id !== worldId || result.world_route_id !== worldId || result.instance_id !== currentInstance || result.durable !== false || result.revision !== 0)
        throw new Error("World creation response could not be verified. Refresh the world list before trying again.");
      if (request !== creationSequence.current || instance.current !== currentInstance) return;
      ++sequence.current;
      const selected = { worldId, routeId: worldId, instanceId: currentInstance };
      currentTarget.current = selected;
      select(selected);
      setSuffix("");
      void refresh();
    } catch (cause) {
      if (request === creationSequence.current) {
        setCreationError(cause instanceof ApiError && cause.status >= 400 && cause.status < 500 && cause.status !== 408 ? cause.message : "World creation outcome is unknown. Refresh the world list before trying again.");
        void refresh();
      }
    } finally { if (request === creationSequence.current) setCreating(false); }
  }
  return <section className="sandbox-world-selector" aria-label="Sandbox world selection">
    {registry ? <>
      <label>World <select value={target?.routeId ?? ""} disabled={creating} onChange={event => {
        const entry = registry.worlds.find(item => item.world_route_id === event.target.value);
        select(!entry || entry.default ? null : { worldId: entry.world_id, routeId: entry.world_route_id, instanceId: registry.instance_id });
      }}><option value="">Default world</option>{registry.worlds.filter(item => !item.default).map(item => <option key={item.world_route_id} value={item.world_route_id}>{item.world_id} · volatile</option>)}</select></label>{" "}
      <button className="subtle-button" disabled={creating} onClick={() => void refresh()}>Refresh worlds</button>
      <details><summary>Create a volatile world</summary><p>Starts a separate two-participant world. It disappears when the server stops; participant 1 receives the cash and participant 2 receives the asset.</p>
        <form className="ticket-form sandbox-ticket" onSubmit={event => void create(event)}>
          <label>World name<input value={suffix} onChange={event => setSuffix(event.target.value)} maxLength={32} required /></label>
          <label>Currency symbol<input value={currency} onChange={event => setCurrency(event.target.value)} maxLength={12} required /></label>
          <label>Cash supply (minor units)<input inputMode="numeric" value={cash} onChange={event => setCash(event.target.value)} required /></label>
          <label>Asset symbol<input value={symbol} onChange={event => setSymbol(event.target.value)} maxLength={12} required /></label>
          <label>Asset supply<input inputMode="numeric" value={assets} onChange={event => setAssets(event.target.value)} required /></label>
          <label>Price increment (minor units)<input inputMode="numeric" value={tick} onChange={event => setTick(event.target.value)} required /></label>
          <button className="subtle-button" disabled={creating}>{creating ? "Creating world…" : "Create volatile world"}</button>
        </form>{creationError && <p role="alert">{creationError}</p>}
      </details>
    </> : <p role="status">{error || "Loading worlds…"} {error && <button className="text-button" onClick={() => void refresh()}>Retry worlds</button>}</p>}
  </section>;
}
