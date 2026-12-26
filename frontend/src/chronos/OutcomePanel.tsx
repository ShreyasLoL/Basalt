import { useState } from "react";
import type { CompareProps } from "./Compare";
import { actorChanges, companyChanges } from "./impact";
import { download } from "./files";

export function OutcomePanel({ baseline, current }: CompareProps) {
  const [filter, select] = useState("all");
  const [only, changed] = useState(true);
  const a = baseline.result, b = current.result;
  const actors = actorChanges(a,b);
  const firms = companyChanges(a,b);
  const positive = actors.filter(r => r.difference>0n).length;
  const negative = actors.filter(r => r.difference<0n).length;
  if (!actors.length && !firms.length) return null;
  return <div className="ch-stack">
    <h3>Outcome differences · Current minus baseline</h3>
    {baseline.parent && baseline.parent === current.parent && <p>Shared fork · {baseline.parent.slice(0,12)}</p>}
    <details>
      <summary>Participant P&amp;L · {positive} higher · {negative} lower · {actors.length-positive-negative} unchanged</summary>
      <p>Matched by actor ID and assigned market. P&amp;L covers all positions. Inventory refers to the assigned market.</p>
      <label>Show actors<select value={filter} onChange={e => select(e.target.value)}>
        <option value="all">All matched actors</option><option value="up">Higher</option><option value="down">Lower</option>
      </select></label>
      <div className="table-scroll" tabIndex={0}><table aria-label="Participant outcomes">
        <thead><tr>{["Actor","Market","Earlier P&L","Current P&L","Difference","Cash Δ","Units Δ"].map(k => <th key={k}>{k}</th>)}</tr></thead>
        <tbody>{actors.filter(r => filter === "all" || (filter === "up" ? r.difference > 0n : r.difference < 0n))
          .map(r => <tr key={r.id}><td>{r.id}</td><td>{r.market}</td><td>{String(r.before)}</td><td>{String(r.after)}</td>
            <td>{String(r.difference)}</td><td>{r.cash}</td><td>{r.inventory}</td></tr>)}</tbody>
      </table></div>
    </details>
    {!!firms.length && <details><summary>Company outcomes · Matching closes only</summary>
      <label className="ch-check"><input type="checkbox" checked={only} onChange={() => changed(!only)} />Show changes only</label>
      <div className="table-scroll" tabIndex={0}><table aria-label="Company outcomes">
        <thead><tr>{["Period","Firm","Output Δ","Profit Δ","Dividends Δ","Cash Δ","Failure Δ"].map(k => <th key={k}>{k}</th>)}</tr></thead>
        <tbody>{firms.filter(r => !only || r.output || r.profit || r.dividends || r.cash || r.failure).map(r =>
          <tr key={r.company+"-"+r.period}><td>{r.period}</td><td>{r.company}</td><td>{r.output}</td><td>{r.profit}</td>
            <td>{r.dividends}</td><td>{r.cash}</td><td>{r.failure}</td></tr>)}</tbody>
      </table></div>
    </details>}
    <button className="subtle-button" onClick={() => download("outcomes",{ baseline:a.checkpoint, current:b.checkpoint,
      actors:actors.map(r => ({ ...r,before:String(r.before),after:String(r.after),difference:String(r.difference) })), firms })}>
      Export outcome differences
    </button>
  </div>;
}
