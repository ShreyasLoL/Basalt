import { NumberField } from "./Fields";
import { pathLabels } from "./model";
import { paths, type Draft } from "./plan";
import type { EditorProps } from "./WorldEditor";

type Values = Draft["defaults"];

function Paths({ values, set, fallback }: { values: Values; set: (v: Values) => void; fallback?: Values }) {
  return <div className="ch-grid">{paths.map(path =>
    <label key={path}>{pathLabels[path]}
      <input type="text" spellCheck={false} placeholder={fallback?.[path] || "0"} value={values[path] ?? ""}
        onChange={e => set({ ...values, [path]: e.target.value })} />
    </label>)}</div>;
}

export function LatencyEditor({ draft, change }: EditorProps) {
  const { profiles, defaults } = draft;
  const next = Array.from({ length: 256 }, (_, i) => i + 1).find(id =>
    id <= (draft.world.population ?? 96) && profiles.every(p => p.actor !== id));
  return <div className="ch-stack">
    <p>Use nanoseconds. Enter a constant <code>10</code>, a uniform range <code>5..15</code> or samples <code>[5, 5, 20]</code>.</p>
    <Paths values={defaults} set={v => change({ defaults: v })} />
    <h3>Participant overrides</h3>
    <p>Empty fields inherit the corresponding default. Enter 0 for immediate delivery.</p>
    {profiles.map((p, i) => {
      const patch = (update: Partial<typeof p>) =>
        change({ profiles: profiles.map((row, j) => j === i ? { ...row, ...update } : row) });
      return <details key={i} open>
        <summary>Override {i + 1} · Actor {p.actor || "—"}</summary>
        <div className="ch-row">
          <NumberField label="Override actor" min={1} max={draft.world.population ?? 96} value={p.actor} onChange={actor => patch({ actor })} />
          <button className="text-button" onClick={() => change({ profiles: profiles.filter((_, j) => j !== i) })}>Remove override</button>
        </div>
        <Paths values={p.paths} fallback={defaults} set={paths => patch({ paths })} />
      </details>;
    })}
    <button className="subtle-button" disabled={!next} onClick={() => next &&
      change({ profiles: [...profiles, { actor: next, paths: {} }] })}>Add participant override</button>
  </div>;
}
