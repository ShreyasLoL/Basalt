import { type WorkspaceName } from "./navigation";
import { EmptyState, Metric, MetricBand, PageHeader } from "./WorkspaceUI";
import { formatNumber, formatPrice, formatMoney } from "./format";
import { memo, useMemo, useState } from "react";
import { InstrumentDetails } from "./InstrumentDetails";
import { ChartPanel } from "./ChartPanel";
import { useWorkstation } from "./store";
import { OrderTicket, ActiveOrders } from "./PaperOrders";
import { sourceLabel, StatusDot, QualityBadge, LoadingState } from "./GatewayStatus";
import { ActivityList } from "./ActivityList";
import { BookDepth, MarketWatch, TradeTable, InstrumentHeader } from "./MarketTables";

export const Overview = memo(function Overview({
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

export const MarketWatchWorkspace = memo(function MarketWatchWorkspace({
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

export const InstrumentWorkstation = memo(function InstrumentWorkstation({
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

export const OrdersScreen = memo(function OrdersScreen({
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
