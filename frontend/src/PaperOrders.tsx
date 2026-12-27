import { EmptyState } from "./WorkspaceUI";
import { formatNumber, formatPrice } from "./format";
import { memo, useMemo, useState, type FormEvent } from "react";
import { cancelOrder, submitOrder, type OrderCommand } from "./api";
import { useWorkstation } from "./store";
import type { ApiMode, PriceUnit, RestingOrder } from "./types";

export function useReadOnlyPaperAccount() {
  return useWorkstation(state => state.mode === "v1" && state.health?.paperTradingWritable === false);
}

function parseDecimalMicro(value: string): number | null {
  const match = /^(\d{1,11})(?:\.(\d{1,4}))?$/.exec(value.trim());
  if (!match) return null;
  const fraction = (match[2] ?? "").padEnd(4, "0");
  const micro = Number(match[1]) * 10_000 + Number(fraction || "0");
  return Number.isSafeInteger(micro) && micro > 0 ? micro : null;
}

export const OrderTicket = memo(function OrderTicket({
  mode,
  instrumentId,
  onMessage,
}: {
  mode: ApiMode;
  instrumentId: string | null;
  onMessage: (message: string, error?: boolean) => void;
}) {
  const [side, setSide] = useState<"BUY" | "SELL">("BUY");
  const [type, setType] = useState<OrderCommand["type"]>("LIMIT");
  const [timeInForce, setTimeInForce] = useState<OrderCommand["timeInForce"]>("GTC");
  const [price, setPrice] = useState("");
  const [stopPrice, setStopPrice] = useState("");
  const [executionModel, setExecutionModel] = useState<OrderCommand["executionModel"]>("INTERNAL_CLOB_MODEL");
  const [quantity, setQuantity] = useState("1");
  const [busy, setBusy] = useState(false);
  const legacy = mode !== "v1";
  const readOnly = useReadOnlyPaperAccount();
  const canSubmit = !readOnly && !busy && (mode === "legacy" || (mode === "v1" && Boolean(instrumentId)));
  const [fieldError, setFieldError] = useState<{ field: string; message: string } | null>(null);

  async function handleSubmit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!canSubmit) return;
    const form = event.currentTarget;
    function reject(field: string, message: string) {
      setFieldError({ field, message });
      const input = form.elements.namedItem(field);
      if (input instanceof HTMLInputElement) input.focus();
    }
    const amount = Number(quantity);
    if (!Number.isSafeInteger(amount) || amount < 1 || amount > 1_000_000_000) {
      reject("quantity", "Quantity must be a whole number between 1 and 1,000,000,000.");
      return;
    }
    let priceValue: number | undefined;
    if (type !== "MARKET" && type !== "STOP_MARKET") {
      if (legacy) {
        if (!/^\d{1,13}$/.test(price) || Number(price) < 1 || Number(price) > 1_000_000_000_000) {
          reject("price", "Enter a limit price from 1 to 1,000,000,000,000 ticks.");
          return;
        }
        priceValue = Number(price);
      } else {
        const parsed = parseDecimalMicro(price);
        if (parsed === null) {
          reject("price", "Enter a positive INR price with up to four decimal places.");
          return;
        }
        priceValue = parsed;
      }
    }
    if (legacy && (!["LIMIT", "MARKET"].includes(type) || timeInForce !== "GTC" || executionModel !== "INTERNAL_CLOB_MODEL")) {
      onMessage("The current server supports LIMIT and MARKET only. Advanced types require REST v1.", true);
      return;
    }
    let stopPriceValue: number | undefined;
    if (type === "STOP_MARKET" || type === "STOP_LIMIT") {
      stopPriceValue = legacy ? Number(stopPrice) : parseDecimalMicro(stopPrice) ?? undefined;
      if (stopPriceValue === undefined || !Number.isSafeInteger(stopPriceValue) || stopPriceValue <= 0) {
        reject("stopPrice", "Enter a valid stop trigger price.");
        return;
      }
    }
    setBusy(true);
    try {
      const result = await submitOrder({
        side,
        type,
        timeInForce,
        quantity: amount,
        price: priceValue,
        stopPrice: stopPriceValue,
        instrumentId: instrumentId ?? undefined,
        executionModel,
      }, mode);
      onMessage(result.message);
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Order request failed.", true);
    } finally {
      setBusy(false);
    }
  }

  if (readOnly) return (
    <section className="panel order-ticket">
      <h2>Read-only paper account</h2>
      <p className="body-copy">This gateway provides market and account snapshots. To place simulated orders, open Sandbox Exchange in the Economy Sandbox. It has a separate book and balances.</p>
    </section>
  );

  return (
    <section className="panel order-ticket">
      <div className="section-heading">
        <div><div className="eyebrow">PAPER ORDER</div><h2>Order ticket</h2></div>
        <span className="sim-tag">SIMULATION ONLY</span>
      </div>
      {mode === "legacy" && <div className="inline-notice">Legacy gateway active · LIMIT and MARKET only · price entered in integer ticks</div>}
      {mode === "v1" && <p className="body-copy">{instrumentId ? "Instrument " + instrumentId : "Select an instrument in Market Watch to place a paper order."}</p>}
      <form className="ticket-form" onChange={() => setFieldError(null)} onSubmit={(event) => void handleSubmit(event)}>
        <div className="segmented" role="group" aria-label="Order side">
          <button type="button" className={side === "BUY" ? "active-buy" : ""} aria-pressed={side === "BUY"} onClick={() => setSide("BUY")}>BUY</button>
          <button type="button" className={side === "SELL" ? "active-sell" : ""} aria-pressed={side === "SELL"} onClick={() => setSide("SELL")}>SELL</button>
        </div>
        <label>Order type
          <select value={type} onChange={(event) => setType(event.target.value as OrderCommand["type"])}>
            <option value="LIMIT">LIMIT</option>
            <option value="MARKET">MARKET</option>
            <option value="POST_ONLY" disabled={legacy}>POST ONLY</option>
            <option value="STOP_MARKET" disabled={legacy}>STOP MARKET</option>
            <option value="STOP_LIMIT" disabled={legacy}>STOP LIMIT</option>
          </select>
        </label>
        <label>Time in force
          <select value={timeInForce} onChange={(event) => setTimeInForce(event.target.value as OrderCommand["timeInForce"])}>
            <option value="GTC">GTC</option>
            <option value="IOC" disabled={legacy}>IOC</option>
            <option value="FOK" disabled={legacy}>FOK</option>
          </select>
        </label>
        {type !== "MARKET" && type !== "STOP_MARKET" && (
          <label>Limit price {legacy ? "(ticks)" : "(INR)"}
            <input inputMode="decimal" name="price" aria-invalid={fieldError?.field === "price"} aria-describedby={fieldError?.field === "price" ? "order-field-error" : undefined} value={price} onChange={(event) => setPrice(event.target.value)} placeholder={legacy ? "Integer ticks" : "INR price"} required />
          </label>
        )}
        {(type === "STOP_MARKET" || type === "STOP_LIMIT") && (
          <label>Stop trigger (INR)
            <input inputMode="decimal" name="stopPrice" aria-invalid={fieldError?.field === "stopPrice"} aria-describedby={fieldError?.field === "stopPrice" ? "order-field-error" : undefined} value={stopPrice} onChange={(event) => setStopPrice(event.target.value)} placeholder="Trigger price" />
          </label>
        )}
        <label>Quantity
          <input inputMode="numeric" name="quantity" aria-invalid={fieldError?.field === "quantity"} aria-describedby={fieldError?.field === "quantity" ? "order-field-error" : undefined} value={quantity} onChange={(event) => setQuantity(event.target.value)} required />
        </label>
        <label>Execution model
          <select value={executionModel} onChange={(event) => setExecutionModel(event.target.value as OrderCommand["executionModel"])}>
            <option value="INTERNAL_CLOB_MODEL">Internal CLOB</option>
            <option value="CONSERVATIVE_QUOTE_MODEL" disabled={legacy}>Conservative quote</option>
            <option value="BAR_APPROXIMATION_MODEL" disabled={legacy}>Bar approximation</option>
            <option value="DEPTH_REPLAY_MODEL" disabled={legacy}>Depth replay</option>
          </select>
        </label>
        {fieldError && <p id="order-field-error" role="alert">{fieldError.message}</p>}
        <button className="primary-button" type="submit" disabled={!canSubmit}>
          {busy ? "Submitting…" : "Submit paper order"}
        </button>
      </form>
    </section>
  );
});

export const ActiveOrders = memo(function ActiveOrders({
  orders,
  unit,
  mode,
  onMessage,
}: {
  orders: RestingOrder[];
  unit: PriceUnit;
  mode: ApiMode;
  onMessage: (message: string, error?: boolean) => void;
}) {
  const [query, setQuery] = useState("");
  const filtered = useMemo(() => orders.filter(order => String(order.id).includes(query.trim())), [orders, query]);
  if (orders.length === 0) {
    return <EmptyState title="No open paper orders" detail="Working internal CLOB orders appear with their FIFO sequence and cancel control." />;
  }
  return (
    <>
    <div className="blotter-toolbar">
      <label className="search-box"><input type="search" inputMode="numeric" aria-label="Find order ID" placeholder="Find order ID" value={query} onChange={event => setQuery(event.target.value)} /></label>
      <span>{filtered.length} of {orders.length} orders</span>
    </div>
    {filtered.length === 0 ? <EmptyState title="No matching orders" detail="Try a different order ID."
      action={<button className="text-button" onClick={() => setQuery("")}>Clear search</button>} /> :
    <div className="table-scroll" role="region" aria-label="Working orders" tabIndex={0}>
      <table>
        <thead><tr><th>Order ID</th><th>Side</th><th>Type</th><th>Price</th><th>Remaining</th><th>FIFO seq</th><th>Status</th><th>Action</th></tr></thead>
        <tbody>
          {filtered.map((order) => (
            <tr key={order.id}>
              <th scope="row" className="mono">{order.id}</th>
              <td><span className={"side-label " + order.side.toLowerCase()}>{order.side}</span></td>
              <td>{order.type}</td>
              <td className="mono">{formatPrice(order.price, unit)}</td>
              <td className="mono">{formatNumber(order.remainingQuantity)}</td>
              <td className="mono">{order.sequence}</td>
              <td>{order.status}</td>
              <td><CancelOrderButton orderId={order.id} mode={mode} onMessage={onMessage} /></td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>}
    </>
  );
});

function CancelOrderButton({
  orderId,
  mode,
  onMessage,
}: {
  orderId: number;
  mode: ApiMode;
  onMessage: (message: string, error?: boolean) => void;
}) {
  const [busy, setBusy] = useState(false);
  const readOnly = useReadOnlyPaperAccount();
  if (readOnly) return <span className="quiet-label">Read only</span>;
  async function cancel() {
    setBusy(true);
    try {
      await cancelOrder(orderId, mode);
      onMessage("Order " + orderId + " cancelled.");
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Cancel failed.", true);
    } finally {
      setBusy(false);
    }
  }
  return <button className="subtle-button danger-button" type="button" aria-label={"Cancel order " + orderId} onClick={() => void cancel()} disabled={busy || (mode !== "v1" && mode !== "legacy")} aria-busy={busy}>{busy ? "Cancelling…" : "Cancel"}</button>;
}
