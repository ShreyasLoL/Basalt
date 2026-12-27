import { EmptyState, PageHeader } from "./WorkspaceUI";
import { formatEventTime, formatNumber, formatPrice } from "./format";
import { memo, useMemo, useState, type ReactNode } from "react";
import { useWorkstation } from "./store";
import type { BookSnapshot, MarketRow, PriceLevel, PriceUnit, TradeRecord } from "./types";
import { sourceLabel, QualityBadge } from "./GatewayStatus";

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

export function BookDepth({ book }: { book: BookSnapshot | null }) {
  const maxVolume = useMemo(() => {
    if (!book) return 1;
    return [...book.bids, ...book.asks].reduce((max, level) => Math.max(max, level.totalVolume), 1);
  }, [book]);
  return <div className="book-grid">
    <BookPane book={book} side="BUY" maxVolume={maxVolume} />
    <BookPane book={book} side="SELL" maxVolume={maxVolume} />
  </div>;
}

export const TradeTable = memo(function TradeTable({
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

export const MarketWatch = memo(function MarketWatch({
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

export function InstrumentHeader({ title }: { title: string }) {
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
