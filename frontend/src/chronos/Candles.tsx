import { useState } from "react";
import type { Candle } from "./model";

export function Candles({ bars }: { bars: Candle[] }) {
  const [cursor, point] = useState<string>();
  if (!bars.length) return <p>No executions for this instrument yet.</p>;
  const low = Math.min(...bars.map(b => b.low));
  const high = Math.max(...bars.map(b => b.high));
  const volume = Math.max(1, ...bars.map(b => b.volume));
  const y = (price: number) => high === low ? 92 : 162 - 142 * (price-low)/(high-low);
  const step = 568 / bars.length;
  const w = Math.min(30,step*.68);
  const selected = bars.find(b => b.time === cursor) ?? bars[bars.length-1];
  const minute = (bar: Candle) => String(BigInt(bar.time) / 60000000000n);
  return <div className="nx-chart">
    <div className="ch-row">
      <h3>Minute {minute(selected)}</h3>
      <span>O {selected.open} · H {selected.high} · L {selected.low} · C {selected.close}</span>
      <small>{selected.volume} units · {selected.count} trades</small>
    </div>
    <svg viewBox="0 0 660 240" role="img" aria-label="One-minute candlesticks with traded volume">
      {(high === low ? [high] : [...new Set([high, Math.round((high+low)/2), low])]).map(price =>
        <g key={price}><path d={"M0 " + y(price) + "h568"} stroke="var(--line-soft)" />
          <text x="575" y={y(price)+4}>{price}</text></g>)}
      {bars.map((b,i) => {
        const color = b.close < b.open ? "var(--red)" : "var(--green)";
        const x = step*(i+.5), h = b.volume/volume*34;
        return <g key={b.time} onPointerEnter={() => point(b.time)} fill={color}>
          <rect x={x-step/2} width={step} height="218" fill="var(--text)" opacity={b === selected ? .08 : 0} />
          <path d={"M"+x+" "+y(b.high)+"V"+y(b.low)} stroke={color}/>
          <rect x={x-w/2} y={y(Math.max(b.open,b.close))} width={w} height={Math.max(2,Math.abs(y(b.close)-y(b.open)))}/>
          <rect x={x-w/2} y={212-h} width={w} height={h} opacity=".55"/>
          {i % Math.ceil(bars.length/7) === 0 && <text x={x} y="233" textAnchor="middle">{minute(b)}</text>}
        </g>;
      })}
    </svg>
    <label>Inspect active minute<input type="range" min="0" max={bars.length-1} value={bars.indexOf(selected)}
      onChange={e => point(bars[e.target.valueAsNumber].time)} /></label>
    <small>Latest {bars.length} active minutes · Gaps omitted · Last candle may be in progress</small>
  </div>;
}
