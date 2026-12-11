import { useCallback, useEffect, useRef, useState } from "react";
import { fetchOptional } from "./api";
import { SandboxResearch } from "./SandboxResearch";
import { SANDBOX_INSTANCE_CHANGED, sandboxScope, validSandboxInstance, validSandboxRoute } from "./sandboxSignals";
import { validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { fetchSandbox } from "./sandboxApi";
import { matchesSandboxTarget, sandboxTargetPath, useSandboxSelection } from "./SandboxWorldSelection";

type Market = { instrument_id: SandboxAmount; asset_symbol: string };
type World = { world_id: string; world_route_id?: string; instance_id?: string; environment: string; currency: string; instrument_id: SandboxAmount; asset_symbol: string; additional_markets?: Market[] };
const worldPath = "/api/v1/sandbox/active";

export function SandboxResearchLab() {
  const { target } = useSandboxSelection();
  const [world, setWorld] = useState<World | null>(null);
  const [selected, setSelected] = useState("");
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(true);
  const sequence = useRef(0);
  const lastScope = useRef<string | null>(null);
  const load = useCallback(async () => {
    const request = ++sequence.current;
    setLoading(true);
    try {
      const data = target ? await fetchSandbox<World>(sandboxTargetPath(target), target.instanceId) : await fetchOptional<World>(worldPath);
      const marketValid = (m: Market) => m && validSandboxId(m.instrument_id) && typeof m.asset_symbol === "string" && m.asset_symbol.length > 0;
      if (!data || !matchesSandboxTarget(target, data.world_id, data.world_route_id, data.instance_id) || !validSandboxRoute(data.world_id, data.world_route_id) || !validSandboxInstance(data.instance_id) || data.environment !== "SANDBOX" || typeof data.currency !== "string" || !data.currency || !marketValid(data) || (data.additional_markets !== undefined && (!Array.isArray(data.additional_markets) || !data.additional_markets.every(marketValid)))) throw new Error("Sandbox market catalog cannot be displayed safely.");
      if (request !== sequence.current) return;
      const scope = sandboxScope(data.world_id, data.instance_id), sameWorld = lastScope.current === scope;
      lastScope.current = scope;
      setWorld(data); setSelected(previous => sameWorld && [data.instrument_id, ...(data.additional_markets ?? []).map(item => item.instrument_id)].some(id => String(id) === previous) ? previous : String(data.instrument_id)); setError("");
    } catch (cause) { if (request === sequence.current) { setWorld(null); setError(cause instanceof Error ? cause.message : "Sandbox world unavailable."); } }
    finally { if (request === sequence.current) setLoading(false); }
  }, [target]);
  useEffect(() => {
    // A scoped mismatch invalidates the selection in the provider. Retrying the
    // stale target here would generate another mismatch before React can reset it.
    const changed = () => { if (!target) void load(); };
    void load();
    window.addEventListener(SANDBOX_INSTANCE_CHANGED, changed);
    return () => { ++sequence.current; window.removeEventListener(SANDBOX_INSTANCE_CHANGED, changed); };
  }, [load]);
  const markets = world ? [{ instrument_id: world.instrument_id, asset_symbol: world.asset_symbol }, ...(world.additional_markets ?? [])] : [];
  const market = markets.find(item => String(item.instrument_id) === selected);
  return <>
    <section className="panel">
      <h2>Sandbox synthetic data</h2>
      <p>Choose a market from the local Sandbox world. Each run reads a fresh world snapshot; it does not change the Sandbox or use external market data.</p>
      {loading && <p role="status">Loading Sandbox markets…</p>}
      {error && <p role="alert">{error} <button className="text-button" onClick={() => void load()}>Retry Sandbox markets</button></p>}
      {world && <><label>Sandbox market <select value={selected} onChange={event => setSelected(event.target.value)}>{markets.map(item => <option key={item.instrument_id} value={item.instrument_id}>{item.asset_symbol} · instrument {item.instrument_id}</option>)}</select></label><button className="subtle-button" disabled={loading} onClick={() => void load()}>Refresh Sandbox markets</button></>}
    </section>
    {world && market && <SandboxResearch key={`${sandboxScope(world.world_id, world.instance_id)}:${market.instrument_id}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} instrumentId={market.instrument_id} symbol={market.asset_symbol} currency={world.currency} />}
  </>;
}
