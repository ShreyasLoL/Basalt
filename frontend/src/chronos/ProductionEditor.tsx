import type { Production } from "./model";
import { NumberField } from "./Fields";

const base: Production = { start:2, periods:2, firm:1, capacity_bps:10000, demand_bps:10000, overhead_bps:10000 };
const scenarios = {
  "Supply outage": { ...base, capacity_bps:0 },
  "Demand slump": { ...base, firm:0, demand_bps:2500 },
  "Cost pressure": { ...base, overhead_bps:40000 },
  "Expansion": { ...base, capacity_bps:15000, demand_bps:15000 },
};

export function ProductionEditor({ value, set }: { value?: Production; set: (v?: Production) => void }) {
  return <div className="ch-stack">
    <h3>Operating shock</h3>
    <p>One window applied at company closes every 30 virtual seconds. The first close occurs at 30,000,000,001 ns.</p>
    <div className="ch-row">{Object.entries(scenarios).map(([label,spec]) =>
      <button key={label} className="subtle-button" onClick={() => set(spec)}>{label}</button>)}</div>
    {value && <>
      <p>10,000 basis points keeps the original level. Companies 1–12 correspond to markets 9001–9012.</p>
      <div className="ch-grid">{(["firm","start","periods","capacity_bps","demand_bps","overhead_bps"] as const).map((k,i) =>
        <NumberField key={k} label={["Company (0 for all)","First period","Periods","Capacity (bps)","Demand (bps)","Overhead (bps)"][i]}
          min={i === 1 || i === 2 ? 1 : 0} max={[12,10000,10000,20000,20000,40000][i]}
          value={value[k]} onChange={n => set({ ...value, [k]:n })} />)}</div>
      <button className="text-button" onClick={() => set()}>Remove operating shock</button>
    </>}
  </div>;
}
