import { useState } from "react";
import type { transfers } from "./book";

export function Network({ edges }: { edges: ReturnType<typeof transfers> }) {
  const [selected, focus] = useState("");
  const top = edges.slice(0,12);
  const buyers = [...new Set(top.map(e => e.buyer))];
  const sellers = [...new Set(top.map(e => e.seller))];
  const key = (b:number,s:number) => b+"/"+s;
  const height = 40 + Math.max(buyers.length,sellers.length)*26;
  const y = (ids:number[],id:number) => 24 + (ids.indexOf(id)+.5)*(height-24)/ids.length;
  const current = top.find(e => key(e.buyer,e.seller) === selected) ?? top[0];
  if (!current) return null;
  return <div className="nx-chart">
    <svg viewBox={"0 0 520 "+height} role="img" aria-label="Buyer to seller network by gross proceeds">
      <text x="8" y="14">Buyers</text><text x="462" y="14">Sellers</text>
      {top.map(edge => {
        const from = y(buyers,edge.buyer), to = y(sellers,edge.seller);
        const id = key(edge.buyer,edge.seller);
        return <path key={id} d={"M65 "+from+" C250 "+from+" 270 "+to+" 455 "+to} fill="none"
          stroke={edge===current ? "var(--amber)" : "var(--green)"} opacity={edge===current ? 1 : .38}
          strokeWidth={2+Number(edge.gross*110n/top[0].gross)/10} onPointerEnter={() => focus(id)}/>;
      })}
      {buyers.map(id => <text x="50" y={y(buyers,id)+4} textAnchor="end" key={id}>#{id}</text>)}
      {sellers.map(id => <text x="470" y={y(sellers,id)+4} key={id}>#{id}</text>)}
    </svg>
    <label>Inspect transfer pair<select value={key(current.buyer,current.seller)} onChange={e => focus(e.target.value)}>
      {top.map(e => <option key={key(e.buyer,e.seller)} value={key(e.buyer,e.seller)}>
        #{e.buyer} → #{e.seller} · {e.gross.toLocaleString()} minor units
      </option>)}
    </select></label>
  </div>;
}
