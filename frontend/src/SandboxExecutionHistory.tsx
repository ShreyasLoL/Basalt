import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxAmount, validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { validSandboxNanoseconds } from "./sandboxTime";

type Execution = { trade_id: string; price_minor: string; quantity: string; virtual_time_ns: string; aggressor_side: "BUY" | "SELL" };
type Page = { environment: string; world_id: string; instance_id: string; instrument_id: string; revision: string;
  virtual_time_ns: string; storage_uncertain: boolean; executions: Execution[]; next_before?: string | null; next_after?: string | null };

const numberFormat = new Intl.NumberFormat();

export function SandboxExecutionHistory({ worldId, routeId, instanceId, instrumentId, symbol, currency, unit = `${currency} minor units`, reverse = false }: {
  worldId: string; routeId?: string; instanceId?: string; instrumentId?: SandboxAmount; symbol: string; currency: string; unit?: string; reverse?: boolean;
}) {
  const firstCursor = reverse ? "" : "0";
  const [page, setPage] = useState<Page | null>(null);
  const [cursors, setCursors] = useState([firstCursor]);
  const [index, setIndex] = useState(0);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const sequence = useRef(0);
  useEffect(() => () => { ++sequence.current; }, []);

  async function load(cursor: string, nextIndex: number, nextCursors: string[]) {
    if (busy || instrumentId === undefined || !validSandboxId(instrumentId)) return;
    const request = ++sequence.current;
    setBusy(true); setError("");
    try {
      const query = reverse ? `order=desc&limit=50${cursor ? `&before=${cursor}` : ""}` : `after=${cursor}&limit=50`;
      const url = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/markets/${instrumentId}/executions?${query}`;
      const result = await fetchSandbox<Page>(url, instanceId);
      if (!result || result.environment !== "SANDBOX" || result.world_id !== worldId ||
          (instanceId !== undefined && result.instance_id !== instanceId) ||
          typeof result.instrument_id !== "string" || !validSandboxId(result.instrument_id) || BigInt(result.instrument_id) !== BigInt(instrumentId) ||
          typeof result.revision !== "string" || !validSandboxAmount(result.revision) ||
          typeof result.virtual_time_ns !== "string" || !validSandboxNanoseconds(result.virtual_time_ns) ||
          typeof result.storage_uncertain !== "boolean" || !Array.isArray(result.executions) || result.executions.length > 50)
        throw new Error("Execution history cannot be displayed safely.");
      let previous = cursor ? BigInt(cursor) : null;
      for (const item of result.executions) {
        if (!item || typeof item.trade_id !== "string" || !validSandboxId(item.trade_id) || (previous !== null && (reverse ? BigInt(item.trade_id) >= previous : BigInt(item.trade_id) <= previous)) ||
            typeof item.price_minor !== "string" || !validSandboxId(item.price_minor) ||
            typeof item.quantity !== "string" || !validSandboxId(item.quantity) ||
            typeof item.virtual_time_ns !== "string" || !validSandboxNanoseconds(item.virtual_time_ns) || BigInt(item.virtual_time_ns) > BigInt(result.virtual_time_ns) ||
            (item.aggressor_side !== "BUY" && item.aggressor_side !== "SELL"))
          throw new Error("Execution history cannot be displayed safely.");
        previous = BigInt(item.trade_id);
      }
      const next = reverse ? result.next_before : result.next_after;
      if (next !== null && (typeof next !== "string" || !validSandboxId(next) ||
          result.executions.length !== 50 || BigInt(next) !== previous))
        throw new Error("Execution history cannot be displayed safely.");
      if (request === sequence.current) { setPage(result); setIndex(nextIndex); setCursors(nextCursors); }
    } catch (cause) {
      if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Execution history unavailable.");
    } finally { if (request === sequence.current) setBusy(false); }
  }

  return <section className="panel" aria-labelledby="sandbox-execution-history-title">
    <h2 id="sandbox-execution-history-title">Execution history · {symbol}</h2>
    <p>Committed trades from genesis, {reverse ? "newest" : "oldest"} first. Each page reflects its own world revision; counterparty details are omitted.</p>
    {!validSandboxId(instrumentId) ? <p>Execution history is unavailable without an instrument ID.</p> : <>
      {!page && <button className="subtle-button" disabled={busy} onClick={() => void load(firstCursor, 0, [firstCursor])}>{busy ? "Loading history…" : "Load execution history"}</button>}
      {busy && page && <p role="status">Loading execution history…</p>}
      {error && <p role="alert">{error} {page && "The previous page remains visible."}</p>}
      {page && <>
        <p>Page {index + 1} · World revision {numberFormat.format(BigInt(page.revision))} · Virtual time {numberFormat.format(BigInt(page.virtual_time_ns))} ns{page.storage_uncertain ? " · checkpoint durability unconfirmed" : ""}</p>
        {page.executions.length === 0 ? <p>No committed executions on this page.</p> : <div className="table-scroll" role="region" tabIndex={0} aria-label="Historical Sandbox executions"><table><thead><tr><th>Trade</th><th>Virtual time (ns)</th><th>Aggressor</th><th>Price ({unit})</th><th>Quantity</th></tr></thead><tbody>{page.executions.map(item => <tr key={item.trade_id}><td>{numberFormat.format(BigInt(item.trade_id))}</td><td>{numberFormat.format(BigInt(item.virtual_time_ns))}</td><td>{item.aggressor_side}</td><td>{numberFormat.format(BigInt(item.price_minor))}</td><td>{numberFormat.format(BigInt(item.quantity))}</td></tr>)}</tbody></table></div>}
        <div className="button-row"><button className="subtle-button" disabled={busy || index === 0} onClick={() => void load(cursors[index - 1], index - 1, cursors)}>{reverse ? "Newer" : "Previous"} history page</button><button className="subtle-button" disabled={busy || (reverse ? page.next_before : page.next_after) == null} onClick={() => { const next = reverse ? page.next_before : page.next_after; if (next != null) void load(next, index + 1, [...cursors.slice(0, index + 1), next]); }}>{reverse ? "Older" : "Next"} history page</button><button className="subtle-button" disabled={busy} onClick={() => void load(firstCursor, 0, [firstCursor])}>Reload history</button></div>
      </>}
    </>}
  </section>;
}
