import { download } from "./files";
import { reconcile } from "./reconcile";
import type { Result } from "./model";

export function LedgerPanel({ result }: { result:Result }) {
  const { inspection, checkpoint } = result;
  const { ledger, markets } = inspection;
  const audit = reconcile(inspection);
  if (!ledger || !audit) return <p>Update the local server to inspect currency and share totals.</p>;
  const sectors = [
    ["Traders",ledger.investors], ["Household",ledger.household], ["Companies",ledger.firms],
  ] as const;
  return <div className="ch-stack">
    <div className="ch-row">
      <h2>Ownership ledger · #{checkpoint.events}</h2>
      <button className="subtle-button" onClick={() => download("ledger",{ schema:1,
        checkpoint:checkpoint.sha256, revision:checkpoint.events, time_ns:checkpoint.time_ns, ledger, audit })}>Export ledger</button>
    </div>
    {audit.errors.length ? <p className="negative" role="alert">Reconciliation failed · {audit.errors.join(", ")}</p> :
      <p className="positive">Currency and all {audit.assets.length} share supplies reconcile. {ledger.reservations} reservations match the working order count.</p>}
    <p>Amounts use {ledger.currency} minor units. Reserved funds and shares remain part of the owner’s total.
      A price change can increase marked wealth without creating currency.</p>
    <div className="ch-totals">{[["Issued",audit.issued],["Held",audit.held],["Reserved",audit.reserved],["Free",audit.held-audit.reserved]].map(([k,v]) =>
      <div key={k}><span>{k}</span><strong>{v.toLocaleString()}</strong></div>)}</div>
    <div className="table-scroll" tabIndex={0}><table aria-label="Cash by owner group">
      <thead><tr>{["Owner","Opening","Held","Change","Reserved","Free"].map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{sectors.map(([name,c]) => <tr key={name}><td>{name}</td><td>{c.opening.toLocaleString()}</td>
        <td>{c.held.toLocaleString()}</td><td>{(c.held-c.opening).toLocaleString()}</td><td>{c.reserved.toLocaleString()}</td>
        <td>{(c.held-c.reserved).toLocaleString()}</td></tr>)}</tbody>
    </table></div>
    <details><summary>Company treasuries</summary>
      <div className="table-scroll" tabIndex={0}><table aria-label="Company treasuries">
        <thead><tr><th>Company</th><th>Opening</th><th>Held</th><th>Change</th></tr></thead>
        <tbody>{ledger.treasuries.map(t => <tr key={t.company}>
          <td>{markets.find(m => m.company === t.company)?.name ?? t.company}</td><td>{t.opening}</td><td>{t.held}</td>
          <td>{t.held-t.opening}</td></tr>)}</tbody>
      </table></div>
    </details>
    <h3>Share supply</h3>
    <p>Compare issued units against the sum of all trader portfolios and the exchange’s ownership records.</p>
    <div className="table-scroll" tabIndex={0}><table aria-label="Share reconciliation">
      <thead><tr>{["Instrument","Issued","Portfolios","Exchange","Reserved","Free","Check"].map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{audit.assets.map(a => <tr key={a.market}><td>{markets.find(m => m.id === a.market)?.name ?? a.market}</td>
        <td>{a.issued}</td><td>{a.counted ?? "—"}</td><td>{a.held}</td><td>{a.reserved}</td><td>{a.held-a.reserved}</td>
        <td className={a.ok ? "positive":"negative"}>{a.ok ? "Balanced":"Mismatch"}</td></tr>)}</tbody>
    </table></div>
  </div>;
}
