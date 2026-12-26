import { NumberField, TimeField } from "./Fields";
import type { Intervention } from "./model";

export const halt: Intervention = { effect:"halt", after:0, length:1000, actor:0, extra_ns:"0" };
export const effects = {
  halt: "Reject new orders at settlement",
  buy_freeze: "Reject purchases at settlement",
  withdraw: "Withdraw autonomous liquidity",
  liquidate: "Sell available inventory at one tick",
  quotes: "Delay market data", reports: "Delay private reports", service: "Slow exchange service",
};

interface Props { value: Intervention; set: (next: Intervention) => void; locked?: boolean }

export function WindowEditor({ value: v, set, locked }: Props) {
  const lag = (effect: string) => ["quotes","reports","service"].includes(effect);
  return <div className="ch-grid">
    <label>Intervention<select value={v.effect} onChange={e => {
      const effect = e.target.value as Intervention["effect"];
      set({ ...v, effect, extra_ns:lag(effect) ? "1000000000" : "0" });
    }}>{Object.entries(effects).map(([key,label]) => <option key={key} value={key}>{label}</option>)}</select></label>
    <NumberField label="Actor (0 for all)" max={256} value={v.actor} onChange={actor => set({ ...v, actor })} />
    {!locked && <NumberField label="After revision" max={99999} value={v.after} onChange={after => set({ ...v, after })} />}
    <NumberField label="Duration in events" min={1} max={100000} value={v.length} onChange={length => set({ ...v, length })} />
    {lag(v.effect) && <TimeField label="Added delay (ns)" value={v.extra_ns} onChange={extra_ns => set({ ...v, extra_ns })} />}
  </div>;
}
