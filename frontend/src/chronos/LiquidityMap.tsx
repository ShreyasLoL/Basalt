import { depth } from "./book";
import type { Result } from "./model";

export function LiquidityMap({ data }: { data:Result["inspection"] }) {
  const markets = data.markets.map(m => ({
    name:m.name, bids:depth(data.orders,m.id,"Buy").slice(0,4), asks:depth(data.orders,m.id,"Sell").slice(0,4),
  }));
  const max = Math.max(1,...markets.flatMap(m => m.bids.concat(m.asks).map(level => level.size)));
  return <details>
    <summary>Liquidity heatmap · Four price levels</summary>
    <p>Number of resting units at each level. Darker cells hold fewer units. Best prices meet in the middle.</p>
    {data.working > data.orders.length && <p className="warning">Partial map across {data.orders.length} displayed orders.</p>}
    <div className="table-scroll" tabIndex={0}><table aria-label="Liquidity by price level">
      <thead><tr>{["Company","Bid 4","Bid 3","Bid 2","Bid 1","Ask 1","Ask 2","Ask 3","Ask 4"].map(x => <th key={x}>{x}</th>)}</tr></thead>
      <tbody>{markets.map(({name,bids,asks}) => <tr key={name}><td>{name}</td>
        {[-4,-3,-2,-1,1,2,3,4].map(n => {
          const level = n < 0 ? bids[-n-1] : asks[n-1];
          const hue = n < 0 ? "var(--green)" : "var(--red)";
          return level ? <td key={n} title={"Price " + level.price}
            style={{ background:"color-mix(in srgb, "+hue+" "+(6+38*Math.sqrt(level.size/max))+"%, transparent)" }}>
            {level.size}<small> @ {level.price}</small></td> : <td key={n}>—</td>;
        })}</tr>)}</tbody>
    </table></div>
  </details>;
}
