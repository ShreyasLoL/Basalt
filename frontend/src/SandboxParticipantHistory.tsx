import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxAmount, validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { validSandboxNanoseconds } from "./sandboxTime";

type Execution = { trade_id: string; order_id: string; role: "BUYER" | "SELLER"; price_minor: string; quantity: string; virtual_time_ns: string };
type Page = { environment: string; access: string; world_id: string; instance_id: string; participant_id: string; instrument_id: string;
  revision: string; virtual_time_ns: string; storage_uncertain: boolean; index_mode?: "PARTICIPANT" | "MARKET_SCAN"; scanned: number; next_before: string | null; executions: Execution[] };

const numberFormat = new Intl.NumberFormat();

export function SandboxParticipantHistory({ worldId, routeId, instanceId, participantId, instrumentId, symbol, currency, unit = `${currency} minor units` }: {
  worldId: string; routeId?: string; instanceId?: string; participantId: string; instrumentId: SandboxAmount; symbol: string; currency: string; unit?: string;
}) {
  const [page, setPage] = useState<Page | null>(null), [busy, setBusy] = useState(false), [error, setError] = useState("");
  const [cursors, setCursors] = useState([""]), [index, setIndex] = useState(0);
  const sequence = useRef(0);
  useEffect(() => () => { ++sequence.current; }, []);

  async function load(cursor: string, nextIndex: number, nextCursors: string[]) {
    if (busy || !validSandboxId(participantId) || !validSandboxId(instrumentId)) return;
    const request = ++sequence.current;
    setBusy(true); setError("");
    try {
      const query = `limit=50${cursor ? `&before=${cursor}` : ""}`;
      const url = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/participants/${participantId}/markets/${instrumentId}/executions?${query}`;
      const result = await fetchSandbox<Page>(url, instanceId);
      if (!result || result.environment !== "SANDBOX" || result.access !== "PRIVILEGED_RESEARCH" || result.world_id !== worldId ||
          (instanceId !== undefined && result.instance_id !== instanceId) || result.participant_id !== participantId ||
          result.instrument_id !== String(instrumentId) || typeof result.revision !== "string" || !validSandboxAmount(result.revision) ||
          typeof result.virtual_time_ns !== "string" || !validSandboxNanoseconds(result.virtual_time_ns) || typeof result.storage_uncertain !== "boolean" ||
          (result.index_mode !== undefined && result.index_mode !== "PARTICIPANT" && result.index_mode !== "MARKET_SCAN") ||
          !Number.isSafeInteger(result.scanned) || result.scanned < 0 || result.scanned > 50 || !Array.isArray(result.executions) || result.executions.length > result.scanned ||
          (result.index_mode === "PARTICIPANT" && result.executions.length !== result.scanned))
        throw new Error("Participant history cannot be displayed safely.");
      if (result.next_before !== null && (typeof result.next_before !== "string" || !validSandboxId(result.next_before) || result.scanned !== 50 ||
          (cursor !== "" && BigInt(result.next_before) >= BigInt(cursor)))) throw new Error("Participant history cannot be displayed safely.");
      let previous = cursor ? BigInt(cursor) : null;
      for (const item of result.executions) {
        if (!item || typeof item.trade_id !== "string" || !validSandboxId(item.trade_id) || (previous !== null && BigInt(item.trade_id) >= previous) ||
            (result.next_before !== null && BigInt(item.trade_id) < BigInt(result.next_before)) || typeof item.order_id !== "string" || !validSandboxId(item.order_id) ||
            (item.role !== "BUYER" && item.role !== "SELLER") || typeof item.price_minor !== "string" || !validSandboxId(item.price_minor) ||
            typeof item.quantity !== "string" || !validSandboxId(item.quantity) || typeof item.virtual_time_ns !== "string" ||
            !validSandboxNanoseconds(item.virtual_time_ns) || BigInt(item.virtual_time_ns) > BigInt(result.virtual_time_ns))
          throw new Error("Participant history cannot be displayed safely.");
        previous = BigInt(item.trade_id);
      }
      if (request === sequence.current) { setPage(result); setIndex(nextIndex); setCursors(nextCursors); }
    } catch (cause) { if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Participant history unavailable."); }
    finally { if (request === sequence.current) setBusy(false); }
  }
  return <div>
    <h3>Participant execution history · {symbol}</h3>
    <p>Privileged research view of this participant's trades, newest first. Older servers scan market executions, so an empty page may still have older matches.</p>
    {!page && <button className="subtle-button" disabled={busy} onClick={() => void load("", 0, [""])}>{busy ? "Loading participant history…" : "Load participant history"}</button>}
    {error && <p role="alert">{error} {page && "The previous page remains visible."}</p>}
    {page && <><p>Page {index + 1} · {page.index_mode === "PARTICIPANT" ? `Found ${page.scanned} participant executions` : `Scanned ${page.scanned} market executions`} · World revision {numberFormat.format(BigInt(page.revision))}{page.storage_uncertain ? " · checkpoint durability unconfirmed" : ""}</p>
      {page.executions.length === 0 ? <p>{page.index_mode === "PARTICIPANT" ? "No participant executions on this page." : "No participant executions in this scan."}</p> : <div className="table-scroll" role="region" aria-label="Participant historical executions" tabIndex={0}><table><thead><tr><th>Trade</th><th>Order</th><th>Role</th><th>Virtual time (ns)</th><th>Price ({unit})</th><th>Quantity</th></tr></thead><tbody>{page.executions.map(item => <tr key={item.trade_id}><td>{numberFormat.format(BigInt(item.trade_id))}</td><td>{numberFormat.format(BigInt(item.order_id))}</td><td>{item.role}</td><td>{numberFormat.format(BigInt(item.virtual_time_ns))}</td><td>{numberFormat.format(BigInt(item.price_minor))}</td><td>{numberFormat.format(BigInt(item.quantity))}</td></tr>)}</tbody></table></div>}
      <div className="button-row"><button className="subtle-button" disabled={busy || index === 0} onClick={() => void load(cursors[index - 1], index - 1, cursors)}>Newer participant history</button><button className="subtle-button" disabled={busy || page.next_before === null} onClick={() => { if (page.next_before !== null) void load(page.next_before, index + 1, [...cursors.slice(0, index + 1), page.next_before]); }}>Older participant history</button><button className="subtle-button" disabled={busy} onClick={() => void load("", 0, [""])}>Reload participant history</button></div>
    </>}
  </div>;
}
