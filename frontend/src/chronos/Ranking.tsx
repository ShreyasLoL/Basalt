import { useState } from "react";
import { ranking, styles } from "./wealth";
import type { Result } from "./model";

export function Ranking({ data, choose }: { data: Result["inspection"]; choose: (actor: number) => void }) {
  const [metric, by] = useState<"value"|"pnl"|"excess">("pnl");
  const rows = ranking(data, metric);
  const max = Math.max(1,...rows.map(r => Math.abs(Number(r[metric]))));
  return <details>
    <summary>Wealth distribution and actor rankings</summary>
    <p>All holdings marked at the latest trade or initial reference. P&amp;L includes fees, dividends and repricing. Excess compares current wealth to opening cash and holdings at current prices, excluding hypothetical dividends.</p>
    <label>Rank by<select value={metric} onChange={e => by(e.target.value as typeof metric)}>
      <option value="pnl">P&amp;L</option><option value="value">Total wealth</option><option value="excess">Excess</option></select></label>
    <div className="table-scroll" tabIndex={0}><table aria-label="Actor rankings">
      <thead><tr>{["Rank","Actor","Strategy","Wealth","P&L","Excess","Magnitude"].map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{rows.map((r,i) => <tr key={r.actor.id}>
        <td>{i+1}</td><td><button className="text-button" onClick={() => choose(r.actor.id)}>#{r.actor.id}</button></td>
        <td>{styles[r.actor.strategy]}</td><td>{r.value.toLocaleString()}</td><td>{r.pnl.toLocaleString()}</td><td>{r.excess.toLocaleString()}</td>
        <td><div className="ch-track"><i style={{ left:0,width:Math.abs(Number(r[metric]))/max*100+"%",background:r[metric]<0n?"var(--red)":"var(--green)" }}/></div></td>
      </tr>)}</tbody>
    </table></div>
  </details>;
}
