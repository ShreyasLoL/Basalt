import type { Actor, Result } from "./model";
import { mark, styles } from "./wealth";

export function Portfolio({ actor, result }: { actor: Actor; result: Result }) {
  const { markets, fills } = result.inspection;
  const { opening, value, pnl } = mark(actor, markets);
  const tape = fills.filter(f => f.buyer === actor.id || f.seller === actor.id);
  const decisions = result.trace.filter(r => r.entity === actor.id && ["decide","send","settle"].includes(r.phase));
  return <>
    <div className="ch-totals">{[["Opening",opening],["Wealth",value],["P&L",pnl],["Risk budget",actor.risk/100+"%"]].map(([k,v]) =>
      <div key={String(k)}><span>{String(k)}</span><strong>{v.toLocaleString()}</strong></div>)}</div>
    <p>{styles[actor.strategy]} · Cash deployed or reserved at this instant is separate from the configured decision budget.</p>
    <details><summary>Portfolio · {actor.positions.length} instruments</summary>
      <div className="table-scroll" tabIndex={0}><table><thead><tr><th>Market</th><th>Opening</th><th>Now</th><th>Mark</th><th>Value</th></tr></thead>
        <tbody>{actor.positions.map(([id,initial,current]) => {
          const m = markets.find(m => m.id === id)!;
          const price = m.last ?? m.reference;
          return <tr key={id}><td>{m.name}</td><td>{initial}</td><td>{current}</td><td>{price}{m.last === null && " (reference)"}</td>
            <td>{(BigInt(current)*BigInt(price)).toLocaleString()}</td></tr>;
        })}</tbody>
      </table></div>
    </details>
    <details><summary>Counterparties · {tape.length} recent fills</summary>
      {tape.map(f => <p key={f.id}>{f.time_ns} ns · {f.buyer === actor.id ? "Bought from #" + f.seller : "Sold to #" + f.buyer} · {f.quantity} at {f.price}</p>)}
    </details>
    <details><summary>Decisions and orders · {decisions.length} in trace window</summary>
      <p>Expand a decision for the information frozen at observation time. Change the trace window under Events.</p>
      {decisions.map(d => <details key={d.event}><summary>#{d.event} · {d.time_ns} ns · {d.phase} {d.instruction?.action} {d.outcome}</summary>
        <pre tabIndex={0}>{JSON.stringify(d,null,2)}</pre></details>)}
    </details>
  </>;
}
