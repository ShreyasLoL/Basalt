import { useState } from "react";
import { Candles } from "./Candles";
import { Depth } from "./Depth";
import { LiquidityMap } from "./LiquidityMap";
import { Flows } from "./Flows";
import type { OutputProps } from "./Execution";

export function Charts({ result }: OutputProps) {
  const [id, focus] = useState(0);
  const data = result.inspection;
  const market = data.markets.find(m => m.id === id) ?? data.markets.find(m => m.trades) ?? data.markets[0];
  if (!market) return <p>No market data.</p>;
  return <div className="ch-stack">
    <div className="ch-row"><h2>{market.name}</h2><span>{market.sector} · {market.id}</span></div>
    <p>Select a company · Change from first displayed open to last close</p>
    <div className="nx-map">{data.markets.map(m => {
      const open = m.candles?.[0]?.open;
      const pct = open && m.last ? 100*(m.last/open - 1) : null;
      const tint = !pct ? "transparent" : pct > 0 ? "var(--green)" : "var(--red)";
      return <button key={m.id} aria-pressed={market.id === m.id} onClick={() => focus(m.id)}
        style={{ background: "color-mix(in srgb, "+tint+" "+Math.min(48,10+Math.abs(pct ?? 0)*4)+"%, var(--surface-inset))" }}>
        <small>{m.sector} · {m.id}</small><strong>{m.name}</strong>
        <span>{pct === null ? "No trades" : (pct > 0 ? "+" : "")+pct.toFixed(2)+"%"}</span>
      </button>;
    })}</div>
    <Candles key={market.id} bars={market.candles ?? []}/>
    <Depth data={data} market={market.id} />
    <LiquidityMap data={data} />
    <Flows data={data} market={market.id} />
  </div>;
}
