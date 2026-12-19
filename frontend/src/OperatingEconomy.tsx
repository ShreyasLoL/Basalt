import { useState, type ReactNode } from "react";
import type { Operations } from "./operatingData";
import type { SandboxCompany } from "./SandboxCompanies";
import "./operatingEconomy.css";

const format = new Intl.NumberFormat(undefined, { maximumFractionDigits: 3 });
const num = (x: number | null) => x === null ? "Unavailable" : format.format(x);

function Ledger({ title, columns, children }: { title: string; columns: string[]; children: ReactNode }) {
  return <div role="region" aria-label={title} tabIndex={0} className="table-scroll operating-ledger">
    <table><thead><tr>{columns.map(c => <th scope="col" key={c}>{c}</th>)}</tr></thead>
      <tbody>{children}</tbody></table>
  </div>;
}

type Props = { data: Operations; companies: SandboxCompany[]; currency: string; revision: number };
export function OperatingCompanies({ data, companies, currency, revision }: Props) {
  const [selection, select] = useState("");
  const names = new Map(companies.map(c => [String(c.company_id), c.name]));
  const report = data.history.find(r => String(r.period) === selection) ?? data.history.at(-1);
  const first = data.history[0];
  const expired = selection !== "" && first && Number(selection) < first.period;
  return <section className="panel operating-economy" aria-labelledby="operations-title">
    <div className="section-heading sandbox-company-filter">
      <h2 id="operations-title">Operating statements</h2>
      {report && <label>Reporting period <select value={selection} onChange={e => select(e.target.value)}>
        {expired && <option value={selection} disabled>Period {selection} expired</option>}
        <option value="">Latest close</option>
        {data.history.map(h => <option key={h.period} value={h.period}>{num(h.period)}</option>)}</select></label>}
    </div>
    <p>Researcher view · Revision {num(revision)} · {currency} minor units · Household cash now {num(data.household_cash)}.</p>
    {expired && <p role="status">The selected period left the retained window. Showing the latest close.</p>}
    {report ? <>
      <p>Period {num(report.period)} · Final consumption {num(report.consumption)} · Operating profit {num(report.profit)} ·
        Labour payable {num(report.payable)} · {report.publish_step > data.step ? "Pending publication at" : "Published at"} step {num(report.publish_step)}.</p>
      <Ledger title="Income and balance sheets" columns={["Company", "Status", "Final sales", "Input sales", "Inputs bought", "Wages", "Overhead", "Profit", "Dividends", "Cash", "Payable", "Write-off", "Equity"]}>
        {report.statements.map(s => <tr key={s.company}><th scope="row">{names.get(s.company) ?? s.company}</th>
          <td>{s.failed ? "Failed" : s.payable ? "In arrears" : "Operating"}</td>
          {[s.sales, s.input_sales, s.inputs, s.wages, s.overhead, s.profit, s.dividends, s.cash, s.payable, s.writeoff, s.equity]
            .map((v, i) => <td key={i}>{num(v)}</td>)}</tr>)}
      </Ledger>
      <p>Equity is cash less unpaid labour. Profit excludes debt relief and dividends. Exchange capitalization uses the latest trade.</p>
    </> : <p>Advance to step {num(data.period_steps)} for the first income statements.</p>}
    <h3>Industry supply</h3>
    <p>One input per downstream unit. Production includes intermediate sales. Service prices are separate from share prices.</p>
    <Ledger title="Suppliers and production" columns={["Company", "Supplier", "Treasury", "Unit price", "Payout policy", "Capacity", "Demand", "Produced", "Final units"]}>
      {data.firms.map((f, i) => {
        const row = report?.statements[i];
        return <tr key={f.company}><th scope="row">{names.get(f.company) ?? f.company}</th>
          <td>{f.supplier === "0" ? "Primary producer" : names.get(f.supplier) ?? f.supplier}</td>
          <td>{f.treasury}</td><td>{num(f.unit_price)}</td><td>{num(f.payout_bps / 100)}%</td>
          {[row?.capacity, row?.demand, row?.produced, row?.final_units].map((x, k) => <td key={k}>{x === undefined ? "Pending" : num(x)}</td>)}
        </tr>;
      })}
    </Ledger>
  </section>;
}

export function OperatingEvents({ data, companies, revision, currency }: Props) {
  const names = new Map(companies.map(c => [String(c.company_id), c.name]));
  return <section className="panel operating-economy" aria-labelledby="operating-events">
    <h2 id="operating-events">Economic events and earnings</h2>
    <p>Revision {num(revision)} · Step {num(data.step)} · Latest eight closes · Sales and profit in {currency} minor units.
      Publication precedes individual feed and reaction delays.</p>
    {!data.history.length ? <p>Advance to step {num(data.period_steps)} for the first close.</p> :
      <Ledger title="Economic event history" columns={["Period", "Condition", "Direct scope", "Active periods", "Final sales", "Profit", "Earnings release"]}>
        {[...data.history].reverse().map(h => <tr key={h.period}>
          <th scope="row">{num(h.period)}</th><td>{h.cause}</td>
          <td>{h.affected === "0" ? "Economy" : names.get(h.affected) ?? h.affected}</td>
          <td>{h.duration ? num(h.start) + " to " + num(h.start + h.duration - 1) : "Baseline"}</td>
          <td>{num(h.consumption)}</td><td>{num(h.profit)}</td>
          <td>{h.publish_step > data.step ? "Pending" : "Published"} · step {num(h.publish_step)}</td>
        </tr>)}
      </Ledger>}
  </section>;
}

export function MarketQuality({ data, revision }: { data: Operations; revision: number }) {
  return <section className="panel operating-economy" aria-labelledby="quality-title">
    <h2 id="quality-title">Market quality</h2>
    <p>Revision {num(revision)} · Depth sums displayed units on each side. Spread requires two sides.
      Trade measures use up to 1,000 retained fills per market.</p>
    <Ledger title="Liquidity and execution quality" columns={["Symbol", "Spread", "Bid depth", "Ask depth", "Fills", "Units", "Volatility (bps)", "Sweep cost", "Signed move", "History"]}>
      {data.markets.map(m => <tr key={m.symbol}><th scope="row">{m.symbol}</th>
        {[m.spread, m.bid_depth, m.ask_depth, m.fills, m.volume, m.volatility_bps, m.sweep_cost, m.signed_move]
          .map((v, i) => <td key={i}>{num(v)}</td>)}<td>{m.truncated ? "Truncated" : "Complete"}</td></tr>)}
    </Ledger>
    <p>Volatility uses consecutive trade returns. Sweep cost measures extra minor units per unit versus each order’s first retained fill.
      Signed move averages price changes in the aggressor’s direction. It cannot establish causation.</p>
  </section>;
}
