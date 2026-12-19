import { useState } from "react";
import { fmt, type Snapshot } from "./axiom";

type Cell = string | number;
function Table({ name, headings, rows }: { name: string; headings: string[]; rows: Cell[][] }) {
  if (!rows.length) return <p>No observations for {name}.</p>;
  return <div className="table-scroll" tabIndex={0}>
    <table aria-label={name}>
      <thead><tr>{headings.map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{rows.map((row, i) => <tr key={i}>{row.map((v, j) => <td key={j}>{v}</td>)}</tr>)}</tbody>
    </table>
  </div>;
}

const pct = (v?: number | null) => fmt(v, 100);
const mean = (v: { mean: number | null; n: number }, scale = 1) => fmt(v.mean, scale) + " (" + v.n + ")";
const styles = ["Noise", "Value", "Market maker", "Momentum", "Mean reversion", "Liquidity taker", "Institutional", "Retail"];
const options = ["Cash flows", "Issuers", "Execution", "Valuation", "Strategies", "Wealth", "Correlations"];

function Path({ points, title }: { points: [number, number | null][]; title: string }) {
  const ys = points.flatMap(([, y]) => y === null ? [] : [y]);
  if (!ys.length) return <p>No priced observations for {title}.</p>;
  const min = Math.min(...ys), max = Math.max(...ys);
  const first = points[0][0], last = points[points.length - 1][0];
  const x = (t: number) => 8 + (t - first) * 784 / (last - first || 1);
  const y = (n: number) => min === max ? 80 : 150 - (n - min) * 140 / (max - min);
  return <figure>
    <figcaption>{title} · {ys.length} / {points.length} shown · range {fmt(min)} – {fmt(max)}</figcaption>
    <svg viewBox="0 0 800 160" width="100%" role="img" aria-label={title}>
      {[10, 80, 150].map(h => <path key={h} d={"M8 " + h + "h784"} stroke="var(--line)" />)}
      {points.map(([step, v], i) => {
        if (v === null) return null;
        const prev = points[i - 1];
        return <g key={i}>
          {prev && prev[1] !== null && <line x1={x(prev[0])} y1={y(prev[1])} x2={x(step)} y2={y(v)} strokeWidth="2" stroke="var(--amber)" />}
          <circle cx={x(step)} cy={y(v)} r="2" fill="var(--amber)"><title>Step {step} · {fmt(v)}</title></circle>
        </g>;
      })}
    </svg>
    <div className="ax-row"><span style={{marginRight: "auto"}}>Step {first}</span><span>Step {last}</span></div>
  </figure>;
}

export function Diagnostics({ data }: { data: Snapshot }) {
  const [view, select] = useState(options[0]);
  const d = data.detail, r = data.runs[data.selected];
  if (!d) return <section className="panel">Run #{data.selected} is {r.status}. No diagnostics available.</section>;
  return <section className="panel">
    <div className="ax-row"><h2>Run #{data.selected} · {r.name} · seed {r.seed}</h2>
      <select aria-label="Run diagnostics" value={view} onChange={e => select(e.target.value)}>
        {options.map(v => <option key={v}>{v}</option>)}
      </select>
    </div>
    <p>{r.scenario} · {r.traders} traders · {r.steps} steps · sample interval {r.sample} · {data.currency} minor units · paths thinned to 240 points. Parentheses give valid counts.</p>
    {view === "Cash flows" && <>
      <Path title="Household balance by close" points={d.flows.map(f => [f.step, f.household])} />
      <Table name="Operating flows" headings={["Step", "Household cash", "Spending", "Labour paid", "Failed"]}
        rows={d.flows.map(f => [f.step, fmt(f.household), fmt(f.consumption), fmt(f.labour), f.failed])} />
    </>}
    {view === "Issuers" && <>
      <p>Last operating close. Watch counts periods of unmet demand with a distressed or fully used supplier. Runway estimates periods at the current burn rate.</p>
      <Table name="Company health" headings={["Issuer", "Sector", "Supplier ID", "Watch", "Revenue", "Margin %", "Cash", "Runway", "Status"]}
        rows={d.companies.map(c => [c.id + " · " + c.name, c.sector, c.close?.supplier || "—", c.constrained,
          fmt(c.close?.revenue), pct(c.close?.margin), fmt(c.close?.cash), fmt(c.close?.runway),
          c.close ? c.close.failed ? "Failed" : "Operating" : "—"])} />
    </>}
    {view === "Execution" && <>
      <p>Mean quoted spread and combined depth in units, execution costs in price units. Realized spread and impact use the first eligible sample at least 30 steps later. Slippage is per unit.</p>
      <Table name="Execution quality" headings={["Symbol", "Fills", "Paired %", "Spread", "Depth", "Effective", "Realized", "Impact", "Slippage", "Stale"]}
        rows={d.markets.map(m => [m.symbol, m.fills, pct(m.paired), ...m.costs.map(v => mean(v)), fmt(m.slip), m.stale])} />
    </>}
    {view === "Valuation" && <>
      <p>Mean signed gap (%) from positive references using prints up to 300 steps old. Earnings and payout use {data.multiple}× the latest published period. Worst print is farthest from the opening anchor.</p>
      <Table name="Valuation gaps" headings={["Symbol", "Opening", "Worst print", "Anchor %", "Book %", "Earnings %", "Payout %"]}
        rows={d.markets.map(m => [m.symbol, fmt(m.anchor), fmt(m.worst), ...m.gaps.map(v => mean(v, 100))])} />
    </>}
    {view === "Strategies" && <>
      <p>Volume counts both sides. Passive units count resting orders. Median profit uses first and last fully marked samples. Wealth shares require terminal marks for every trader.</p>
      <Table name="Strategy outcomes" headings={["Style", "Traders", "Units %", "Passive %", "Median profit", "Dividends", "Fees", "Wealth %"]}
        rows={d.cohorts.map(c => [styles[c.style], c.n, pct(c.units), pct(c.passive), fmt(c.pnl.median) + " (" + c.pnl.n + ")", fmt(c.dividends), fmt(c.fees), pct(c.wealth)])} />
    </>}
    {view === "Wealth" && <>
      <Path title="Largest trader share (%)" points={d.wealth.map(w => [w.step, w.top === null ? null : w.top * 100])} />
      <Table name="Concentration" headings={["Step", "Priced traders", "Wealth HHI", "Top share %"]}
        rows={d.wealth.map(w => [w.step, w.priced, fmt(w.wealth_hhi), pct(w.top)])} />
    </>}
    {view === "Correlations" && <>
      <p>Pearson correlation of adjacent sampled returns with joint marks. Up to 120 instrument pairs. Stale observations drop out. Small samples are unstable.</p>
      <Table name="Return correlations" headings={["Instrument A", "Instrument B", "Joint returns", "Correlation"]}
        rows={d.correlations.map(c => [c.x, c.y, c.n, fmt(c.r)])} />
    </>}
  </section>;
}
