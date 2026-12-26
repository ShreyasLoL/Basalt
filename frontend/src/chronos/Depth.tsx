import { depth } from "./book";
import type { Result } from "./model";

export function Depth({ data, market }: { data: Result["inspection"]; market: number }) {
  const sides = ["Buy","Sell"].map(side => depth(data.orders, market, side).slice(0,8));
  const peak = Math.max(1, ...sides.flat().map(r => r.total));
  return <div className="ch-stack">
    <h3>Displayed depth · Top eight levels</h3>
    {data.working > data.orders.length && <p className="warning">Partial depth across the first {data.orders.length} resting orders.</p>}
    <div className="ch-grid">{sides.map((rows,i) =>
      <div key={i}><small>{i ? "Ask" : "Bid"} · Size · Cumulative</small>
        {rows.length ? rows.map(r => <div key={r.price} className="nx-level">
          <i style={{ width: r.total/peak*100+"%", background: i ? "var(--red)" : "var(--green)" }} />
          <strong>{r.price}</strong><span>{r.size}</span><span>{r.total}</span>
        </div>) : <p>Empty</p>}</div>)}</div>
  </div>;
}
