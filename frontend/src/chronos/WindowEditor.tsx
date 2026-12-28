import { runLimits } from "./limits";
import { NumberField, TimeField } from "./Fields";
import { effectLabels, requiresDelay, type Intervention } from "./model";

export const halt: Intervention = { effect:"halt", after:0, length:1000, actor:0, extra_ns:"0" };

interface Props { value: Intervention; set: (next: Intervention) => void; locked?: boolean }

export function WindowEditor({ value: v, set, locked }: Props) {
  return <div className="ch-grid">
    <label>Intervention<select value={v.effect} onChange={e => {
      const effect = e.target.value as Intervention["effect"];
      set({ ...v, effect, extra_ns:requiresDelay(effect) ? "1000000000" : "0" });
    }}>{Object.entries(effectLabels).map(([key,label]) => <option key={key} value={key}>{label}</option>)}</select></label>
    <NumberField label="Actor (0 for all)" max={256} value={v.actor} onChange={actor => set({ ...v, actor })} />
    {!locked && <NumberField label="After revision" max={runLimits.events - 1} value={v.after} onChange={after => set({ ...v, after })} />}
    <NumberField label="Duration in events" min={1} max={runLimits.events} value={v.length} onChange={length => set({ ...v, length })} />
    {requiresDelay(v.effect) && <TimeField label="Added delay (ns)" value={v.extra_ns} onChange={extra_ns => set({ ...v, extra_ns })} />}
  </div>;
}
