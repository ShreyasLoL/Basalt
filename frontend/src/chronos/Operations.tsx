import { useState } from "react";
import type { OutputProps } from "./Execution";

export function Operations({ result }: OutputProps) {
  const { reports = [], markets } = result.inspection;
  const [id, choose] = useState(0);
  const periods = [...new Set(reports.map(r => r.period))];
  const names = new Map(markets.map(m => [m.company,m.name]));
  const rows = reports.filter(r => id ? r.company === id : r.period === periods.at(-1));
  const p = result.checkpoint.config.production;
  if (!rows.length) return <p>No company closes yet. Advance past 30,000,000,000 ns to see the first period.</p>;
  return <div className="ch-stack">
    <div className="ch-row">
      <h2>Operating results</h2>
      <label>Report series<select value={id} onChange={e => choose(+e.target.value)}>
        <option value={0}>Latest close · All companies</option>
        {markets.map(m => <option key={m.id} value={m.company}>{m.name}</option>)}
      </select></label>
    </div>
    <p>Operator view includes unpublished results. Latest {periods.length} closes retained. Highlighted rows indicate direct operating interventions.</p>
    <div className="table-scroll" tabIndex={0}><table aria-label="Operating results">
      <thead><tr>{["Period","Company","Capacity","Demand","Output","Profit","Dividend","Cash","Payable","Status"].map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{rows.map(r => {
        const hit = p && (!p.firm || p.firm === r.company) && r.period >= p.start && r.period < p.start+p.periods;
        return <tr key={r.period+"-"+r.company} className={hit ? "ch-selected" : ""}>
          <td>{r.period}{hit && " · Shock"}</td><td>{names.get(r.company)}</td><td>{r.capacity}</td><td>{r.demand}</td>
          <td>{r.produced}</td><td className={r.profit < 0 ? "warning" : ""}>{r.profit}</td><td>{r.dividends}</td>
          <td>{r.cash}</td><td>{r.payable}</td><td>{r.failed ? "Failed" : "Active"}</td>
        </tr>;
      })}</tbody>
    </table></div>
  </div>;
}
