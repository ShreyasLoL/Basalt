import { EmptyState, Metric, MetricBand, PageHeader } from "./WorkspaceUI";
import { formatMeasurement, formatNumber, formatMoney } from "./format";
import { memo, useMemo, useState } from "react";
import { ChartPanel } from "./ChartPanel";
import { fetchOptional, resetSimulation } from "./api";
import { useWorkstation } from "./store";
import type { PriceUnit, TradeRecord } from "./types";
import { OrderTicket, ActiveOrders, useReadOnlyPaperAccount } from "./PaperOrders";
import { EndpointNotice } from "./GatewayStatus";
import { portfolioPath, riskPath } from "./paperSnapshots";
import { TradeTable, InstrumentHeader } from "./MarketTables";

export const PaperTrading = memo(function PaperTrading({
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

export function TradingRecords({ workspace, onMessage }: {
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

export const PortfolioRisk = memo(function PortfolioRisk({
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
      {!portfolio && portfolioStatus === "unavailable" && <EndpointNotice endpoint={portfolioPath} />}
      {!risk && riskStatus === "unavailable" && <EndpointNotice endpoint={riskPath} />}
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
