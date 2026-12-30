import { NumberField, TimeField } from "./Fields";
import { queueLimits } from "./limits";
import { economyLabels } from "./model";
import { initialEvents, seeds, type Draft } from "./plan";

export interface EditorProps {
  draft: Draft;
  change: (patch: Partial<Draft>) => void;
}

export function WorldEditor({ draft, change }: EditorProps) {
  const w = draft.world;
  const minimum = initialEvents(draft);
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
    <details><summary>Random seeds</summary>
      <div className="ch-grid">{seeds.map(seed =>
        <NumberField key={seed} label={({ tie_seed: "Tie seed", economy_seed: "Economy seed", strategy_seed: "Strategy seed", latency_seed: "Latency seed" })[seed]}
        value={w[seed] ?? 42} onChange={value => patch({ [seed]: value })} />)}</div>
    </details>
    <details><summary>Queue limits</summary>
      <div className="ch-grid">
        {queueLimits.map(({ key, label, initial, max }) =>
          <NumberField key={key} label={label} min={key === "capacity" ? minimum : 1} max={max}
            value={w[key] ?? initial} onChange={value => patch({ [key]: value })} />)}
      </div>
      <p>The initial schedule needs {minimum} slots. Later events can use more.</p>
    </details>
  </div>;
}
