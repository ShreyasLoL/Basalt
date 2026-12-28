import { sameCheckpoint } from "./checkpoint";
import type { Session } from "./useSession";
import { mean } from "./Timing";
import { OutcomePanel } from "./OutcomePanel";
import { settingsDiff } from "./settingsDiff";

export interface CompareProps { baseline: Session; current: Session }

export function Compare({ baseline, current }: CompareProps) {
  const a = baseline.result;
  const b = current.result;
  const identical = sameCheckpoint(a.checkpoint, b.checkpoint);
  const conflict = !identical && a.checkpoint.sha256 === b.checkpoint.sha256;
  const differences = settingsDiff(a.checkpoint.config, b.checkpoint.config);
  const changed = [...new Set(differences.map(row => row.path.split(/[.\[]/)[0]))];
  const counts = ["trades", "sent", "accepted", "cancelled", "rejected", "overloaded", "decisions", "skipped", "deliveries", "peak_pending"];
  return <div className="ch-stack">
    <h2>Run comparison</h2>
    <p>Baseline {a.checkpoint.sha256.slice(0,12)} · Current {b.checkpoint.sha256.slice(0,12)}</p>
    {baseline.until !== current.until || a.status !== "horizon" || b.status !== "horizon" ?
      <p className="warning">The runs span different horizons or stopped on an event budget. Use matching completed horizons for a controlled comparison.</p> :
      <p>Both runs reached {current.until} ns.</p>}
    <p>{changed.length ? "Changed settings · " + changed.join(", ") : "Same configuration"} · {identical ? "Identical checkpoints" : "Different checkpoints"}</p>
    {conflict && <p className="warning">Conflicting checkpoint data shares one ID. Verify both runs before using the comparison.</p>}
    {!!differences.length && <details>
      <summary>Inspect {differences.length} changed inputs</summary>
      <p>Array positions start at zero. Absent settings may inherit a default.</p>
      <div className="table-scroll" tabIndex={0}><table aria-label="Configuration changes">
        <thead><tr><th>Input</th><th>Baseline</th><th>Current</th></tr></thead>
        <tbody>{differences.map(d => <tr key={d.path}><td>{d.path}</td><td>{d.before}</td><td>{d.after}</td></tr>)}</tbody>
      </table></div>
    </details>}
    <div className="table-scroll" tabIndex={0}><table aria-label="Run comparison">
      <thead><tr><th>Measure</th><th>Baseline</th><th>Current</th><th>Change</th></tr></thead>
      <tbody>{counts.map(k => {
        const av = a.summary[k], bv = b.summary[k];
        const valid = typeof av === "number" && typeof bv === "number";
        const delta = valid ? bv - av : null;
        return <tr key={k}><td>{k.replaceAll("_"," ")}</td><td>{av ?? "—"}</td><td>{bv ?? "—"}</td>
          <td>{delta === null ? "—" : (delta > 0 ? "+" : "") + delta}</td></tr>;
      })}</tbody>
    </table></div>
    <p>Mean wait (ns) · {mean(a.observed.waiting)} → {mean(b.observed.waiting)}<br />
      Mean send to completion (ns) · {mean(a.observed.sent_to_completion)} → {mean(b.observed.sent_to_completion)}</p>
    <h3>Most recent buyer</h3>
    <p>Actor {a.inspection.fills[0]?.buyer ?? "—"} → Actor {b.inspection.fills[0]?.buyer ?? "—"}</p>
    <OutcomePanel baseline={baseline} current={current} />
    <details><summary>Baseline settings</summary><pre tabIndex={0}>{JSON.stringify(a.checkpoint.config,null,2)}</pre></details>
  </div>;
}
