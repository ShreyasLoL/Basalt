import { SandboxResearchLab } from "./SandboxResearchLab";
import { MetricReference } from "./MetricReference";
import { EmptyState, Metric, MetricBand, PageHeader } from "./WorkspaceUI";
import { formatEventTime, formatMeasurement, formatNumber, formatPrice, formatMoney } from "./format";
import { lazy, Suspense, memo, useCallback, useEffect, useMemo, useRef, useState, type FormEvent, type ReactNode } from "react";
import { InstrumentDetails } from "./InstrumentDetails";
import { RunResults } from "./RunResults";
import { Benchmarks } from "./Benchmarks";
import { ChartPanel } from "./ChartPanel";
import { Sandbox } from "./Sandbox";
import { SandboxControlBar } from "./SandboxControlBar";
import { SandboxWorldProvider, SandboxWorldSelector, useSandboxSelection } from "./SandboxWorldSelection";
import {
  cancelOrder,
  connectWebSocket,
  fetchOptional,
  resetSimulation,
  submitOrder,
  type OrderCommand,
} from "./api";
import { STREAM_EVENT_CAPACITY, useWorkstation } from "./store";
import type {
  ActivityRecord,
  ApiMode,
  BookSnapshot,
  FeedQualityState,
  MarketRow,
  PriceLevel,
  PriceUnit,
  RestingOrder,
  TradeRecord,
} from "./types";

const SANDBOX_VIEWS = {
  "Economy Sandbox": "overview",
  "Sandbox Companies": "companies",
  "Sandbox Exchange": "exchange",
  "Sandbox Ownership": "ownership",
  "Sandbox Events": "events",
} as const;
const SANDBOX_NAV = Object.keys(SANDBOX_VIEWS) as (keyof typeof SANDBOX_VIEWS)[];

const ChronosLab = lazy(() => import("./chronos/ChronosLab")
  .catch(() => ({ default: () => <p role="alert">Chronos files unavailable. Reconnect to the local server and reload.</p> })));

const AxiomLab = lazy(() => import("./AxiomLab").then(module => ({ default: module.AxiomLab }))
  .catch(() => ({ default: () => <p role="alert">Research files unavailable. Reconnect to the local server and reload.</p> })));

const NAV = [
  { group: "ECONOMY", items: SANDBOX_NAV },
  { group: "MARKETS", items: ["Overview", "Market Watch", "Instrument Workstation", "Charts", "Order Book"] },
  { group: "PAPER TRADING", items: [ "Paper Trading", "Orders", "Executions", "Portfolio & Risk"] },
  { group: "RESEARCH", items: ["Strategy Lab", "Backtesting", "Market Replay", "Analytics", "Benchmarks", "Economic Research", "Chronos"] },
  { group: "SYSTEM", items: ["Data Sources", "System Monitor", "Settings"] },
] as const;

type WorkspaceName = (typeof NAV)[number]["items"][number];
type EnvironmentName = "Economy Sandbox" | "Real Markets" | "Research Laboratory";

function environmentForWorkspace(workspace: WorkspaceName): EnvironmentName {
  if (isSandboxWorkspace(workspace)) return "Economy Sandbox";
  if (NAV[3].items.some(item => item === workspace) || NAV[4].items.some(item => item === workspace)) return "Research Laboratory";
  return "Real Markets";
}

function isSandboxWorkspace(workspace: WorkspaceName): boolean {
  return SANDBOX_NAV.some(item => item === workspace);
}

function isSystemWorkspace(workspace: WorkspaceName): boolean {
  return NAV[4].items.some(item => item === workspace);
}

function environmentFromUrl(workspace: WorkspaceName): EnvironmentName {
  if (!isSystemWorkspace(workspace)) return environmentForWorkspace(workspace);
  const value = new URLSearchParams(window.location.search).get("environment");
  if (value === "sandbox") return "Economy Sandbox";
  if (value === "laboratory") return "Research Laboratory";
  if (value === "markets") return "Real Markets";
  return environmentForWorkspace(workspace);
}

function environmentSlug(environment: EnvironmentName): string {
  return environment === "Economy Sandbox" ? "sandbox" : environment === "Research Laboratory" ? "laboratory" : "markets";
}

function workspaceSlug(name: WorkspaceName) {
  return name.toLowerCase().replaceAll(" & ", "-").replaceAll(" ", "-");
}

function workspaceFromUrl(): WorkspaceName {
  const slug = new URLSearchParams(window.location.search).get("workspace");
  for (const group of NAV) {
    for (const item of group.items) if (workspaceSlug(item) === slug) return item;
  }
  return "Economy Sandbox";
}

function sourceLabel(source: string | null): string {
  if (!source) return "SOURCE UNAVAILABLE";
  return source.replaceAll("_", " ");
}

function StatusDot({ state }: { state: FeedQualityState | "OK" | "ERROR" | "UNKNOWN" }) {
  const color = state === "OK" ? "green" : state === "STALE" || state === "DEGRADED" ? "amber" : state === "ERROR" || state === "DISCONNECTED" ? "red" : "neutral";
  return <span className={"status-dot " + color} aria-hidden="true" />;
}

function QualityBadge({ quality }: { quality: FeedQualityState }) {
  return <span className={"quality-badge " + quality.toLowerCase()}>{quality}</span>;
}

const BookLadder = memo(function BookLadder({
  levels,
  unit,
  best,
  maxVolume,
}: {
  levels: PriceLevel[];
  unit: PriceUnit;
  best: number | null;
  maxVolume: number;
}) {
  if (levels.length === 0) {
    return <div className="table-empty">No depth levels reported.</div>;
  }
  return (
    <table className="depth-table">
      <thead><tr><th>Price</th><th>Quantity</th><th>Orders</th></tr></thead><tbody>
      {levels.map((level) => (
        <tr className={level.price === best ? "best-level" : ""} key={level.price}>
          <th scope="row">{formatPrice(level.price, unit)}</th>
          <td className="depth-volume"><span aria-hidden="true" className={"depth-track " + level.side.toLowerCase()} style={{ width: (level.totalVolume / maxVolume * 100) + "%" }} />{formatNumber(level.totalVolume)}</td>
          <td>{formatNumber(level.orderCount)}</td>
        </tr>
      ))}
      </tbody>
    </table>
  );
});

const BookPane = memo(function BookPane({
  book,
  side,
  maxVolume,
}: {
  book: BookSnapshot | null;
  side: "BUY" | "SELL";
  maxVolume: number;
}) {
  const levels = side === "BUY" ? book?.bids ?? [] : book?.asks ?? [];
  const best = side === "BUY" ? book?.bestBid ?? null : book?.bestAsk ?? null;
  return (
    <section className="panel book-pane">
      <div className="section-heading">
        <div>
          <div className={"eyebrow " + (side === "BUY" ? "positive" : "negative")}>
            {side === "BUY" ? "BIDS" : "ASKS"}
          </div>
          <h2>{side === "BUY" ? "Buy interest" : "Sell interest"}</h2>
        </div>
        <span className="quiet-label">{book?.instrumentId}</span>
      </div>
      {book && !levels.length && best != null && <p className="best-quote"><span>{side === "BUY" ? "Best bid" : "Best ask"}</span><strong>{formatPrice(best, book.priceUnit)}</strong></p>}
      {book ? <div className="table-scroll" role="region" aria-label={side === "BUY" ? "Bid depth" : "Ask depth"} tabIndex={0}><BookLadder levels={levels} unit={book.priceUnit} best={best} maxVolume={maxVolume} /></div> : <p className="table-empty">Awaiting a book snapshot.</p>}
    </section>
  );
});

function BookDepth({ book }: { book: BookSnapshot | null }) {
  const maxVolume = useMemo(() => {
    if (!book) return 1;
    return [...book.bids, ...book.asks].reduce((max, level) => Math.max(max, level.totalVolume), 1);
  }, [book]);
  return <div className="book-grid">
    <BookPane book={book} side="BUY" maxVolume={maxVolume} />
    <BookPane book={book} side="SELL" maxVolume={maxVolume} />
  </div>;
}

const TradeTable = memo(function TradeTable({
  trades,
  unit,
}: {
  trades: TradeRecord[];
  unit: PriceUnit;
}) {
  if (trades.length === 0) {
    return <EmptyState title="No executions recorded" detail="Paper fills will appear here with their execution model and source." />;
  }
  return (
    <div className="table-scroll" role="region" aria-label="Execution history" tabIndex={0}>
      <table>
        <thead><tr><th>Trade</th><th>Instrument</th><th>Price</th><th>Qty</th><th>Buy ID</th><th>Sell ID</th><th>Aggressor</th><th>Model</th><th>Event time (ms)</th></tr></thead>
        <tbody>
          {trades.map((trade) => (
            <tr key={trade.tradeId}>
              <th scope="row" className="mono">#{trade.tradeId}</th>
              <td>{trade.instrumentId}</td>
              <td>{formatPrice(trade.price, trade.priceUnit ?? unit)}</td>
              <td className="mono">{formatNumber(trade.quantity)}</td>
              <td className="mono">{trade.buyOrderId || "—"}</td>
              <td className="mono">{trade.sellOrderId || "—"}</td>
              <td><span className={"side-label " + trade.aggressorSide.toLowerCase()}>{trade.aggressorSide}</span></td>
              <td>{trade.model}</td>
              <td className="mono">{formatEventTime(trade.eventTimeNs)}</td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
});

const ActivityList = memo(function ActivityList({ records }: { records: ActivityRecord[] }) {
  if (records.length === 0) {
    return <EmptyState title="No system events" detail="Order, risk, feed and recovery events will be recorded here." />;
  }
  return (
    <div className="event-list">
      {records.map((record) => (
        <div className="event-row" key={record.eventSeq}>
          <span className="mono quiet">#{record.eventSeq}</span>
          <span className={"event-type " + record.action.toLowerCase()}>{record.action}</span>
          <div className="event-copy"><strong>{record.status}</strong><span>{record.message}</span></div>
        </div>
      ))}
    </div>
  );
});

type QuoteSort = "symbol" | "lastPrice" | "spread" | "volume";
const quoteColumns: Record<QuoteSort, string> = { symbol: "Instrument", lastPrice: "LTP", spread: "Spread", volume: "Volume" };

const MarketWatch = memo(function MarketWatch({
  rows,
  selected,
  onSelect,
  emptyState, filter, onFilter,
}: {
  filter: string;
  onFilter: (value: string) => void;
  rows: MarketRow[];
  selected: string | null;
  onSelect: (id: string) => void;
  emptyState?: ReactNode;
}) {
  const [sort, setSort] = useState<{ key: QuoteSort; descending: boolean } | null>(null);
  const ordered = useMemo(() => {
    if (!sort) return rows;
    return [...rows].sort((left, right) => {
      const a = left[sort.key], b = right[sort.key];
      if (a === null || b === null) return Number(a === null) - Number(b === null);
      // Tick and currency prices each have their own ordering.
      if ((sort.key === "lastPrice" || sort.key === "spread") && left.priceUnit !== right.priceUnit) {
        return left.priceUnit.localeCompare(right.priceUnit);
      }
      const difference = typeof a === "number" && typeof b === "number" ? a - b : String(a).localeCompare(String(b));
      return sort.descending ? -difference : difference;
    });
  }, [rows, sort]);
  function heading(key: QuoteSort) {
    const active = sort?.key === key;
    return <th aria-sort={active ? sort.descending ? "descending" : "ascending" : undefined}>
      <button className="sort-button" onClick={() => setSort({ key, descending: active ? !sort.descending : key !== "symbol" })}>
        {quoteColumns[key]} <span aria-hidden="true">{active ? sort.descending ? "↓" : "↑" : "↕"}</span>
      </button>
    </th>;
  }
  return (
    <div className="panel table-panel watch-panel">
      <div className="section-heading">
        <label className="search-box"><input value={filter} onChange={event => onFilter(event.target.value)} placeholder="Symbol, exchange or ID" aria-label="Filter instruments" /></label>
        <span className="quiet-label">{formatNumber(rows.length)} {rows.length === 1 ? "instrument" : "instruments"}</span>
      </div>
      {rows.length === 0 ? (
        emptyState ?? <EmptyState title="No instruments available" detail="The instrument catalog or market watch endpoint has not returned data." />
      ) : (
        <div className="table-scroll" role="region" aria-label="Instrument quotes" tabIndex={0}>
          <table>
            <thead><tr>{heading("symbol")}<th>Exchange</th>{heading("lastPrice")}<th>Bid</th><th>Ask</th>{heading("spread")}{heading("volume")}<th>Source</th><th>Feed</th><th>Event time (ms)</th></tr></thead>
            <tbody>
              {ordered.map((row) => (
                <tr
                  className={"clickable-row " + (selected === row.instrumentId ? "selected-row" : "")}
                  key={row.instrumentId}
                >
                  <td><button className="instrument-select" type="button" aria-pressed={selected === row.instrumentId} onClick={() => onSelect(row.instrumentId)}><strong>{row.symbol}</strong><small>{row.instrumentId}</small></button></td>
                  <td>{row.exchange}</td>
                  <td className="mono">{row.lastPrice === null ? "—" : formatPrice(row.lastPrice, row.priceUnit)}</td>
                  <td className="mono positive">{row.bidPrice === null ? "—" : formatPrice(row.bidPrice, row.priceUnit)}</td>
                  <td className="mono negative">{row.askPrice === null ? "—" : formatPrice(row.askPrice, row.priceUnit)}</td>
                  <td className="mono">{row.spread === null ? "—" : formatPrice(row.spread, row.priceUnit)}</td>
                  <td className="mono">{formatNumber(row.volume)}</td>
                  <td><span className="source-label">{sourceLabel(row.source)}</span></td>
                  <td><QualityBadge quality={row.quality} /></td>
                  <td className="mono">{formatEventTime(row.eventTimeNs)}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
    </div>
  );
});

function useReadOnlyPaperAccount() {
  return useWorkstation(state => state.mode === "v1" && state.health?.paperTradingWritable === false);
}

function parseDecimalMicro(value: string): number | null {
  const match = /^(\d{1,11})(?:\.(\d{1,4}))?$/.exec(value.trim());
  if (!match) return null;
  const fraction = (match[2] ?? "").padEnd(4, "0");
  const micro = Number(match[1]) * 10_000 + Number(fraction || "0");
  return Number.isSafeInteger(micro) && micro > 0 ? micro : null;
}

const OrderTicket = memo(function OrderTicket({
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

const Overview = memo(function Overview({
  onNavigate,
}: {
  onNavigate: (workspace: WorkspaceName) => void;
}) {
  const rows = useWorkstation((state) => state.marketWatch);
  const book = useWorkstation((state) => state.book);
  const trades = useWorkstation((state) => state.trades);
  const health = useWorkstation((state) => state.health);
  const recentTrades = useMemo(() => [...trades].sort((a, b) => b.tradeId - a.tradeId).slice(0, 8), [trades]);
  const selectedId = useWorkstation(state => state.selectedInstrumentId);
  const row = rows.find(item => item.instrumentId === selectedId);
  const mode = useWorkstation(state => state.mode);
  const [showDepth, setShowDepth] = useState(false);
  const [showHistory, setShowHistory] = useState(false);
  const previewBook = useMemo(
    () => (book ? { ...book, bids: book.bids.slice(0, 3), asks: book.asks.slice(0, 3) } : null),
    [book],
  );
  const quoteOrigin = row?.instrumentId === "SIM:LEGACY" || mode === "legacy" ? "Internal simulated book" : sourceLabel(row?.source ?? null);
  const portfolio = useWorkstation(state => state.portfolio);
  const strategies = useWorkstation(state => state.strategies);
  const activity = useWorkstation(state => state.activity);
  const exchanges = useMemo(() => {
    const counts = new Map<string, { total: number; ok: number }>();
    for (const quote of rows) {
      const summary = counts.get(quote.exchange) ?? { total: 0, ok: 0 };
      summary.total++;
      if (quote.quality === "OK") summary.ok++;
      counts.set(quote.exchange, summary);
    }
    return [...counts];
  }, [rows]);
  const latestEvents = useMemo(() => [...activity].sort((a, b) => b.eventSeq - a.eventSeq).slice(0, 4), [activity]);
  return (
    <>
      <PageHeader title="Overview" subtitle="Local market state, paper activity, and system health in one view." />
      <div className="bento">
        <section className="panel quote-hero">
          <div className="section-heading">
            <div><div className="eyebrow">MARKET WATCH</div><h2>{row?.symbol ?? "No active instrument"}</h2></div>
            {row && <QualityBadge quality={row.quality} />}
          </div>
          {row ? (
            <div className="quote-summary">
              <div><span>{mode === "disconnected" ? "Last recorded price" : "Last price"}</span><strong>{row.lastPrice === null ? "—" : formatPrice(row.lastPrice, row.priceUnit)}</strong></div>
              <div><span>Source</span><strong>{sourceLabel(row.source)}</strong></div>
              <div><span>Exchange</span><strong>{row.exchange}</strong></div>
              <div><span>Volume</span><strong>{formatNumber(row.volume)}</strong></div>
            </div>
          ) : mode === "connecting" ? <LoadingState label="Loading market snapshot…" /> : <EmptyState title="No quote available" detail={mode === "disconnected" ? "Reconnect to the local market service." : "The market watch returned no instruments."} />}
          <div className="button-row">
            <button className="text-button" onClick={() => onNavigate("Market Watch")}>Open Market Watch →</button>
            <button className="text-button" onClick={() => onNavigate("Order Book")}>Inspect depth →</button>
            {mode === "v1" && row && <button className="text-button" aria-expanded={showHistory} onClick={() => setShowHistory(!showHistory)}>{showHistory ? "Hide history" : "Show price history"}</button>}
          </div>
        </section>
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">SYSTEM</div><h2>Service status</h2></div><StatusDot state={health?.state ?? "UNKNOWN"} /></div>
          <div className="health-copy">
            <strong>{health?.state ?? "UNKNOWN"}</strong>
            <span>{health?.message ?? "Waiting for the local service."}</span>
            <span>Storage: {health?.storage ?? "not reported"}</span>
          </div>
          {exchanges.length > 0 && <dl className="facts feed-health">{exchanges.map(([exchange, counts]) =>
            <div key={exchange} className="fact-row"><dt>{exchange} quotes</dt><dd>{counts.ok} of {counts.total} feeds OK</dd></div>
          )}</dl>}
          <button className="text-button" onClick={() => onNavigate("System Monitor")}>Inspect system →</button>
        </section>
      </div>
      {book && (book.bids.length > 0 || book.asks.length > 0) && <details className="panel overview-depth" onToggle={event => setShowDepth(event.currentTarget.open)}>
        <summary>Liquidity preview · first three levels per side</summary>
        {showDepth && previewBook && <BookDepth book={previewBook} />}
      </details>}
      {showHistory && mode === "v1" && row && <ChartPanel instrumentId={row.instrumentId} mode={mode} />}
      <MetricBand label="Market snapshot">
        <Metric label="Best bid" value={row?.bidPrice == null ? "—" : formatPrice(row.bidPrice, row.priceUnit)} tone="positive" detail={quoteOrigin} />
        <Metric label="Best ask" value={row?.askPrice == null ? "—" : formatPrice(row.askPrice, row.priceUnit)} tone="negative" detail={quoteOrigin} />
        <Metric label="Spread" value={row?.spread == null ? "—" : formatPrice(row.spread, row.priceUnit)} detail={row?.priceUnit === "TICKS" ? "Price ticks" : "Quoted price difference"} />
        <Metric label="Recent executions" value={book ? formatNumber(trades.length) : "—"} detail={mode === "disconnected" ? "Last recorded history" : "Bounded recent history"} />
      </MetricBand>
      <section className="panel">
        <div className="section-heading">
          <div><div className="eyebrow">RECENT PAPER EXECUTIONS</div><h2>Time and sales</h2></div>
          <button className="text-button" onClick={() => onNavigate("Executions")}>All executions →</button>
        </div>
        <TradeTable trades={recentTrades} unit={book?.priceUnit ?? "TICKS"} />
      </section>
      <div className="bento overview-detail">
        <section className="panel">
          <div className="section-heading"><h2>Recent activity</h2></div>
          <ActivityList records={latestEvents} />
        </section>
        <section className="panel">
          <div className="section-heading"><h2>Paper account</h2></div>
          <div className="quote-summary">
            <div><span>Equity</span><strong>{formatMoney(portfolio?.equityMicro)}</strong></div>
            <div><span>Account</span><strong>{portfolio?.accountId ?? "Unavailable"}</strong></div>
          </div>
          {strategies.length > 0 && <ul className="strategy-summary">{strategies.slice(0, 4).map(strategy =>
            <li key={strategy.id}><span>{strategy.name}</span><strong>{strategy.state}</strong></li>)}</ul>}
          <div className="button-row">
            <button className="text-button" onClick={() => onNavigate("Portfolio & Risk")}>Portfolio &amp; Risk →</button>
            <button className="text-button" onClick={() => onNavigate("Strategy Lab")}>Strategies{strategies.length ? " (" + strategies.length + ")" : ""} →</button>
          </div>
        </section>
      </div>
    </>
  );
});

const ActiveOrders = memo(function ActiveOrders({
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

const MarketWatchWorkspace = memo(function MarketWatchWorkspace({
  filter,
  onSelect,
  onClearFilter, onFilter,
}: {
  onFilter: (value: string) => void;
  filter: string;
  onSelect: (id: string) => void;
  onClearFilter: () => void;
}) {
  const marketWatch = useWorkstation((state) => state.marketWatch);
  const selectedInstrumentId = useWorkstation((state) => state.selectedInstrumentId);
  const filteredRows = useMemo(() => {
    const query = filter.trim().toLowerCase();
    return marketWatch.filter((row) =>
      query.length === 0 || row.symbol.toLowerCase().includes(query) || row.exchange.toLowerCase().includes(query) || row.instrumentId.toLowerCase().includes(query),
    );
  }, [filter, marketWatch]);

  return (
    <>
      <PageHeader title="Market Watch" subtitle="Instrument quotes with source, quality and event freshness." />
      <MarketWatch
        filter={filter} onFilter={onFilter}
        rows={filteredRows}
        selected={selectedInstrumentId}
        onSelect={onSelect}
        emptyState={marketWatch.length > 0 ? (
          <EmptyState
            title="No instruments match this filter"
            detail="Try a different symbol or exchange, or clear the current filter."
            action={<button className="text-button" type="button" onClick={onClearFilter}>Clear filter</button>}
          />
        ) : undefined}
      />
    </>
  );
});

function InstrumentHeader({ title }: { title: string }) {
  const rows = useWorkstation(state => state.marketWatch);
  const selected = useWorkstation(state => state.selectedInstrumentId);
  const select = useWorkstation(state => state.setSelectedInstrument);
  const active = rows.find(row => row.instrumentId === selected);
  return <PageHeader title={title} subtitle={active ? active.exchange + " · " + active.instrumentId : "Select an instrument from Market Watch."}
    action={rows.length > 0 && <label className="instrument-picker">Instrument
      <select value={selected ?? ""} onChange={event => select(event.target.value)}>
        {!active && <option value="">Select instrument</option>}
        {rows.map(row => <option key={row.instrumentId} value={row.instrumentId}>{row.symbol} · {row.instrumentId}</option>)}
      </select>
    </label>} />;
}

const InstrumentWorkstation = memo(function InstrumentWorkstation({
  onMessage,
}: {
  onMessage: (message: string, error?: boolean) => void;
}) {
  const selectedInstrumentId = useWorkstation((state) => state.selectedInstrumentId);
  const book = useWorkstation((state) => state.book);
  const mode = useWorkstation((state) => state.mode);
  const trades = useWorkstation((state) => state.trades);
  const recentTrades = useMemo(() => trades.filter(trade => trade.instrumentId === selectedInstrumentId).sort((a, b) => b.tradeId - a.tradeId).slice(0, 20), [trades, selectedInstrumentId]);

  return (
    <>
      <InstrumentHeader title="Instrument Workstation" />
      <div className="workstation-grid">
        <div className="stack">
          <ChartPanel instrumentId={selectedInstrumentId} mode={mode} />
          <section className="panel">
            <div className="section-heading"><div><div className="eyebrow">TIME AND SALES</div><h2>Recent executions</h2></div></div>
            <TradeTable trades={recentTrades} unit={book?.priceUnit ?? "TICKS"} />
          </section>
        </div>
        <div className="stack">
          <BookDepth book={book} />
          <OrderTicket key={mode + ":" + selectedInstrumentId} mode={mode} instrumentId={selectedInstrumentId} onMessage={onMessage} />
          {mode === "v1" && selectedInstrumentId && <InstrumentDetails key={selectedInstrumentId} id={selectedInstrumentId} />}
        </div>
      </div>
    </>
  );
});

const OrdersScreen = memo(function OrdersScreen({
  onMessage,
}: {
  onMessage: (message: string, error?: boolean) => void;
}) {
  const book = useWorkstation((state) => state.book);
  const mode = useWorkstation((state) => state.mode);
  return (
    <>
      <PageHeader title="Order Book" subtitle="External observed liquidity and internal simulated liquidity are kept separate." />
      <p className="body-copy">{mode === "legacy" ? "Depth and queue sizes come from the internal simulation book." : "Best prices come from the instrument snapshot. Depth appears when the gateway supplies price levels."}</p>
      <div className="large-book"><BookDepth book={book} /></div>
      <section className="panel">
        <div className="section-heading"><div><div className="eyebrow">INTERNAL CLOB</div><h2>Active resting queue</h2></div><span className="quiet-label">{book ? formatNumber(book.restingOrders.length) + " resting orders" : "Awaiting snapshot"}</span></div>
        {book ? <ActiveOrders orders={book.restingOrders} unit={book.priceUnit} mode={mode} onMessage={onMessage} /> : <p className="table-empty">Working orders require a book snapshot.</p>}
      </section>
    </>
  );
});

const StrategyLab = memo(function StrategyLab() {
  const strategies = useWorkstation((state) => state.strategies);
  const status = useWorkstation((state) => state.optionalStatus.strategies);
  const mode = useWorkstation(state => state.mode);
  return (
    <>
      <PageHeader title="Strategy Lab" subtitle="Inspect strategy lifecycle state; order intents remain subject to server risk controls." />
      {status === "unavailable" && <section className="panel"><EndpointNotice endpoint="/api/v1/strategies" />
        {mode === "v1" && <button className="subtle-button" onClick={() => void useWorkstation.getState().refresh({ forceV1Probe: true })}>Retry strategy catalog</button>}</section>}
      {mode === "connecting" || (mode === "v1" && !status && !strategies.length) ? <LoadingState label="Loading strategies…" /> : status === "unavailable" ? null : strategies.length === 0 ? (
        <EmptyState title="No strategies reported" detail="Strategy controls appear when the server reports a strategy definition." />
      ) : (
        <div className="panel table-panel"><div className="table-scroll" role="region" aria-label="Strategy lifecycle" tabIndex={0}><table><thead><tr><th>Strategy</th><th>Version</th><th>Lifecycle</th><th>Last signal</th><th>Last error</th><th>Controls</th></tr></thead><tbody>
          {strategies.map((strategy) => <tr key={strategy.id}><th scope="row">{strategy.name}<small>{strategy.id}</small></th><td>{strategy.version}</td><td>{strategy.state}</td><td>{strategy.lastSignal ?? "—"}</td><td>{strategy.error ?? "—"}</td><td><StrategyControls id={strategy.id} state={strategy.state} /></td></tr>)}
        </tbody></table></div></div>
      )}
      <section className="panel info-panel">
        <div className="eyebrow">Strategy model reference</div>
        <p>SMA crossover · RSI mean reversion · Bollinger bands · Intraday VWAP reversion · Momentum breakout · Order-book imbalance</p>
        <small>The catalog above reports which definitions the connected service can run.</small>
      </section>
    </>
  );
});

function StrategyControls({ id, state }: { id: string; state: string }) {
  const mode = useWorkstation(state => state.mode);
  const [message, setMessage] = useState("");
  const [busy, setBusy] = useState(false);
  async function command(action: string) {
    setBusy(true);
    try {
      await fetchOptional("/api/v1/strategies/" + encodeURIComponent(id) + "/commands", {
        method: "POST",
        body: JSON.stringify({ action }),
      });
      setMessage("Command accepted");
      await useWorkstation.getState().refreshOptional(true);
    } catch (error) {
      setMessage(error instanceof Error ? error.message : "Command unavailable");
    } finally {
      setBusy(false);
    }
  }
  const paused = state === "PAUSED";
  const canStart = ["CREATED", "CONFIGURED", "VALIDATED", "STOPPED"].includes(state);
  return <div className="button-row">
    <button className="subtle-button" disabled={busy || mode !== "v1" || !(paused || canStart)}
      onClick={() => void command(paused ? "resume" : "start")}>{paused ? "Resume" : "Start"}</button>
    <button className="subtle-button" disabled={busy || mode !== "v1" || state !== "RUNNING"}
      onClick={() => void command("pause")}>Pause</button>
    <span role="status" className="quiet-label">{message}</span>
  </div>;
}

const PaperTrading = memo(function PaperTrading({
  onMessage,
}: {
  onMessage: (message: string, error?: boolean) => void;
}) {
  const book = useWorkstation((state) => state.book);
  const mode = useWorkstation((state) => state.mode);
  const trades = useWorkstation((state) => state.trades);
  const portfolio = useWorkstation(state => state.portfolio);
  const [busy, setBusy] = useState(false);
  async function reset(seed: boolean) {
    if (mode !== "legacy" || !window.confirm(seed ? "Replace the current simulation book with demo orders?" : "Clear the current simulation book and execution history?")) return;
    setBusy(true);
    try {
      await resetSimulation(seed);
      await useWorkstation.getState().refresh();
      onMessage(seed ? "Seeded the synthetic demo book." : "Cleared the legacy simulation book.");
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Simulation reset failed.", true);
    } finally {
      setBusy(false);
    }
  }
  return (
    <>
      <PageHeader title="Paper Trading" subtitle="Every order and fill in this workspace is simulated; no broker order path is present." />
      <div className="paper-grid">
        <OrderTicket key={mode + ":" + book?.instrumentId} mode={mode} instrumentId={book?.instrumentId ?? null} onMessage={onMessage} />
        {mode === "legacy" ? <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">SIMULATION CONTROLS</div><h2>Internal CLOB session</h2></div><span className="sim-tag">PAPER ONLY</span></div>
          <p className="body-copy">The live market-data gateway and paper account ledger are separate from this compatibility CLOB.</p>
          <div className="button-row">
            <button className="subtle-button" disabled={busy || mode !== "legacy"} onClick={() => void reset(true)}>Seed demo book</button>
            <button className="subtle-button danger-button" disabled={busy || mode !== "legacy"} onClick={() => void reset(false)}>Reset empty book</button>
          </div>
          <div className="inline-notice">The compatibility session accepts limit and market orders.</div>
        </section> : <section className="panel">
          <div className="section-heading"><h2>Paper account</h2><span className="sim-tag">PAPER ONLY</span></div>
          {portfolio && mode === "v1" ? <dl className="facts">
            <div className="fact-row"><dt>Account</dt><dd>{portfolio.accountId}</dd></div>
            <div className="fact-row"><dt>Cash balance</dt><dd>{formatMoney(portfolio.cashMicro)}</dd></div>
            <div className="fact-row"><dt>Equity</dt><dd>{formatMoney(portfolio.equityMicro)}</dd></div>
            <div className="fact-row"><dt>Fees paid</dt><dd>{formatMoney(portfolio.feesMicro)}</dd></div>
          </dl> : <EmptyState title="Awaiting account ledger" detail="Balances appear when the local service supplies an account snapshot." />}
        </section>}
      </div>
      <section className="panel">
        <div className="section-heading"><div><div className="eyebrow">OPEN ORDERS</div><h2>Working order blotter</h2></div><span className="quiet-label">FIFO sequence is preserved by the C++ engine</span></div>
        {book ? <ActiveOrders orders={book.restingOrders} unit={book.priceUnit} mode={mode} onMessage={onMessage} /> : <p className="table-empty">Working orders require a book snapshot.</p>}
      </section>
      <section className="panel">
        <div className="section-heading"><div><div className="eyebrow">EXECUTION BLOTTER</div><h2>Paper fills</h2></div></div>
        <TradeTable trades={trades} unit={book?.priceUnit ?? "TICKS"} />
      </section>
    </>
  );
});

function ExecutionHistory({ trades, unit }: { trades: TradeRecord[]; unit: PriceUnit }) {
  const [side, setSide] = useState("ALL");
  const filtered = useMemo(() => trades
    .filter(trade => side === "ALL" || trade.aggressorSide === side)
    .sort((a, b) => b.tradeId - a.tradeId), [trades, side]);
  return <>
    <div className="blotter-toolbar">
      <label>Aggressor <select value={side} onChange={event => setSide(event.target.value)}>
        <option value="ALL">All sides</option><option value="BUY">Buy</option><option value="SELL">Sell</option>
      </select></label>
      <span>{formatNumber(filtered.length)} of {formatNumber(trades.length)} fills</span>
    </div>
    {trades.length > 0 && !filtered.length ? <EmptyState title="No matching executions" detail="There are no recorded fills for this side."
      action={<button className="text-button" onClick={() => setSide("ALL")}>Show all sides</button>} />
      : <TradeTable trades={filtered} unit={unit} />}
  </>;
}

function TradingRecords({ workspace, onMessage }: {
  workspace: "Orders" | "Executions" | "Charts";
  onMessage: (message: string, error?: boolean) => void;
}) {
  const mode = useWorkstation(state => state.mode);
  const book = useWorkstation(state => state.book);
  const trades = useWorkstation(state => state.trades);
  const selectedId = useWorkstation(state => state.selectedInstrumentId);
  return <>
    <InstrumentHeader title={workspace} />
    {workspace === "Charts" ? <ChartPanel expanded instrumentId={selectedId} mode={mode} /> : <section className="panel">
      <div className="section-heading"><h2>{workspace === "Orders" ? "Working orders" : "Paper fills"}</h2></div>
      {workspace === "Executions" ? <ExecutionHistory trades={trades.filter(trade => trade.instrumentId === selectedId)} unit={book?.priceUnit ?? "TICKS"} />
        : book ? <ActiveOrders orders={book.restingOrders} mode={mode} unit={book.priceUnit} onMessage={onMessage} />
        : <EmptyState title="Awaiting order snapshot" detail="Working orders appear when the book is available." />}
    </section>}
  </>;
}

function pnlTone(value?: number | null) {
  if (!value) return "neutral";
  return value < 0 ? "negative" : "positive";
}

function EndpointNotice({ endpoint }: { endpoint: string }) {
  return <div className="inline-notice">Data unavailable from <code>{endpoint}</code>.</div>;
}

function LoadingState({ label }: { label: string }) {
  return <div className="loading-state" role="status">
    <span>{label}</span><div className="loading-lines" aria-hidden="true"><i /><i /><i /></div>
  </div>;
}

const PortfolioRisk = memo(function PortfolioRisk({
  onMessage,
}: {
  onMessage: (message: string, error?: boolean) => void;
}) {
  const portfolio = useWorkstation((state) => state.portfolio);
  const risk = useWorkstation((state) => state.risk);
  const mode = useWorkstation((state) => state.mode);
  const riskStatus = useWorkstation((state) => state.optionalStatus.risk);
  const readOnly = useReadOnlyPaperAccount();
  const portfolioStatus = useWorkstation((state) => state.optionalStatus.portfolio);
  const [busy, setBusy] = useState(false);

  async function killSwitch() {
    if (!window.confirm("Latch the paper-trading kill switch and stop new simulated orders?")) return;
    setBusy(true);
    try {
      await fetchOptional("/api/v1/kill-switch", {
        method: "POST",
        body: JSON.stringify({ scope: "GLOBAL", reason: "Operator action from workstation" }),
      });
      onMessage("Paper kill switch latched.");
      await useWorkstation.getState().refresh({ forceV1Probe: true });
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Kill switch endpoint is unavailable.", true);
    } finally {
      setBusy(false);
    }
  }
  return (
    <>
      <PageHeader title="Portfolio & Risk" subtitle="Account state uses ledger postings and conservative bid/ask marks." action={readOnly
        ? <span className="quiet-label">Read-only paper account</span>
        : <button className="danger-button primary-button" onClick={() => void killSwitch()} disabled={busy || mode !== "v1" || risk?.killSwitch === true}>{risk?.killSwitch ? "Kill switch latched" : "Emergency kill switch"}</button>} />
      {risk?.killSwitch && <div className="inline-notice" role="status">The paper kill switch is latched. New simulated orders are blocked.</div>}
      {!portfolio && portfolioStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/portfolio/1" />}
      {!risk && riskStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/risk/1" />}
      <MetricBand label="Paper account snapshot">
        <Metric label="Cash balance" value={portfolio ? formatMoney(portfolio.cashMicro) : "—"} detail={portfolio ? "Account " + portfolio.accountId : "No account data"} />
        <Metric label="Equity" value={formatMoney(portfolio?.equityMicro)} detail={portfolio?.equityMicro == null ? "Account valuation unavailable" : "Ledger valuation"} />
        <Metric label="Realized P&L" value={portfolio ? formatMoney(portfolio.realizedPnlMicro) : "—"} tone={pnlTone(portfolio?.realizedPnlMicro)} />
        <Metric label="Unrealized P&L" tone={pnlTone(portfolio?.unrealizedPnlMicro)} value={portfolio ? formatMoney(portfolio.unrealizedPnlMicro) : "—"} detail={portfolio ? "Account ledger" : "No ledger snapshot"} />
      </MetricBand>
      <div className="bento">
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">POSITIONS</div><h2>Position ledger</h2></div>{portfolio && <span className="quiet-label">Fees paid · {formatMoney(portfolio.feesMicro)}</span>}</div>
          {portfolio?.positions.length ? (
            <div className="table-scroll" role="region" aria-label="Positions" tabIndex={0}><table><thead><tr><th>Instrument</th><th>Qty</th><th>Average cost</th><th>Mark</th><th>Mark source</th></tr></thead><tbody>
              {portfolio.positions.map((position) => <tr key={position.instrumentId}><td>{position.instrumentId}</td><td className="mono">{formatNumber(position.quantity)}</td><td>{formatMoney(position.averageCostMicro)}</td><td>{formatMoney(position.markMicro)}</td><td>{position.markSource || "—"}</td></tr>)}
            </tbody></table></div>
          ) : <EmptyState title={portfolio ? "No open positions" : "No position snapshot"} detail={portfolio ? "The account ledger reports no open exposure." : "Positions appear when the ledger is available."} />}
        </section>
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">RISK GATES</div><h2>Limit utilization</h2></div><span className={risk?.killSwitch ? "quality-badge stale" : risk?.killSwitch === false ? "quality-badge ok" : "quality-badge"}>{risk?.killSwitch ? "KILL SWITCH ON" : risk?.killSwitch === false ? "KILL SWITCH OFF" : "STATUS UNKNOWN"}</span></div>
          {risk?.limits.length ? <div className="limit-list">{risk.limits.map((limit) => <div className="limit-row" key={limit.name}><div><strong>{limit.name}</strong><span>{limit.unit === "micro-INR" ? formatMoney(limit.used) : formatMeasurement(limit.used)} / {limit.unit === "micro-INR" ? formatMoney(limit.limit) : formatMeasurement(limit.limit) + " " + limit.unit}</span></div>{limit.used !== null && limit.limit !== null && limit.limit > 0 && <div className="limit-track"><span style={{ width: Math.min(100, Math.max(0, limit.used / limit.limit * 100)) + "%" }} /></div>}</div>)}</div> : <EmptyState title="Risk limits unavailable" detail="No utilization values are presented until the risk service responds." />}
        </section>
      </div>
      {risk?.rejections.length ? <section className="panel"><div className="section-heading"><div><div className="eyebrow">RISK EVENTS</div><h2>Recent rejections</h2></div></div><div className="event-list">{[...risk.rejections].sort((a, b) => b.eventSeq - a.eventSeq).map((entry, index) => <div className="event-row" key={entry.eventSeq + ":" + index}><span className="mono quiet">#{entry.eventSeq}</span><span className="event-type reject">{entry.code}</span>{entry.message !== entry.code && <div className="event-copy"><span>{entry.message}</span></div>}</div>)}</div></section> : null}
    </>
  );
});

interface QueuedRun {
  id: string;
  dataset: string;
  strategy: string;
  datasetId: string;
  datasetHash: string;
  strategyId: string;
  strategyVersion?: string;
}

const Backtesting = memo(function Backtesting({
  onMessage, runs, onQueued, onInspect,
}: {
  runs: QueuedRun[];
  onQueued: (run: QueuedRun) => void;
  onInspect: (id: string) => void;
  onMessage: (message: string, error?: boolean) => void;
}) {
  const { target: researchWorld } = useSandboxSelection();
  const datasets = useWorkstation((state) => state.datasets);
  const datasetStatus = useWorkstation((state) => state.optionalStatus.datasets);
  const strategies = useWorkstation((state) => state.strategies);
  const strategyStatus = useWorkstation((state) => state.optionalStatus.strategies);
  const [dataset, setDataset] = useState("");
  const selectedDataset = datasets.find(item => item.id === dataset);
  const mode = useWorkstation(state => state.mode);
  const [strategy, setStrategy] = useState("");
  const [busy, setBusy] = useState(false);
  useEffect(() => {
    if (!strategies.some((item) => item.id === strategy)) setStrategy(strategies[0]?.id ?? "");
  }, [strategies, strategy]);
  useEffect(() => {
    if (dataset && !datasets.some((item) => item.id === dataset)) setDataset("");
  }, [datasets, dataset]);

  async function run(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!selectedDataset || !strategy || mode !== "v1" || busy) return;
    setBusy(true);
    try {
      const result = await fetchOptional<{ run_id: string }>("/api/v1/backtests", {
        method: "POST",
        body: JSON.stringify({
          dataset_id: dataset,
          strategy_id: strategy,
          split: "chronological",
          execution_model: "BAR_APPROXIMATION_MODEL",
        }),
      });
      if (!result.run_id) throw new Error("The server did not return a run identifier.");
      const definition = strategies.find(item => item.id === strategy);
      onQueued({ id: result.run_id, dataset: selectedDataset.label, strategy: definition?.name ?? strategy,
        datasetId: selectedDataset.id, datasetHash: selectedDataset.hash, strategyId: strategy, strategyVersion: definition?.version });
      onMessage("Backtest queued: " + result.run_id);
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Backtest endpoint unavailable.", true);
    } finally {
      setBusy(false);
    }
  }
  return (
    <>
      <PageHeader title="Backtesting" subtitle="Chronological runs enforce next-bar execution and preserve a reproducibility manifest." />
      <SandboxResearchLab key={researchWorld ? `${researchWorld.instanceId}:${researchWorld.routeId}` : "default"} />
      <div className="bento">
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">NEW RUN</div><h2>Backtest configuration</h2></div></div>
          {mode === "connecting" || (mode === "v1" && (!datasetStatus || !strategyStatus)) ? <LoadingState label="Loading backtest inputs…" />
            : mode !== "v1" ? <EmptyState title="Backtesting requires REST v1" detail="Connect the research gateway to load licensed datasets and strategy definitions." />
            : datasetStatus === "unavailable" || strategyStatus === "unavailable" ? <div>
              {datasetStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/datasets" />}
              {strategyStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/strategies" />}
              <button className="subtle-button" onClick={() => void useWorkstation.getState().refresh({ forceV1Probe: true })}>Retry research inputs</button>
            </div> : datasets.length === 0 ? <EmptyState title="No licensed dataset is indexed" detail="Import a permitted local dataset before starting a run." /> : strategies.length === 0 ? <EmptyState title="No strategy is available" detail="A strategy definition from the local strategy API is required before a backtest can be queued." /> : (
            <form className="ticket-form" onSubmit={(event) => void run(event)}>
              <label>Dataset<select value={dataset} onChange={(event) => setDataset(event.target.value)} required><option value="">Select dataset</option>{datasets.map((item) => <option value={item.id} key={item.id}>{item.label} · {item.license}</option>)}</select></label>
              {selectedDataset && <dl className="facts">
                <dt>Source</dt><dd>{sourceLabel(selectedDataset.source)}</dd>
                <dt>Coverage</dt><dd>{selectedDataset.range || "Unavailable"}</dd>
                <dt>Dataset hash</dt><dd>{selectedDataset.hash || "Unavailable"}</dd>
              </dl>}
              <label>Strategy<select value={strategy} onChange={(event) => setStrategy(event.target.value)} required><option value="">Select strategy</option>{strategies.map((item) => <option value={item.id} key={item.id}>{item.name} · {item.version}</option>)}</select></label>
              <div className="model-note"><span className="eyebrow">EXECUTION MODEL</span><strong>Bar-based approximation</strong><small>Next-bar execution · only model supported by this backtest engine</small></div>
              <button className="primary-button" type="submit" disabled={busy || !selectedDataset || !strategy || mode !== "v1"}>{busy ? "Queueing…" : "Run backtest"}</button>
            </form>
          )}
        </section>
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">RUN HISTORY</div><h2>Results and manifests</h2></div></div>
          {runs.length ? <ul className="queued-runs">{runs.map(run => <li key={run.id}>
            <strong>{run.id}</strong><span>{run.dataset} · {run.strategy}</span>
            <details className="run-inputs"><summary>Submitted inputs</summary>
              <dl className="facts"><dt>Dataset ID</dt><dd>{run.datasetId}</dd><dt>Dataset hash</dt><dd>{run.datasetHash || "Unavailable"}</dd>
                <dt>Strategy ID</dt><dd>{run.strategyId}</dd><dt>Strategy version</dt><dd>{run.strategyVersion || "Unavailable"}</dd></dl>
            </details>
            <button className="text-button" aria-label={"Inspect run " + run.id} onClick={() => onInspect(run.id)}>Inspect results →</button>
          </li>)}</ul>
            : <EmptyState title="No run queued in this session" detail="Queue a run here or inspect a stored run by ID in Analytics." />}
        </section>
      </div>
    </>
  );
});

const Replay = memo(function Replay() {
  const mode = useWorkstation((state) => state.mode);
  const [session, setSession] = useState("");
  const [speed, setSpeed] = useState("1x");
  const [eventSequence, setEventSequence] = useState("");
  const [busyAction, setBusyAction] = useState<string | null>(null);
  const sessionHint = "Enter a stored session ID. The local replay API validates availability when a command is sent.";
  const [message, setMessage] = useState(sessionHint);
  const [commandFailed, setCommandFailed] = useState(false);
  const sessionReady = mode === "v1" && session.trim().length > 0;

  async function command(action: string, extra: Record<string, unknown> = {}) {
    if (mode !== "v1") {
      setMessage("Replay controls require the REST v1 API; the current server mode does not support them.");
      return;
    }
    if (!session.trim()) {
      setMessage("Enter a stored session ID before controlling replay.");
      return;
    }
    if (busyAction) return;
    setCommandFailed(false);
    setBusyAction(action);
    try {
      await fetchOptional("/api/v1/replay/" + encodeURIComponent(session.trim()) + "/commands", {
        method: "POST",
        body: JSON.stringify({ action, ...extra }),
      });
      setMessage("Replay command accepted: " + action);
    } catch (error) {
      setCommandFailed(true);
      setMessage(error instanceof Error ? error.message : "Replay endpoint unavailable.");
    } finally {
      setBusyAction(null);
    }
  }
  const seekSequence = Number(eventSequence);
  const seekReady = eventSequence.trim().length > 0 && Number.isSafeInteger(seekSequence) && seekSequence >= 0;
  const sessionStatus = mode !== "v1" ? mode === "legacy" ? "LEGACY MODE" : mode.toUpperCase() : session.trim() ? "SESSION ID ENTERED" : "NO SESSION";
  return (
    <>
      <PageHeader title="Market Replay" subtitle="Play recorded events on a virtual clock without modifying the source session." />
      <section className="panel replay-panel">
        <div className="section-heading"><div><div className="eyebrow">REPLAY TRANSPORT</div><h2>Deterministic session</h2></div><span className="quality-badge">{sessionStatus}</span></div>
        {mode !== "v1" && <div className="inline-notice">Replay commands are unavailable until the REST v1 service is connected.</div>}
        <label>Session ID<input value={session} disabled={busyAction !== null} onChange={(event) => { setSession(event.target.value); setMessage(sessionHint); setCommandFailed(false); }} placeholder="Stored .blog or imported session ID" autoComplete="off" /></label>
        <div className="replay-groups"><fieldset><legend>Playback</legend><div className="transport-controls">
          <button className="subtle-button" type="button" onClick={() => void command("play")} disabled={!sessionReady || busyAction !== null}>{busyAction === "play" ? "Starting…" : "Play"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("pause")} disabled={!sessionReady || busyAction !== null}>{busyAction === "pause" ? "Pausing…" : "Pause"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("step")} disabled={!sessionReady || busyAction !== null}>{busyAction === "step" ? "Stepping…" : "Step +1 event"}</button>
        </div></fieldset><fieldset><legend>Playback rate</legend><div className="transport-controls">
          <label>Speed<select disabled={!sessionReady || busyAction !== null} value={speed} onChange={(event) => setSpeed(event.target.value)}><option>1x</option><option>5x</option><option>10x</option><option>MAX</option></select></label>
          <button className="subtle-button" type="button" onClick={() => void command("speed", { speed })} disabled={!sessionReady || busyAction !== null}>{busyAction === "speed" ? "Applying…" : "Apply speed"}</button>
        </div>
        </fieldset><fieldset><legend>Event navigation</legend><div className="seek-controls">
          <label>Target event sequence<input disabled={!sessionReady || busyAction !== null} type="number" min="0" step="1" inputMode="numeric" value={eventSequence} onChange={(event) => setEventSequence(event.target.value)} placeholder="Enter an event sequence" /></label>
          <button className="subtle-button" type="button" onClick={() => void command("seek", { position: seekSequence })} disabled={!sessionReady || !seekReady || busyAction !== null}>{busyAction === "seek" ? "Seeking…" : "Seek to event"}</button>
        </div>
        </fieldset></div>
        <p className={commandFailed ? "inline-notice" : "body-copy"} role={commandFailed ? "alert" : "status"}>{message}</p>
      </section>
    </>
  );
});

const Analytics = memo(function Analytics({ queuedRun }: { queuedRun: string }) {
  const mode = useWorkstation(state => state.mode);
  return (
    <>
      <PageHeader title="Analytics" subtitle="Performance metrics are calculated from completed paper or backtest ledgers." />
      <RunResults initialId={queuedRun} connected={mode === "v1"} />
      <MetricReference />
    </>
  );
});

const DataSources = memo(function DataSources() {
  const rows = useWorkstation(state => state.marketWatch);
  const mode = useWorkstation((state) => state.mode);
  const [sources, setSources] = useState<Array<{ id: string; name: string; state: string; source: string; quality: string; subscriptions?: number }>>([]);
  const [status, setStatus] = useState<"loading" | "ready" | "unavailable">("loading");
  const [attempt, setAttempt] = useState(0);
  useEffect(() => {
    if (mode !== "v1") {
      setSources([]);
      setStatus(mode === "connecting" ? "loading" : "unavailable");
      return;
    }
    setStatus("loading");
    const controller = new AbortController();
    void fetchOptional<{ providers: typeof sources }>("/api/v1/data-sources", { signal: controller.signal }).then((response) => {
      if (!Array.isArray(response?.providers) || !response.providers.every(provider =>
        typeof provider?.id === "string" && typeof provider.name === "string" && typeof provider.quality === "string")) {
        throw new Error("Provider inventory unavailable");
      }
      if (!controller.signal.aborted) {
        setSources(response.providers);
        setStatus("ready");
      }
    }).catch(() => {
      if (!controller.signal.aborted) setStatus("unavailable");
    });
    return () => controller.abort();
  }, [mode, attempt]);
  return (
    <>
      <PageHeader title="Data Sources" subtitle="Provider connectivity is separate from internal simulated liquidity." />
      {mode === "connecting" || (mode === "v1" && status === "loading") ? <LoadingState label="Loading provider inventory…" />
        : status === "unavailable" ? <section className="panel"><EndpointNotice endpoint="/api/v1/data-sources" />
          {mode === "v1" && <button className="subtle-button" onClick={() => setAttempt(value => value + 1)}>Retry providers</button>}</section>
        : sources.length === 0 ? <EmptyState title="No provider adapters connected" detail="Synthetic and recorded data remain available offline; provider credentials are never displayed." /> : (
        <section className="panel table-panel"><div className="table-scroll" role="region" aria-label="Provider inventory" tabIndex={0}><table><thead><tr><th>Provider</th><th>State</th><th>Source type</th><th>Quality</th><th>Subscriptions</th></tr></thead><tbody>{sources.map((source) => <tr key={source.id}><td>{source.name}</td><td>{source.state}</td><td>{source.source}</td><td><QualityBadge quality={source.quality as FeedQualityState} /></td><td>{formatNumber(source.subscriptions)}</td></tr>)}</tbody></table></div></section>
      )}
      <section className="panel table-panel">
        <div className="section-heading"><h2>Quote provenance</h2><span className="quiet-label">{mode === "disconnected" ? "Last recorded snapshot" : "Market snapshot"}</span></div>
        {rows.length ? <div className="table-scroll" role="region" aria-label="Quote provenance" tabIndex={0}>
          <table><thead><tr><th>Instrument</th><th>Exchange</th><th>Source</th><th>Feed</th><th>Event time (ms)</th><th>Receive time (ms)</th></tr></thead>
            <tbody>{rows.map(row => <tr key={row.instrumentId}><th scope="row">{row.symbol}<small>{row.instrumentId}</small></th>
              <td>{row.exchange}</td><td>{sourceLabel(row.source)}</td><td><QualityBadge quality={row.quality} /></td>
              <td>{formatEventTime(row.eventTimeNs)}</td><td>{formatEventTime(row.receiveTimeNs)}</td></tr>)}</tbody></table>
        </div> : <p className="table-empty">Awaiting instrument quotes.</p>}
      </section>
    </>
  );
});

const SystemMonitor = memo(function SystemMonitor() {
  const mode = useWorkstation((state) => state.mode);
  const metrics = useWorkstation((state) => state.systemMetrics);
  const activity = useWorkstation((state) => state.activity);
  const streamEventCount = useWorkstation((state) => state.streamEvents.length);
  const streamConnected = useWorkstation((state) => state.streamConnected);
  const lastEventSeq = useWorkstation((state) => state.lastEventSeq);
  const replayGapDetected = useWorkstation((state) => state.replayGapDetected);
  const status = useWorkstation((state) => state.optionalStatus.systemMetrics);
  const restOnly = useWorkstation(state => state.health?.websocketAvailable === false);
  const streamDotState = streamConnected ? "OK" : restOnly ? "DEGRADED" : "ERROR";
  const streamLabel = streamConnected
    ? "Stream connected"
    : mode === "legacy"
      ? "Stream unavailable in legacy mode"
      : restOnly ? "REST polling · gateway has no stream" : "Stream disconnected";
  return (
    <>
      <PageHeader title="System Monitor" subtitle="Pipeline timings and queue health come from measured local telemetry." />
      <section className="panel stream-status">
        <div><StatusDot state={streamDotState} /><strong role="status">{streamLabel}</strong></div>
        <span className="mono">Last event sequence: {lastEventSeq || "—"}</span>
        {replayGapDetected && <span className="warning-copy">Sequence recovery requested; REST snapshot reconciliation is in progress.</span>}
        <span className="quiet-label">Bounded event buffer · {streamEventCount}/{STREAM_EVENT_CAPACITY}</span>
      </section>
      {status === "unavailable" && <EndpointNotice endpoint="/api/v1/system/metrics" />}
      {metrics ? (
        <>
          <MetricBand label="Runtime counters"><Metric label="Event rate" value={metrics.eventRate === null ? "—" : formatNumber(metrics.eventRate) + " / s"} /><Metric label="Queue depth" value={formatNumber(metrics.queueDepth)} /><Metric label="Replacements" value={formatNumber(metrics.replacements)} /><Metric label="Dropped events" value={formatNumber(metrics.dropped)} tone={metrics.dropped ? "warning" : "neutral"} /></MetricBand>
          <section className="panel">
            <div className="section-heading"><h2>Event ordering</h2></div>
            <dl className="facts">
              <dt>Duplicates</dt><dd>{formatNumber(metrics.duplicates)}</dd>
              <dt>Out of order</dt><dd>{formatNumber(metrics.outOfOrder)}</dd>
            </dl>
          </section>
          <section className="panel table-panel"><div className="section-heading"><div><div className="eyebrow">T0–T10 PIPELINE</div><h2>Stage latency</h2></div><span className="quiet-label">Nanoseconds · monotonic clock</span></div>{metrics.stages.length ? <div className="table-scroll" role="region" aria-label="Pipeline latency" tabIndex={0}><table><thead><tr><th>Stage</th><th>p50 ns</th><th>p95 ns</th><th>p99 ns</th></tr></thead><tbody>{metrics.stages.map((stage) => <tr key={stage.name}><td>{stage.name}</td><td className="mono">{formatNumber(stage.p50Ns)}</td><td className="mono">{formatNumber(stage.p95Ns)}</td><td className="mono">{formatNumber(stage.p99Ns)}</td></tr>)}</tbody></table></div> : <p className="table-empty">No stage timings reported.</p>}</section>
        </>
      ) : <EmptyState title="No runtime telemetry" detail="Latency, queue, duplicate and ordering metrics remain unavailable until the system metrics endpoint responds." />}
      <section className="panel"><div className="section-heading"><div><div className="eyebrow">AUDIT TRAIL</div><h2>Recent system events</h2></div></div><ActivityList records={activity} /></section>
    </>
  );
});

const Settings = memo(function Settings() {
  const mode = useWorkstation((state) => state.mode);
  const health = useWorkstation((state) => state.health);
  return (
    <>
      <PageHeader title="Settings" subtitle="Runtime posture and credential handling for this local workstation." />
      <section className="panel settings-grid" aria-label="Runtime configuration">
        <div><div className="eyebrow">API MODE</div><strong>{mode.toUpperCase()}</strong><small>Schema-versioned REST with legacy CLOB compatibility fallback.</small></div>
        <div><div className="eyebrow">Workstation origin</div><strong>{window.location.origin}</strong><small>API requests use this origin. The default gateway bind is 127.0.0.1:8080.</small></div>
        <div><div className="eyebrow">SIMULATION</div><strong>Paper only</strong><small>No brokerage order placement is implemented.</small></div>
        <div><div className="eyebrow">HEALTH</div><strong>{health?.state ?? "UNKNOWN"}</strong><small>{health?.message ?? "No health response"}</small></div>
      </section>
      <section className="panel info-panel"><div className="eyebrow">CREDENTIALS</div><p>Provider tokens are loaded by the local service from environment or protected configuration and are never rendered in this page.</p></section>
    </>
  );
});

export default function App() {
  return <SandboxWorldProvider><AppContent /></SandboxWorldProvider>;
}

function AppContent() {
  const { target: selectedSandbox } = useSandboxSelection();
  const sandboxKey = selectedSandbox ? `${selectedSandbox.instanceId}:${selectedSandbox.routeId}` : "default";
  const mode = useWorkstation((state) => state.mode);
  const connected = useWorkstation((state) => state.connected);
  const error = useWorkstation((state) => state.error);
  const health = useWorkstation((state) => state.health);
  const lastUpdated = useWorkstation((state) => state.lastUpdated);
  const primarySource = useWorkstation(state => state.marketWatch.find(row => row.instrumentId === state.selectedInstrumentId)?.source ?? null);
  const quality = useWorkstation(state => state.marketWatch.find(row => row.instrumentId === state.selectedInstrumentId)?.quality ?? "DISCONNECTED");
  const refresh = useWorkstation((state) => state.refresh);
  const setSelected = useWorkstation((state) => state.setSelectedInstrument);
  const applyFrames = useWorkstation((state) => state.applyStreamFrames);
  const setStreamConnected = useWorkstation((state) => state.setStreamConnected);
  const [runs, setRuns] = useState<QueuedRun[]>([]);
  const [inspectedRun, setInspectedRun] = useState("");
  const rememberRun = useCallback((run: QueuedRun) => {
    setRuns(current => [run, ...current.filter(item => item.id !== run.id)].slice(0, 50));
  }, []);
  const [workspace, showWorkspace] = useState<WorkspaceName>(workspaceFromUrl);
  const [environment, showEnvironment] = useState<EnvironmentName>(() => environmentFromUrl(workspaceFromUrl()));
  const environmentRef = useRef(environment);
  environmentRef.current = environment;
  const setWorkspace = useCallback((next: WorkspaceName) => {
    const nextEnvironment = isSystemWorkspace(next) ? environmentRef.current : environmentForWorkspace(next);
    if (workspaceFromUrl() !== next || environmentFromUrl(next) !== nextEnvironment) {
      const url = new URL(window.location.href);
      url.searchParams.set("workspace", workspaceSlug(next));
      if (isSystemWorkspace(next)) url.searchParams.set("environment", environmentSlug(nextEnvironment));
      else url.searchParams.delete("environment");
      if (url.hash === "#main-content") url.hash = "";
      window.history.pushState(null, "", url);
    }
    showEnvironment(nextEnvironment);
    showWorkspace(next);
  }, []);
  useEffect(() => {
    const restore = () => {
      const restored = workspaceFromUrl();
      showWorkspace(restored);
      showEnvironment(environmentFromUrl(restored));
    };
    window.addEventListener("popstate", restore);
    return () => window.removeEventListener("popstate", restore);
  }, []);
  const [toast, setToast] = useState<{ message: string; error: boolean } | null>(null);
  const [filter, setFilter] = useState("");
  const content = useRef<HTMLDivElement>(null);
  const previousWorkspace = useRef(workspace);
  useEffect(() => {
    document.title = workspace + " · BASALT";
    if (previousWorkspace.current !== workspace) {
      if (document.scrollingElement) document.scrollingElement.scrollTop = 0;
      content.current?.focus({ preventScroll: true });
      previousWorkspace.current = workspace;
    }
  }, [workspace]);

  const pollActive = environment !== "Economy Sandbox" || isSystemWorkspace(workspace);
  useEffect(() => {
    if (!pollActive) return;
    void refresh();
    const interval = window.setInterval(() => void refresh(), 1_000);
    return () => window.clearInterval(interval);
  }, [refresh, pollActive]);

  useEffect(() => {
    if (environment === "Economy Sandbox" || mode !== "v1" || health?.websocketAvailable === false) {
      setStreamConnected(false);
      return;
    }
    return connectWebSocket(
      applyFrames,
      setStreamConnected,
      () => useWorkstation.getState().lastEventSeq,
      () => {
        useWorkstation.getState().markReplayGap();
        void refresh({ reconcile: true });
      },
    );
  }, [mode, health?.websocketAvailable, applyFrames, setStreamConnected, refresh, environment]);

  useEffect(() => {
    if (!toast) return;
    const timeout = window.setTimeout(() => setToast(null), 6_000);
    return () => window.clearTimeout(timeout);
  }, [toast]);

  const notify = useCallback((message: string, isError = false) => {
    setToast({ message, error: isError });
  }, []);

  const selectInstrument = useCallback((instrumentId: string) => {
    setSelected(instrumentId);
    setWorkspace("Instrument Workstation");
  }, [setSelected, setWorkspace]);

  function renderWorkspace() {
    switch (workspace) {
      case "Economy Sandbox":
      case "Sandbox Companies":
      case "Sandbox Exchange":
      case "Sandbox Ownership":
      case "Sandbox Events":
        return <Sandbox key={sandboxKey} view={SANDBOX_VIEWS[workspace]}
          onOpenExchange={() => setWorkspace("Sandbox Exchange")} onOpenEvents={() => setWorkspace("Sandbox Events")} />;
      case "Overview":
        return <Overview onNavigate={setWorkspace} />;
      case "Market Watch":
        return <MarketWatchWorkspace filter={filter} onFilter={setFilter} onSelect={selectInstrument} onClearFilter={() => setFilter("")} />;
      case "Instrument Workstation":
        return <InstrumentWorkstation onMessage={notify} />;
      case "Orders":
      case "Executions":
      case "Charts":
        return <TradingRecords workspace={workspace} onMessage={notify} />;
      case "Order Book":
        return <OrdersScreen onMessage={notify} />;
      case "Strategy Lab":
        return <StrategyLab />;
      case "Paper Trading":
        return <PaperTrading onMessage={notify} />;
      case "Portfolio & Risk":
        return <PortfolioRisk onMessage={notify} />;
      case "Backtesting":
        return <Backtesting onMessage={notify} runs={runs} onQueued={rememberRun} onInspect={id => { setInspectedRun(id); setWorkspace("Analytics"); }} />;
      case "Market Replay":
        return <Replay />;
      case "Chronos":
        return <Suspense fallback={<p role="status">Loading Chronos…</p>}><ChronosLab /></Suspense>;
      case "Economic Research":
        return <Suspense fallback={<p role="status">Loading local research tools…</p>}><AxiomLab /></Suspense>;
      case "Benchmarks":
        return <><PageHeader title="Benchmarks" subtitle="Measure matching-engine workloads on the local gateway." /><Benchmarks connected={connected} /></>;
      case "Analytics":
        return <Analytics queuedRun={inspectedRun} />;
      case "Data Sources":
        return <DataSources />;
      case "System Monitor":
        return <SystemMonitor />;
      case "Settings":
        return <Settings />;
    }
  }

  const sidebarStatusDot = !connected ? "ERROR" : health?.state ?? "UNKNOWN";
  const sidebarStatusText = !connected
    ? "Waiting for local service"
    : mode === "legacy"
      ? "Legacy CLOB compatibility"
      : health?.state === "OK" ? "Local service online" : "Service health · " + (health?.state ?? "UNKNOWN");

  return (
    <div className="app-shell">
      <a className="skip-link" href="#main-content">Skip to workspace content</a>
      <aside className="sidebar">
        <div className="brand">
          <div className="brand-mark">B</div>
          <div><strong>BASALT</strong><span>RESEARCH WORKSTATION</span></div>
        </div>
        <label className="environment-picker">Operating environment
          <select value={environment} onChange={event => {
            const value = event.target.value as EnvironmentName;
            setWorkspace(value === "Economy Sandbox" ? "Economy Sandbox" : value === "Real Markets" ? "Overview" : "Strategy Lab");
          }}>
            <option>Economy Sandbox</option><option>Real Markets</option><option>Research Laboratory</option>
          </select>
        </label>
        <label className="workspace-picker">Workspace
          <select value={workspace} onChange={event => setWorkspace(event.target.value as WorkspaceName)}>
            {NAV.filter(group => group.group === "SYSTEM" || group.items.some(item => environmentForWorkspace(item) === environment)).map(group => <optgroup label={group.group} key={group.group}>
              {group.items.map(item => <option key={item}>{item}</option>)}
            </optgroup>)}
          </select>
        </label>
        <nav aria-label="Workspaces">
          {NAV.filter(group => group.group === "SYSTEM" || group.items.some(item => environmentForWorkspace(item) === environment)).map((group) => (
            <div className="nav-group" key={group.group}>
              <div className="nav-heading">{group.group}</div>
              {group.items.map((item) => (
                <button
                  key={item}
                  className={"nav-item " + (workspace === item ? "selected" : "")}
                  onClick={() => setWorkspace(item)}
                  aria-current={workspace === item ? "page" : undefined}
                >
                  <span className="nav-indicator" />
                  {item}
                </button>
              ))}
            </div>
          ))}
        </nav>
        <div className="sidebar-footer">
          {environment === "Economy Sandbox" ? <small>Sandbox status is shown in the workspace.</small> : <>
            <div className="status-line"><StatusDot state={sidebarStatusDot} /><span>{sidebarStatusText}</span></div>
            <small>{health?.version ? "Gateway " + health.version : "Local gateway"} · {mode.toUpperCase()}</small>
          </>}
        </div>
      </aside>

      <main className={environment === "Economy Sandbox" ? "main-shell sandbox-main" : "main-shell"}>
        <header className="topbar">
          <div className="breadcrumb"><span className="session-indicator" aria-hidden="true" /><strong>Local session</strong><i>/</i><span>{environment}</span></div>
          <div className="topbar-actions">
            {environment !== "Economy Sandbox" && <div className="feed-indicator"><StatusDot state={quality} /><span>{sourceLabel(primarySource)}</span><QualityBadge quality={quality} /></div>}
            {environment !== "Economy Sandbox" && <button className="icon-button" onClick={() => void refresh({ forceV1Probe: true })} aria-label="Refresh market and system state" title="Refresh">↻</button>}
          </div>
        </header>

        {environment === "Economy Sandbox" && <><SandboxWorldSelector /><SandboxControlBar key={sandboxKey} diagnostics={workspace === "System Monitor"} /></>}

        {environment === "Economy Sandbox" && isSystemWorkspace(workspace) && <p className="environment-note">{workspace === "System Monitor" ? "Gateway telemetry below describes the local service." : "System diagnostics describe the local gateway, separate from the active Sandbox world."}</p>}
        {environment === "Real Markets" && <p className="environment-note">Legacy and paper-market interfaces; external provider availability is shown in Data Sources.</p>}
        {environment === "Research Laboratory" && workspace !== "Chronos" && <p className="environment-note">Sandbox research uses explicitly selected synthetic world data. Other research gateway capabilities may be unavailable.</p>}

        {isSandboxWorkspace(workspace) ? null : error ? (
          <div className="connection-banner" role="alert">
            <span>{error}{lastUpdated && mode === "disconnected" ? " Displaying the last successful snapshot from " + new Date(lastUpdated).toLocaleTimeString() + "." : ""}</span>
            <button className="text-button" onClick={() => void refresh({ forceV1Probe: true })}>Retry</button>
          </div>
        ) : mode === "legacy" ? (
          <div className="connection-banner degraded-banner" role="status">
            <span>Legacy CLOB compatibility mode — REST v1, WebSocket streaming, and historical bars are unavailable on this server. Re-probing v1 every 30s.</span>
            <button className="text-button" onClick={() => void refresh({ forceV1Probe: true })}>Retry</button>
          </div>
        ) : null}
        {toast && <div className={"toast " + (toast.error ? "error" : "success")} role={toast.error ? "alert" : "status"} aria-live={toast.error ? "assertive" : "polite"}>{toast.message}<button type="button" onClick={() => setToast(null)} aria-label="Dismiss notification">×</button></div>}

        <div className="workspace-content" id="main-content" ref={content} role="region" aria-label={workspace} tabIndex={-1}>{renderWorkspace()}</div>
        <footer className="app-footer">
          <span>BASALT · LOCAL-FIRST MARKET RESEARCH</span>
          <span>{environment === "Economy Sandbox" ? "Sandbox · local world" : (lastUpdated ? "Updated " + new Date(lastUpdated).toLocaleTimeString() : "Awaiting data") + " · " + mode.toUpperCase()}</span>
        </footer>
      </main>
    </div>
  );
}
