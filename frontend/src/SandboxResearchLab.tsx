import { useCallback, useEffect, useState } from "react";
import { fetchOptional } from "./api";
import { SandboxResearch } from "./SandboxResearch";
import { sandboxScope, validSandboxInstance } from "./sandboxSignals";

type Market = { instrument_id: number; asset_symbol: string };
type World = { world_id: string; instance_id?: string; environment: string; currency: string; instrument_id: number; asset_symbol: string; additional_markets?: Market[] };
const worldPath = "/api/v1/sandbox/active";

export function SandboxResearchLab() {
  const [world, setWorld] = useState<World | null>(null);
  const [selected, setSelected] = useState("");
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(true);
  const load = useCallback(async () => {
    setLoading(true);
    try {
      const data = await fetchOptional<World>(worldPath);
      const marketValid = (m: Market) => m && Number.isSafeInteger(m.instrument_id) && m.instrument_id > 0 && typeof m.asset_symbol === "string" && m.asset_symbol.length > 0;
      if (!data || typeof data.world_id !== "string" || !/^[A-Za-z0-9_-]+$/.test(data.world_id) || !validSandboxInstance(data.instance_id) || data.environment !== "SANDBOX" || typeof data.currency !== "string" || !data.currency || !marketValid(data) || (data.additional_markets !== undefined && (!Array.isArray(data.additional_markets) || !data.additional_markets.every(marketValid)))) throw new Error("Sandbox market catalog cannot be displayed safely.");
      setWorld(data); setSelected(String(data.instrument_id)); setError("");
    } catch (cause) { setWorld(null); setError(cause instanceof Error ? cause.message : "Sandbox world unavailable."); }
    finally { setLoading(false); }
  }, []);
  useEffect(() => { void load(); }, [load]);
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
    {world && market && <SandboxResearch key={`${sandboxScope(world.world_id, world.instance_id)}:${market.instrument_id}`} worldId={world.world_id} instanceId={world.instance_id} instrumentId={market.instrument_id} symbol={market.asset_symbol} currency={world.currency} />}
  </>;
}
