import { NumberField, TimeField } from "./Fields";
import { economyLabels } from "./model";
import { initialEvents, seeds, type Draft } from "./plan";

export interface EditorProps {
  draft: Draft;
  change: (patch: Partial<Draft>) => void;
}

export function WorldEditor({ draft, change }: EditorProps) {
  const w = draft.world;
  function patch(values: Partial<typeof w>) { change({ world: { ...w, ...values } }); }
  return <div className="ch-stack">
    <div className="ch-grid">
      <label>Economy<select value={w.scenario ?? "equilibrium"} onChange={e => patch({ scenario: e.target.value })}>
        {Object.entries(economyLabels).map(([key, label]) => <option key={key} value={key}>{label}</option>)}
      </select></label>
      <NumberField label="Traders" min={12} max={256} value={w.population ?? 96} onChange={population => patch({ population })} />
    </div>
    <label className="ch-check"><input type="checkbox" checked={w.autonomous ?? true}
      onChange={e => patch({ autonomous: e.target.checked })} />Autonomous strategies</label>
    <p>{w.autonomous === false ? "Only scheduled orders and cancellations will trade." :
      "Traders observe, decide and wait for their private reports before acting again."}</p>
    {w.autonomous !== false && <TimeField label="Strategy cadence unit (ns)" value={w.cadence_ns ?? "1000000000"}
      onChange={cadence_ns => patch({ cadence_ns })} />}
    <h3>Random seeds</h3>
    <div className="ch-grid">{seeds.map(seed =>
      <NumberField key={seed} label={({ tie_seed: "Tie seed", economy_seed: "Economy seed", strategy_seed: "Strategy seed", latency_seed: "Latency seed" })[seed]}
        value={w[seed] ?? 42} onChange={value => patch({ [seed]: value })} />)}</div>
    <details><summary>Queue limits</summary>
      <div className="ch-grid">
        <NumberField label="Service slots" min={1} max={100000} value={w.service_limit ?? 1024}
          onChange={service_limit => patch({ service_limit })} />
        <NumberField label="Pending events" min={initialEvents(draft)} max={100000} value={w.capacity ?? 100000}
          onChange={capacity => patch({ capacity })} />
        <NumberField label="Same-time events" min={1} max={1000000} value={w.cascade ?? 100000}
          onChange={cascade => patch({ cascade })} />
      </div>
      <p>The initial schedule needs {initialEvents(draft)} slots. Later events can use more.</p>
    </details>
  </div>;
}
