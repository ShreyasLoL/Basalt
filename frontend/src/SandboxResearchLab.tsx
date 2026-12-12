import { useCallback, useEffect, useRef, useState } from "react";
import { fetchOptional } from "./api";
import { SandboxResearch } from "./SandboxResearch";
import { SANDBOX_INSTANCE_CHANGED, sandboxScope, validSandboxInstance, validSandboxRoute } from "./sandboxSignals";
import { validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { fetchSandbox } from "./sandboxApi";
import { matchesSandboxTarget, sandboxTargetPath, useSandboxSelection } from "./SandboxWorldSelection";

type Market = { instrument_id: SandboxAmount; symbol: string };
type Company = { instrument_id: SandboxAmount; name: string; sector: string };
type World = { world_id: string; world_route_id?: string; instance_id?: string; environment: string; currency: string; instruments: Market[]; companies?: Company[] };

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
      const path = sandboxTargetPath(target) + "/catalog";
      const data = target ? await fetchSandbox<World>(path, target.instanceId) : await fetchOptional<World>(path);
      const marketValid = (m: Market) => m && validSandboxId(m.instrument_id) && typeof m.symbol === "string" && m.symbol.length > 0;
      if (!data || !matchesSandboxTarget(target, data.world_id, data.world_route_id, data.instance_id) || !validSandboxRoute(data.world_id, data.world_route_id) || !validSandboxInstance(data.instance_id) || data.environment !== "SANDBOX" || typeof data.currency !== "string" || !data.currency || !Array.isArray(data.instruments) || !data.instruments.length || !data.instruments.every(marketValid) || new Set(data.instruments.map(m => String(m.instrument_id))).size !== data.instruments.length) throw new Error("Sandbox market catalog cannot be displayed safely.");
      const instruments = new Set(data.instruments.map(m => String(m.instrument_id)));
      if (data.companies !== undefined && (!Array.isArray(data.companies) || !data.companies.every(c =>
        c && validSandboxId(c.instrument_id) && instruments.has(String(c.instrument_id)) &&
        typeof c.name === "string" && c.name.length > 0 && typeof c.sector === "string" && c.sector.length > 0) ||
        new Set(data.companies.map(c => String(c.instrument_id))).size !== data.companies.length))
        throw new Error("Sandbox company catalog cannot be displayed safely.");
      if (request !== sequence.current) return;
      const scope = sandboxScope(data.world_id, data.instance_id), sameWorld = lastScope.current === scope;
      lastScope.current = scope;
      setWorld(data);
      setSelected(previous => sameWorld && data.instruments.some(m => String(m.instrument_id) === previous)
        ? previous : String(data.instruments[0].instrument_id));
      setError("");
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
  const markets = world?.instruments ?? [];
  const market = markets.find(item => String(item.instrument_id) === selected);
  const companies = new Map(world?.companies?.map(company => [String(company.instrument_id), company]));
  const sectors = new Map<string | null, Market[]>();
  for (const instrument of markets) {
    const sector = companies.get(String(instrument.instrument_id))?.sector ?? null;
    const group = sectors.get(sector);
    if (group) group.push(instrument);
    else sectors.set(sector, [instrument]);
  }
  return <>
    <section className="panel">
      <h2>Sandbox synthetic data</h2>
      <p>Choose a market from the local Sandbox world. Each run reads a fresh world snapshot; it does not change the Sandbox or use external market data.</p>
      {loading && <p role="status">Loading Sandbox markets…</p>}
      {error && <p role="alert">{error} <button className="text-button" onClick={() => void load()}>Retry Sandbox markets</button></p>}
      {world && <><label>Sandbox market <select value={selected} onChange={event => setSelected(event.target.value)}>
        {Array.from(sectors, ([sector, instruments]) => {
          const options = instruments.map(item => {
            const company = companies.get(String(item.instrument_id));
            return <option key={item.instrument_id} value={item.instrument_id}>{item.symbol}{company && ` · ${company.name}`} · instrument {item.instrument_id}</option>;
          });
          return sector === null && sectors.size === 1 ? options :
            <optgroup key={JSON.stringify(sector)} label={sector ?? "Unclassified instruments"}>{options}</optgroup>;
        })}
      </select></label><button className="subtle-button" disabled={loading} onClick={() => void load()}>Refresh Sandbox markets</button></>}
    </section>
    {world && market && <SandboxResearch key={`${sandboxScope(world.world_id, world.instance_id)}:${market.instrument_id}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} instrumentId={market.instrument_id} symbol={market.symbol} currency={world.currency} />}
  </>;
}
