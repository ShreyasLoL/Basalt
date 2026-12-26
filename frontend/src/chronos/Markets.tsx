import { useState } from "react";
import type { OutputProps } from "./Execution";

export function Markets({ result, traceOrder, pending }: OutputProps & { traceOrder:(id:string) => void; pending:boolean }) {
  const { inspection: { orders, markets, working } } = result;
  const [selected, choose] = useState(0);
  const rows = orders.filter(o => !selected || o.market === selected);
  return <div className="ch-stack">
    <h2>Exchange quotes</h2>
    <div className="table-scroll" tabIndex={0}><table aria-label="Authoritative markets">
      <thead><tr>{["Instrument", "Bid", "Ask", "Last", "Trades", "Volume"].map(x => <th key={x}>{x}</th>)}</tr></thead>
      <tbody>{markets.map(m => <tr key={m.id}><td>{m.name}<small>{m.id}</small></td>
        <td>{m.bid ?? "—"}</td><td>{m.ask ?? "—"}</td><td>{m.last ?? "—"}</td><td>{m.trades}</td><td>{m.volume}</td></tr>)}</tbody>
    </table></div>
    <div className="ch-row"><h2>Working orders · {working}</h2>
      <label>Instrument<select value={selected} onChange={e => choose(+e.target.value)}>
        <option value={0}>All instruments</option>
        {markets.map(m => <option key={m.id} value={m.id}>{m.id} · {m.name}</option>)}
      </select></label>
    </div>
    {working > orders.length && <p>Filtering the first {orders.length} working orders.</p>}
    {rows.length ? <div className="table-scroll" tabIndex={0}><table aria-label="Working orders">
      <thead><tr>{["Order", "Actor", "Market", "Side", "Limit", "Open units"].map(x => <th key={x}>{x}</th>)}</tr></thead>
      <tbody>{rows.map(o => <tr key={o.id}><td><button className="text-button" aria-label={"Trace order #"+o.id}
        disabled={pending} onClick={() => traceOrder(o.id)}>{o.id}</button></td><td>{o.actor}</td><td>{o.market}</td>
        <td>{o.side}</td><td>{o.price}</td><td>{o.remaining}</td></tr>)}</tbody>
    </table></div> : <p>No resting instructions in this selection.</p>}
  </div>;
}
