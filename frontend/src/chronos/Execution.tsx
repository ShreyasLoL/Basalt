import type { Result, Trace } from "./model";

export interface OutputProps { result: Result }

function bars(row: Trace, start: bigint, span: bigint) {
  const { instruction, slot } = row;
  if (!instruction || !slot) return null;
  const ratio = (d: bigint) => Math.max(0, Math.min(100, Number(d * 10000n / span) / 100));
  const send = BigInt(instruction.send_ns);
  const arrival = BigInt(slot.arrival_ns);
  const service = BigInt(slot.start_ns);
  const finish = BigInt(slot.finish_ns);
  const description = "Transit " + (arrival-send) + " ns, waiting " + (service-arrival) + " ns, service " + (finish-service) + " ns";
  return <div key={row.event} className="ch-lane">
    <div>Actor {row.entity}<small>{instruction.action} #{instruction.order}</small></div>
    <div className="ch-track" role="img" aria-label={description} title={description}>
      <i className="ch-transit" style={{ left: ratio(send-start)+"%", width: ratio(arrival-send)+"%" }} />
      <i className="ch-wait" style={{ left: ratio(arrival-start)+"%", width: ratio(service-arrival)+"%" }} />
      <i className="ch-service" style={{ left: ratio(service-start)+"%", width: ratio(finish-service)+"%" }} />
      <b style={{ left: ratio(finish-start)+"%" }} />
    </div>
    <div>{row.time_ns} ns<small className={row.outcome ? "negative" : row.trades ? "positive" : ""}>
      {row.outcome || (row.trades ? row.trades + (row.trades === 1 ? " fill" : " fills") : instruction.action === "cancel" ? "Cancelled" : "Accepted")}</small></div>
  </div>;
}

export function Execution({ result, jump, pending, traceOrder }: OutputProps & {
  jump?: (n:number) => void; pending?: boolean; traceOrder?: (id:string) => void;
}) {
  function reference(id:string) {
    return id && traceOrder ? <button className="text-button" disabled={pending}
      aria-label={"Trace order #" + id} onClick={() => traceOrder(id)}>#{id}</button> : id ? "#" + id : "—";
  }
  const rows = result.trace.filter(r => r.phase === "settle" && r.instruction && r.slot).slice(0, 12);
  const end = rows.reduce((max, r) => {
    const t = BigInt(r.time_ns);
    return t > max ? t : max;
  }, 0n);
  const start = rows.reduce((min, r) => {
    const t = BigInt(r.instruction!.send_ns);
    return t < min ? t : min;
  }, end);
  const { fills } = result.inspection;
  return <div className="ch-stack">
    <div className="ch-row"><h2>Exchange timeline</h2>
      <div className="ch-key"><span className="ch-transit">Transit</span><span className="ch-wait">Queue</span><span className="ch-service">Service</span></div>
    </div>
    {rows.length ? <div>
      <p>First {rows.length} completions in this trace window · {String(start)}–{String(end)} ns</p>
      {rows.map(r => bars(r, start, end-start || 1n))}
    </div> : <p>This trace window contains no completed instructions. Open Events to load another window or advance the simulation.</p>}
    <div className="ch-row"><h2>Latest trades</h2><span>{fills.length} of {result.summary.trades}</span></div>
    {fills.length ? <div className="table-scroll" tabIndex={0}><table aria-label="Latest trades">
      <thead><tr>{["Time (ns)", "Instrument", "Buyer", "Seller", "Price", "Units", "Incoming", "Replay"].map(x => <th key={x}>{x}</th>)}</tr></thead>
      <tbody>{fills.map(f => <tr key={f.id}><td>{f.time_ns}</td><td>{f.market}</td><td>{f.buyer}<small>{reference(f.buy)}</small></td>
        <td>{f.seller}<small>{reference(f.sell)}</small></td><td>{f.price}</td><td>{f.quantity}</td><td>{f.aggressor ?? "—"}</td>
        <td>{jump && f.revision ? <button className="text-button" disabled={pending}
          onClick={() => f.revision && jump(f.revision)}>Go to #{f.revision}</button> : "—"}</td></tr>)}</tbody>
    </table></div> : <p>No matches yet. Check the working orders under Markets.</p>}
    <h2>Instruction outcomes</h2>
    <div className="ch-grid">{["sent", "admitted", "accepted", "cancelled", "rejected", "overloaded", "reports", "acks"].map(k =>
      <div className="ch-stat" key={k}><span>{k}</span><strong>{result.summary[k]?.toLocaleString()}</strong></div>)}</div>
    {Object.entries(result.observed.rejection_reasons ?? {}).map(([why, n]) => <p key={why} className="negative">{why} × {n}</p>)}
  </div>;
}
