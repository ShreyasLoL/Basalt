import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxAmount, type SandboxAmount } from "./sandboxAmount";
import { validSandboxNanoseconds } from "./sandboxTime";

type Index = { index_id: SandboxAmount; name: string; company_ids: SandboxAmount[] };
export type Point = { start_ns: string; value: string | null; status: string; priced_companies: number };
type History = { world_id: string; world_route_id: string; instance_id: string; index_id: string; revision: string; virtual_time_ns: string; storage_uncertain: boolean; source_history_truncated: boolean; earlier_points_omitted: boolean; interval_ns: string; points: Point[] };
const format = new Intl.NumberFormat();

// Scale in integer arithmetic so values and virtual times above 2^53 are not rounded.
export function SandboxHistoryChart({ points, name, unit = "index units" }: { points: Point[]; name: string; unit?: string }) {
  const available = points.filter((point): point is Point & { value: string } => point.value !== null);
  if (!available.length) return <p>No values are available to chart.</p>;
  if (available.length === 1) return <p>One observation is available; a trend needs at least two finalized observations.</p>;
  const values = available.map(point => BigInt(point.value));
  const from = available[0], to = available[available.length - 1];
  const baseline = BigInt(from.value), change = BigInt(to.value) - baseline;
  const absolute = change < 0n ? -change : change;
  const sign = change > 0n ? "+" : change < 0n ? "−" : "";
  const hundredths = baseline === 0n ? null : absolute * 10_000n / baseline;
  const percent = hundredths === null ? "percentage unavailable: zero baseline" : `${sign}${format.format(hundredths / 100n)}.${String(hundredths % 100n).padStart(2, "0")}% truncated to two decimals`;
  const min = values.reduce((a, b) => a < b ? a : b), max = values.reduce((a, b) => a > b ? a : b);
  const first = BigInt(points[0].start_ns), last = BigInt(points[points.length - 1].start_ns);
  const range = max - min, span = last - first;
  const paths: string[] = [];
  const dots: { x: number; y: number; key: string }[] = [];
  let path = "";
  for (const point of points) {
    if (point.value === null) { if (path) paths.push(path); path = ""; continue; }
    const x = span === 0n ? 500 : Number((BigInt(point.start_ns) - first) * 960n / span) + 20;
    const y = range === 0n ? 80 : 150 - Number((BigInt(point.value) - min) * 140n / range);
    dots.push({ x, y, key: point.start_ns });
    path += path ? ` H ${x} V ${y}` : `M ${x} ${y}`;
  }
  if (path) paths.push(path);
  return <figure className="sandbox-index-chart"><svg role="img" aria-label={`${name} history`} viewBox="0 0 1000 160" preserveAspectRatio="none">
    <title>{name} history</title><desc>Step chart of finalized observed minute closes. Missing values break the line; the table gives exact values.</desc>
    <path className="sandbox-index-chart-grid" d="M 20 10 H 980 M 20 80 H 980 M 20 150 H 980" />
    {paths.map((segment, i) => <path className="sandbox-index-chart-line" d={segment} key={i} />)}
    {dots.map(dot => <circle className="sandbox-index-chart-point" cx={dot.x} cy={dot.y} r="3" key={dot.key} />)}
  </svg><figcaption>Range {format.format(min)}–{format.format(max)} {unit} · Virtual minutes {format.format(first / 60_000_000_000n)}–{format.format(last / 60_000_000_000n)}. A change is shown at the end of its observed minute.
    {available.length >= 2 && <> Between the first and last available retained observations (minutes {format.format(BigInt(from.start_ns) / 60_000_000_000n)}–{format.format(BigInt(to.start_ns) / 60_000_000_000n)}): {sign}{format.format(absolute)} {unit} ({percent}). This is not a daily return.</>}
  </figcaption></figure>;
}

export function SandboxIndexHistory({ path, worldId, routeId, instanceId, revision, indices }: { path: string; worldId: string; routeId: string; instanceId: string; revision: number; indices: Index[] }) {
  const [selected, setSelected] = useState(String(indices[0].index_id));
  const [history, setHistory] = useState<History | null>(null);
  const [error, setError] = useState("");
  const [loading, setLoading] = useState(false);
  const sequence = useRef(0);
  useEffect(() => () => { sequence.current++; }, []);
  const index = indices.find(item => String(item.index_id) === selected);
  async function load() {
    if (!index) return;
    const request = ++sequence.current;
    setLoading(true); setError(""); setHistory(null);
    try {
      const value = await fetchSandbox<History>(`${path}/indices/${encodeURIComponent(selected)}/history`, instanceId);
      if (!value || value.world_id !== worldId || value.world_route_id !== routeId || value.instance_id !== instanceId || value.index_id !== selected ||
          !validSandboxAmount(value.revision) || !validSandboxNanoseconds(value.virtual_time_ns) || value.interval_ns !== "60000000000" ||
          typeof value.storage_uncertain !== "boolean" || typeof value.source_history_truncated !== "boolean" || typeof value.earlier_points_omitted !== "boolean" ||
          !Array.isArray(value.points) || value.points.length > 100 || !value.points.every((point, position) => point && typeof point.start_ns === "string" && validSandboxNanoseconds(point.start_ns) &&
            BigInt(point.start_ns) % 60_000_000_000n === 0n && BigInt(point.start_ns) / 60_000_000_000n < BigInt(value.virtual_time_ns) / 60_000_000_000n &&
            (position === 0 || BigInt(point.start_ns) > BigInt(value.points[position - 1].start_ns)) &&
            (point.value === null || (typeof point.value === "string" && validSandboxAmount(point.value))) &&
            ["AVAILABLE", "MISSING_PRICES", "OVERFLOW", "INVALID_BASE"].includes(point.status) &&
            (point.status === "AVAILABLE") === (point.value !== null) && Number.isSafeInteger(point.priced_companies) && point.priced_companies >= 0 && point.priced_companies <= index.company_ids.length &&
            (point.status !== "AVAILABLE" || point.priced_companies === index.company_ids.length)))
        throw new Error("Index history response could not be verified.");
      if (request === sequence.current) setHistory(value);
    } catch (cause) { if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Index history unavailable."); }
    finally { if (request === sequence.current) setLoading(false); }
  }
  return <section className="panel sandbox-index-history" aria-label="Index history"><h3>Index history</h3>
    <p>Finalized virtual minutes with a constituent trade. Earlier closes are carried forward only when present in retained history; values require every constituent price. Carried prices may be stale.</p>
    <label>Index <select value={selected} onChange={event => { sequence.current++; setLoading(false); setHistory(null); setError(""); setSelected(event.target.value); }}>{indices.map(item => <option value={String(item.index_id)} key={String(item.index_id)}>{item.name}</option>)}</select></label>{" "}
    <button className="subtle-button" disabled={loading || !index} onClick={() => void load()}>{loading ? "Loading…" : "Load index history"}</button>
    {error && <p role="alert">{error}</p>}
    {history && <><p>Snapshot revision {history.revision}{BigInt(history.revision) !== BigInt(revision) ? " · World revision differs; reload for current history." : ""}{history.storage_uncertain ? " · Storage outcome uncertain." : ""}{history.source_history_truncated ? " · Constituent candle history is truncated." : ""}{history.earlier_points_omitted ? " · Only the latest 100 observed minutes are shown." : ""}</p>
      {history.points.length > 0 && <SandboxHistoryChart points={history.points} name={`${index?.name ?? "Sandbox"} index`} />}
      {history.points.length === 0 ? <p>No finalized constituent trades in retained history.</p> : <div className="table-scroll" tabIndex={0} role="region" aria-label="Index history values"><table><thead><tr><th>Virtual minute</th><th>Index value</th><th>Priced constituents</th><th>Status</th></tr></thead><tbody>{history.points.map(point => <tr key={point.start_ns}><td>{format.format(BigInt(point.start_ns) / 60_000_000_000n)}</td><td>{point.value === null ? "Unavailable" : format.format(BigInt(point.value))}</td><td>{point.priced_companies} / {index?.company_ids.length}</td><td>{point.status.toLowerCase().replaceAll("_", " ")}</td></tr>)}</tbody></table></div>}</>}
  </section>;
}
