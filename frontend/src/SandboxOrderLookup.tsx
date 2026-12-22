import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxId, validSandboxOrderId, type SandboxAmount } from "./sandboxAmount";

type Receipt = { world_id: string; participant_id: SandboxAmount; order_id: SandboxAmount; instrument_id: SandboxAmount; accepted_revision: number; side: "BUY" | "SELL"; type: "LIMIT" | "MARKET"; price: number; quantity: number; origin: "MANUAL" | "PARTICIPANT"; current_status: string; cancellation_reason: string | null; cumulative_filled: number; cumulative_buyer_fee_minor?: string; cancelled_quantity: number; observed_revision: number; durable: boolean; storage_uncertain?: boolean };
type WorkingOrder = { order_id: SandboxAmount; participant_id: SandboxAmount; remaining_quantity: number };
type RetainedTrade = { trade_id: number; buy_order_id?: SandboxAmount; sell_order_id?: SandboxAmount; price: number; quantity: number; buyer_fee_minor?: string };
type MarketHistory = { instrument_id?: SandboxAmount; trades: RetainedTrade[]; trades_truncated: boolean };
export function SandboxOrderLookup({ uncertainOrder, worldId, routeId, instanceId, currency, revision, workingOrders, markets, storageUncertain }: { uncertainOrder?: { participant: string; order: string } | null; worldId: string; routeId?: string; instanceId?: string; currency: string; revision: number; workingOrders: WorkingOrder[]; markets: MarketHistory[]; storageUncertain?: boolean }) {
  const [participant, setParticipant] = useState("");
  const [order, setOrder] = useState("");
  const [receipt, setReceipt] = useState<Receipt | null>(null);
  const [error, setError] = useState("");
  const [busy, setBusy] = useState(false);
  const sequence = useRef(0);
  useEffect(() => () => { ++sequence.current; }, []);
  async function lookup(participant: string, order: string) {
    if (!validSandboxId(participant) || !validSandboxOrderId(order) || busy) { setError("Enter positive IDs within the supported range."); return; }
    const request = ++sequence.current;
    setParticipant(participant); setOrder(order);
    setBusy(true); setReceipt(null); setError("");
    try {
      const result = await fetchSandbox<Receipt>(`/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/orders/${order}?participant_id=${participant}`, instanceId);
      if (result?.storage_uncertain !== undefined && typeof result.storage_uncertain !== "boolean") throw new Error("Order receipt cannot be displayed safely.");
      if (!result || result.world_id !== worldId || !validSandboxId(result.participant_id) || BigInt(result.participant_id) !== BigInt(participant) || !validSandboxOrderId(result.order_id) || BigInt(result.order_id) !== BigInt(order) ||
          !validSandboxId(result.instrument_id) || ![result.price, result.quantity].every(value => Number.isSafeInteger(value) && value > 0) ||
          !Number.isSafeInteger(result.accepted_revision) || result.accepted_revision < 0 || !Number.isSafeInteger(result.observed_revision) || result.observed_revision < result.accepted_revision || !Number.isSafeInteger(result.cumulative_filled) || result.cumulative_filled < 0 || result.cumulative_filled > result.quantity || !Number.isSafeInteger(result.cancelled_quantity) || result.cancelled_quantity < 0 || result.cancelled_quantity !== (result.current_status === "CANCELLED" ? result.quantity - result.cumulative_filled : 0) || !["NEW", "PARTIALLY_FILLED", "FILLED", "CANCELLED"].includes(result.current_status) ||
          (result.current_status === "NEW" && result.cumulative_filled !== 0) ||
          (result.current_status === "PARTIALLY_FILLED" && (result.cumulative_filled === 0 || result.cumulative_filled === result.quantity)) ||
          (result.current_status === "FILLED" && result.cumulative_filled !== result.quantity) ||
          (result.current_status === "CANCELLED" && result.cumulative_filled === result.quantity) ||
          (result.cancellation_reason !== null && !["SELF_TRADE_PREVENTION", "UNFILLED_IMMEDIATE"].includes(result.cancellation_reason)) || (result.cancellation_reason === "UNFILLED_IMMEDIATE" && (result.type !== "MARKET" || result.current_status !== "CANCELLED")) || (result.cancellation_reason === "SELF_TRADE_PREVENTION" && result.current_status !== "CANCELLED") || (result.type === "MARKET" && !["FILLED", "CANCELLED"].includes(result.current_status)) || !["BUY", "SELL"].includes(result.side) || !["LIMIT", "MARKET"].includes(result.type) || !["MANUAL", "PARTICIPANT"].includes(result.origin) || typeof result.durable !== "boolean") throw new Error("Order receipt cannot be displayed safely.");
      if (request === sequence.current) setReceipt(result);
    } catch (cause) { if (request === sequence.current) setError(cause instanceof Error ? cause.message : "Order lookup unavailable."); }
    finally { if (request === sequence.current) setBusy(false); }
  }
  const working = receipt ? workingOrders.find(item => validSandboxOrderId(item.order_id) && BigInt(item.order_id) === BigInt(receipt.order_id) && validSandboxId(item.participant_id) && BigInt(item.participant_id) === BigInt(receipt.participant_id)) : undefined;
  const history = receipt ? markets.find(item => item.instrument_id !== undefined && String(item.instrument_id) === String(receipt.instrument_id)) : undefined;
  const hasOrderIds = history?.trades.every(trade => trade && validSandboxOrderId(trade.buy_order_id) && validSandboxOrderId(trade.sell_order_id) && [trade.trade_id, trade.price, trade.quantity].every(value => Number.isSafeInteger(value) && value > 0)) ?? false;
  const executions = receipt && history && hasOrderIds ? history.trades.filter(trade => BigInt((receipt.side === "BUY" ? trade.buy_order_id : trade.sell_order_id)!) === BigInt(receipt.order_id)) : [];
  const retainedQuantity = executions.reduce((total, trade) => total + BigInt(trade.quantity), 0n);
  const retainedFees = executions.every(trade => typeof trade.buyer_fee_minor === "string" && /^\d+$/.test(trade.buyer_fee_minor))
    ? executions.reduce((total, trade) => total + BigInt(trade.buyer_fee_minor!), 0n) : null;
  return <section className="panel" aria-labelledby="sandbox-order-lookup-title">
    <h2 id="sandbox-order-lookup-title">Accepted order lookup</h2>
    <p>Look up an accepted order by its participant and order IDs. This receipt records the original request and its latest committed lifecycle state.</p>
    {uncertainOrder && <button type="button" className="subtle-button" disabled={busy}
      onClick={() => void lookup(uncertainOrder.participant, uncertainOrder.order)}>Check receipt for order {uncertainOrder.order} · participant {uncertainOrder.participant}</button>}
    <form className="ticket-form" onSubmit={event => { event.preventDefault(); void lookup(participant, order); }}>
      <label>Receipt participant ID<input inputMode="numeric" disabled={busy} value={participant} onChange={event => { setParticipant(event.target.value); setReceipt(null); setError(""); }} required /></label>
      <label>Receipt order ID<input inputMode="numeric" disabled={busy} value={order} onChange={event => { setOrder(event.target.value); setReceipt(null); setError(""); }} required /></label>
      <button className="subtle-button" disabled={busy}>{busy ? "Looking up…" : "Find order receipt"}</button>
    </form>
    {error && <p role="alert">{error}</p>}
    {receipt && <div role="status"><p>Order {receipt.order_id} · Participant {receipt.participant_id} · Instrument {receipt.instrument_id} · Accepted at world revision {receipt.accepted_revision}</p>
      <p>Lifecycle at revision {receipt.observed_revision}: {receipt.current_status.replaceAll("_", " ")} · Cumulative filled {receipt.cumulative_filled} of {receipt.quantity} units.{receipt.current_status === "CANCELLED" ? ` Cancelled quantity ${receipt.cancelled_quantity}.` : ""}{receipt.cancellation_reason === "SELF_TRADE_PREVENTION" ? " Remainder cancelled by self-trade prevention." : receipt.cancellation_reason === "UNFILLED_IMMEDIATE" ? " Unfilled quantity cancelled immediately." : ""}</p>
      {receipt.side === "BUY" && <p>Cumulative buyer fees assessed: {typeof receipt.cumulative_buyer_fee_minor === "string" && /^(0|[1-9]\d{0,19})$/.test(receipt.cumulative_buyer_fee_minor) && BigInt(receipt.cumulative_buyer_fee_minor) <= 18446744073709551615n ? `${BigInt(receipt.cumulative_buyer_fee_minor).toLocaleString()} ${currency} minor units` : "unavailable"}.</p>}
      <p>Working-book observation at revision {revision}: {working ? `working, ${working.remaining_quantity} units remaining` : "not present; see the lifecycle observation above"}.</p>
      {history && hasOrderIds ? <><p>Retained executions at revision {revision}: {executions.length} · Retained filled quantity {retainedQuantity.toString()}.{history.trades_truncated ? " Older executions are omitted; this is not the total filled quantity." : ""}</p>
        {receipt.side === "BUY" && <p>Buyer fees in retained executions: {retainedFees === null ? "Unavailable" : `${retainedFees} ${currency} minor units`}.{history.trades_truncated ? " Older execution fees may be omitted." : ""}</p>}
        {executions.length > 0 && <div className="table-scroll" role="region" aria-label="Retained order executions" tabIndex={0}><table><thead><tr><th>Trade</th><th>Price ({currency} minor units)</th><th>Quantity</th><th>Buyer fee ({currency} minor units)</th></tr></thead><tbody>{executions.map(trade => <tr key={trade.trade_id}><td>{trade.trade_id}</td><td>{trade.price}</td><td>{trade.quantity}</td><td>{typeof trade.buyer_fee_minor === "string" && /^\d+$/.test(trade.buyer_fee_minor) ? trade.buyer_fee_minor : "Unavailable"}</td></tr>)}</tbody></table></div>}</> : <p>Order-linked execution history is unavailable in this snapshot.</p>}
      <p>{receipt.origin === "MANUAL" ? "Manual" : "Participant"} · {receipt.side} {receipt.type === "MARKET" ? "protected market" : "LIMIT"} · {receipt.quantity} units {receipt.type === "MARKET" ? "with protection" : "at"} {receipt.price} {currency} minor units · {storageUncertain || receipt.storage_uncertain ? "Checkpoint durability unconfirmed" : receipt.durable ? "Checkpoint-backed" : "Volatile world"}</p></div>}
  </section>;
}
