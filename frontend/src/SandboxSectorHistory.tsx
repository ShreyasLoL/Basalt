import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxAmount } from "./sandboxAmount";
import { validSandboxNanoseconds } from "./sandboxTime";
import { SandboxHistoryChart } from "./SandboxIndexHistory";

type Sector = { sector: string; company_count: number };
type Point = { start_ns: string; market_cap_minor: string | null; status: string; priced_companies: number };
type History = { world_id: string; world_route_id: string; instance_id: string; sector: string; currency: string; company_count: number; revision: string; virtual_time_ns: string; storage_uncertain: boolean; source_history_truncated: boolean; earlier_points_omitted: boolean; interval_ns: string; points: Point[] };
const format = new Intl.NumberFormat();

export function SandboxSectorHistory({ path, worldId, routeId, instanceId, revision, currency, sectors }: { path: string; worldId: string; routeId: string; instanceId: string; revision: number; currency: string; sectors: Sector[] }) {
  const [selected, setSelected] = useState(sectors[0].sector);
  const [history, setHistory] = useState<History | null>(null);
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(false);
  const sequence = useRef(0);
  useEffect(() => () => { sequence.current++; }, []);
  const sector = sectors.find(item => item.sector === selected);
  async function load() {
    if (!sector) return;
    const request = ++sequence.current;
    setLoading(true); setError(""); setHistory(null);
    try {
      const value = await fetchSandbox<History>(`${path}/sectors/history?sector=${encodeURIComponent(selected)}`, instanceId);
      if (!value || value.world_id !== worldId || value.world_route_id !== routeId || value.instance_id !== instanceId || value.sector !== selected || value.currency !== currency ||
          value.company_count !== sector.company_count || !validSandboxAmount(value.revision) || !validSandboxNanoseconds(value.virtual_time_ns) || value.interval_ns !== "60000000000" ||
          typeof value.storage_uncertain !== "boolean" || typeof value.source_history_truncated !== "boolean" || typeof value.earlier_points_omitted !== "boolean" ||
          !Array.isArray(value.points) || value.points.length > 100 || !value.points.every((point, position) => point && typeof point.start_ns === "string" && validSandboxNanoseconds(point.start_ns) &&
            BigInt(point.start_ns) % 60_000_000_000n === 0n && BigInt(point.start_ns) / 60_000_000_000n < BigInt(value.virtual_time_ns) / 60_000_000_000n &&
            (position === 0 || BigInt(point.start_ns) > BigInt(value.points[position - 1].start_ns)) &&
            (point.market_cap_minor === null || (typeof point.market_cap_minor === "string" && validSandboxAmount(point.market_cap_minor))) &&
            ["AVAILABLE", "MISSING_PRICES", "OVERFLOW"].includes(point.status) && (point.status === "AVAILABLE") === (point.market_cap_minor !== null) &&
            Number.isSafeInteger(point.priced_companies) && point.priced_companies >= 0 && point.priced_companies <= sector.company_count &&
            (point.status !== "AVAILABLE" || point.priced_companies === sector.company_count)))
        throw new Error("Sector history response could not be verified.");
      if (request === sequence.current) setHistory(value);
    } catch (cause) { if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Sector history unavailable."); }
    finally { if (request === sequence.current) setLoading(false); }
  }
  return <section className="panel sandbox-sector-history" aria-label="Sector history"><h3>Sector capitalization history</h3>
    <p>Finalized virtual minutes with a constituent trade. Capitalization sums each company's issued shares at its retained closing trade price. Values require every constituent price; carried prices may be stale.</p>
    <label>Sector <select value={selected} onChange={event => { sequence.current++; setLoading(false); setHistory(null); setError(""); setSelected(event.target.value); }}>{sectors.map(item => <option value={item.sector} key={item.sector}>{item.sector}</option>)}</select></label>{" "}
    <button className="subtle-button" disabled={loading || !sector} onClick={() => void load()}>{loading ? "Loading…" : "Load sector history"}</button>
    {error && <p role="alert">{error}</p>}
    {history && <><p>Snapshot revision {history.revision}{BigInt(history.revision) !== BigInt(revision) ? " · World revision differs; reload for current history." : ""}{history.storage_uncertain ? " · Storage outcome uncertain." : ""}{history.source_history_truncated ? " · Constituent candle history is truncated." : ""}{history.earlier_points_omitted ? " · Only the latest 100 observed minutes are shown." : ""}</p>
      {history.points.length === 0 ? <p>No finalized constituent trades in retained history.</p> : <><SandboxHistoryChart name={`${history.sector} sector capitalization`} unit={`${currency} minor units`} points={history.points.map(point => ({ ...point, value: point.market_cap_minor }))} />
        <div className="table-scroll" tabIndex={0} role="region" aria-label="Sector history values"><table><thead><tr><th>Virtual minute</th><th>Market capitalization ({currency} minor units)</th><th>Priced constituents</th><th>Status</th></tr></thead><tbody>{history.points.map(point => <tr key={point.start_ns}><td>{format.format(BigInt(point.start_ns) / 60_000_000_000n)}</td><td>{point.market_cap_minor === null ? "Unavailable" : format.format(BigInt(point.market_cap_minor))}</td><td>{point.priced_companies} / {history.company_count}</td><td>{point.status.toLowerCase().replaceAll("_", " ")}</td></tr>)}</tbody></table></div></>}
    </>}
  </section>;
}
