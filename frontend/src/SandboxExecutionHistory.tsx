import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxAmount, validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { validSandboxNanoseconds } from "./sandboxTime";

type Execution = { trade_id: string; price_minor: string; quantity: string; virtual_time_ns: string; aggressor_side: "BUY" | "SELL" };
type Page = { environment: string; world_id: string; instance_id: string; instrument_id: string; revision: string;
  virtual_time_ns: string; storage_uncertain: boolean; executions: Execution[]; next_after: string | null };

export function SandboxExecutionHistory({ worldId, routeId, instanceId, instrumentId, symbol, currency }: {
  worldId: string; routeId?: string; instanceId?: string; instrumentId?: SandboxAmount; symbol: string; currency: string;
}) {
  const [page, setPage] = useState<Page | null>(null);
  const [cursors, setCursors] = useState(["0"]);
  const [index, setIndex] = useState(0);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const sequence = useRef(0);
  useEffect(() => () => { ++sequence.current; }, []);
  const number = new Intl.NumberFormat();

  async function load(after: string, nextIndex: number, nextCursors: string[]) {
    if (busy || instrumentId === undefined || !validSandboxId(instrumentId)) return;
    const request = ++sequence.current;
    setBusy(true); setError("");
    try {
      const url = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/markets/${instrumentId}/executions?after=${after}&limit=50`;
      const result = await fetchSandbox<Page>(url, instanceId);
      if (!result || result.environment !== "SANDBOX" || result.world_id !== worldId ||
          (instanceId !== undefined && result.instance_id !== instanceId) ||
          typeof result.instrument_id !== "string" || !validSandboxId(result.instrument_id) || BigInt(result.instrument_id) !== BigInt(instrumentId) ||
          typeof result.revision !== "string" || !validSandboxAmount(result.revision) ||
          typeof result.virtual_time_ns !== "string" || !validSandboxNanoseconds(result.virtual_time_ns) ||
          typeof result.storage_uncertain !== "boolean" || !Array.isArray(result.executions) || result.executions.length > 50)
        throw new Error("Execution history cannot be displayed safely.");
      let previous = BigInt(after);
      for (const item of result.executions) {
        if (!item || typeof item.trade_id !== "string" || !validSandboxId(item.trade_id) || BigInt(item.trade_id) <= previous ||
            typeof item.price_minor !== "string" || !validSandboxId(item.price_minor) ||
            typeof item.quantity !== "string" || !validSandboxId(item.quantity) ||
            typeof item.virtual_time_ns !== "string" || !validSandboxNanoseconds(item.virtual_time_ns) || BigInt(item.virtual_time_ns) > BigInt(result.virtual_time_ns) ||
            (item.aggressor_side !== "BUY" && item.aggressor_side !== "SELL"))
          throw new Error("Execution history cannot be displayed safely.");
        previous = BigInt(item.trade_id);
      }
      if (result.next_after !== null && (typeof result.next_after !== "string" || !validSandboxId(result.next_after) ||
          result.executions.length !== 50 || BigInt(result.next_after) !== previous))
        throw new Error("Execution history cannot be displayed safely.");
      if (request === sequence.current) { setPage(result); setIndex(nextIndex); setCursors(nextCursors); }
    } catch (cause) {
      if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Execution history unavailable.");
    } finally { if (request === sequence.current) setBusy(false); }
  }

  return <section className="panel" aria-labelledby="sandbox-execution-history-title">
    <h2 id="sandbox-execution-history-title">Execution history · {symbol}</h2>
    <p>Committed trades from genesis, in trade-ID order. Each page reflects its own world revision; counterparty details are omitted.</p>
    {!validSandboxId(instrumentId) ? <p>Execution history is unavailable without an instrument ID.</p> : <>
      {!page && <button className="subtle-button" disabled={busy} onClick={() => void load("0", 0, ["0"])}>{busy ? "Loading history…" : "Load execution history"}</button>}
      {busy && page && <p role="status">Loading execution history…</p>}
      {error && <p role="alert">{error} {page && "The previous page remains visible."}</p>}
      {page && <>
        <p>Page {index + 1} · World revision {number.format(BigInt(page.revision))} · Virtual time {number.format(BigInt(page.virtual_time_ns))} ns{page.storage_uncertain ? " · checkpoint durability unconfirmed" : ""}</p>
        {page.executions.length === 0 ? <p>No committed executions on this page.</p> : <div className="table-scroll" role="region" tabIndex={0} aria-label="Historical Sandbox executions"><table><thead><tr><th>Trade</th><th>Virtual time (ns)</th><th>Aggressor</th><th>Price ({currency} minor units)</th><th>Quantity</th></tr></thead><tbody>{page.executions.map(item => <tr key={item.trade_id}><td>{number.format(BigInt(item.trade_id))}</td><td>{number.format(BigInt(item.virtual_time_ns))}</td><td>{item.aggressor_side}</td><td>{number.format(BigInt(item.price_minor))}</td><td>{number.format(BigInt(item.quantity))}</td></tr>)}</tbody></table></div>}
        <div className="button-row"><button className="subtle-button" disabled={busy || index === 0} onClick={() => void load(cursors[index - 1], index - 1, cursors)}>Previous history page</button><button className="subtle-button" disabled={busy || page.next_after === null} onClick={() => { if (page.next_after !== null) void load(page.next_after, index + 1, [...cursors.slice(0, index + 1), page.next_after]); }}>Next history page</button><button className="subtle-button" disabled={busy} onClick={() => void load("0", 0, ["0"])}>Reload history</button></div>
      </>}
    </>}
  </section>;
}
