import { transfers } from "./book";
import { Network } from "./Network";
import type { Result } from "./model";

export function Flows({ data, market }: { data: Result["inspection"]; market: number }) {
  const edges = transfers(data.fills,market);
  if (!edges.length) return <p>No fills for this instrument in the recent tape.</p>;
  return <details open>
    <summary>Cash flow · Buyer to seller</summary>
    <p>Gross proceeds before fees. Top 12 pairs within the latest {data.fills.length} exchange fills.</p>
    <Network key={market} edges={edges} />
    {edges.slice(0,12).map(e => <div key={e.buyer+"-"+e.seller} className="ch-lane">
      <span>#{e.buyer} → #{e.seller}</span>
      <div className="ch-track"><i style={{ width: Number(e.gross*10000n/edges[0].gross)/100+"%", background:"var(--amber)" }}/></div>
      <span>{e.gross.toLocaleString()} · {e.units} units</span>
    </div>)}
  </details>;
}
