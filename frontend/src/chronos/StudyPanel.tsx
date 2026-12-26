import { useState } from "react";
import { Effects } from "./Effects";
import { NumberField } from "./Fields";
import { download } from "./files";
import { study, type PairMode, type Study } from "./study";
import type { Controller } from "./useSession";
import type { CompareProps } from "./Compare";

export interface StudyProps extends CompareProps { control: Controller }

export function StudyPanel({ baseline, current, control }: StudyProps) {
  const [first, start] = useState(0);
  const [count, size] = useState(4);
  const [mode, choose] = useState<PairMode>("ties");
  const [completed, progress] = useState(0);
  const [output, display] = useState<Study>();
  const active = control.pending === "Running matched seeds…";
  function repeat() {
    progress(0);
    void control.work("Running matched seeds…", async signal => {
      const result = await study(baseline, current, first, count, mode, signal, progress);
      return () => {
        display(result);
        control.inform("Completed " + result.rows.length + " paired trials.");
      };
    });
  }
  const trades = (arm: "baseline" | "current") => output?.rows.reduce((sum, row) => sum + row[arm].trades, 0);
  return <section className="ch-stack">
    <h3>Matched seeds</h3>
    <p>Repeat these two completed runs in sequence. Each pair uses the same seed for the selected streams. Other settings come from the original runs.</p>
    <fieldset className="ch-row" disabled={!!control.pending}>
      <label>Streams<select value={mode} onChange={e => choose(e.target.value as PairMode)}>
        <option value="ties">Arrival ties</option><option value="all">All four</option>
      </select></label>
      <NumberField label="First seed" value={first} onChange={start} />
      <NumberField label="Pairs" value={count} min={1} max={24} onChange={size} />
      <button className="subtle-button" onClick={repeat}>Run pairs</button>
    </fieldset>
    {active && <div className="ch-row" role="status">Completed {completed} of {count*2} runs
      <button className="text-button" onClick={control.stop}>Stop study</button></div>}
    {output && <>
      <p>Last completed study · {output.mode === "all" ? "All four streams" : "Arrival ties"} · {output.rows.length} pairs · Total trades {trades("baseline")} → {trades("current")}</p>
      <div className="table-scroll" tabIndex={0}><table aria-label="Paired seed results">
        <thead><tr>{["Seed","Trades","Latest buyer","Rejected","Skipped wakes"].map(s => <th key={s}>{s}</th>)}</tr></thead>
        <tbody>{output.rows.map(({ seed, baseline: a, current: b }) => <tr key={seed}>
          <td>{seed}</td><td>{a.trades} → {b.trades}</td><td>{a.latestBuyer ?? "—"} → {b.latestBuyer ?? "—"}</td>
          <td>{a.rejected} → {b.rejected}</td><td>{a.skipped} → {b.skipped}</td>
        </tr>)}</tbody>
      </table></div>
      <Effects analysis={output.analysis} />
      <button className="subtle-button" onClick={() => download("study", output)}>Export paired study</button>
    </>}
  </section>;
}
