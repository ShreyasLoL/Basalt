import { isSandboxWorkspace, isSystemWorkspace, SANDBOX_VIEWS, START_PAGE, useWorkspaceNavigation, type WorkspaceName, type EnvironmentName } from "./navigation";
import { EmptyState, Metric, MetricBand, PageHeader } from "./WorkspaceUI";
import { formatEventTime, formatMeasurement, formatNumber, formatPrice, formatMoney } from "./format";
import { lazy, Suspense, memo, useCallback, useEffect, useMemo, useRef, useState, type ReactNode } from "react";
import { InstrumentDetails } from "./InstrumentDetails";
import { Benchmarks } from "./Benchmarks";
import { ChartPanel } from "./ChartPanel";
import { Sandbox } from "./Sandbox";
import { SandboxControlBar } from "./SandboxControlBar";
import { SandboxWorldProvider, SandboxWorldSelector, useSandboxSelection } from "./SandboxWorldSelection";
import { connectWebSocket, fetchOptional, resetSimulation } from "./api";
import { useWorkstation } from "./store";
import type { BookSnapshot, MarketRow, PriceLevel, PriceUnit, TradeRecord } from "./types";
import { OrderTicket, ActiveOrders, useReadOnlyPaperAccount } from "./PaperOrders";
import { sourceLabel, StatusDot, QualityBadge, EndpointNotice, LoadingState } from "./GatewayStatus";
import { DataSources, SystemMonitor, Settings } from "./SystemWorkspaces";
import { ActivityList } from "./ActivityList";
import { StrategyLab, type QueuedRun, Backtesting, Replay, Analytics } from "./GatewayResearch";

const ChronosLab = lazy(() => import("./chronos/ChronosLab")
  .catch(() => ({ default: () => <p role="alert">Chronos files unavailable. Reconnect to the local server and reload.</p> })));

const AxiomLab = lazy(() => import("./AxiomLab").then(module => ({ default: module.AxiomLab }))
  .catch(() => ({ default: () => <p role="alert">Research files unavailable. Reconnect to the local server and reload.</p> })));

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
  const { workspace, environment, setWorkspace, groups } = useWorkspaceNavigation();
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
            setWorkspace(START_PAGE[value]);
          }}>
            {Object.keys(START_PAGE).map(name => <option key={name}>{name}</option>)}
          </select>
        </label>
        <label className="workspace-picker">Workspace
          <select value={workspace} onChange={event => setWorkspace(event.target.value as WorkspaceName)}>
            {groups.map(group => <optgroup label={group.group} key={group.group}>
              {group.items.map(item => <option key={item}>{item}</option>)}
            </optgroup>)}
          </select>
        </label>
        <nav aria-label="Workspaces">
          {groups.map((group) => (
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
