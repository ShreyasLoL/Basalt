import { useState } from "react";
import { Effects } from "./Effects";
import { waitMessage } from "./trial";
import { NumberField } from "./Fields";
import { download } from "./files";
import { pack } from "./bundle";
import { edit } from "./plan";
import { replayPair, type VerifiedPair } from "./replayPair";
import { study, type PairMode, type Study } from "./study";
import type { Controller } from "./useSession";
import type { CompareProps } from "./Compare";

export interface StudyProps extends CompareProps { control: Controller }

export function StudyPanel({ baseline, current, control }: StudyProps) {
  const [first, start] = useState(0);
  const [count, size] = useState(4);
  const [mode, choose] = useState<PairMode>("ties");
  const [completed, progress] = useState(0);
  const [waiting, setWaiting] = useState(false);
  const [output, display] = useState<Study>();
  const [pair, select] = useState<VerifiedPair>();
  function verify(output: Study, seed: number) {
    void control.work("Verifying seed " + seed + "…", async signal => {
      const verified = await replayPair(output,seed,signal);
      return () => { select(verified); control.inform("Verified both outcomes for seed " + seed + "."); };
    });
  }
  function open(pair: VerifiedPair) {
    control.pin(pair.baseline);
    control.openCheckpoint(edit({ schema:1, config:pair.current.result.checkpoint.config,
      until_ns:pair.current.until }),pair.current);
    control.inform("Loaded the comparison for seed " + pair.seed + ".");
  }
  const active = control.pending === "Running matched seeds…";
  function repeat() {
    progress(0);
    void control.work("Running matched seeds…", async signal => {
      const result = await study(baseline, current, first, count, mode, signal, progress, setWaiting);
      return () => {
        select(undefined);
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
      {waiting && <span>{waitMessage}</span>}
      <button className="text-button" onClick={control.stop}>Stop study</button></div>}
    {output && <>
      <p>Last completed study · {output.mode === "all" ? "All four streams" : "Arrival ties"} · {output.rows.length} pairs · Total trades {trades("baseline")} → {trades("current")}</p>
      <div className="table-scroll" tabIndex={0}><table aria-label="Paired seed results">
        <thead><tr>{["Seed","Trades","Latest buyer","Rejected","Skipped wakes","Reproduce"].map(s => <th key={s}>{s}</th>)}</tr></thead>
        <tbody>{output.rows.map(({ seed, baseline: a, current: b }) => <tr key={seed}>
          <td>{seed}</td><td>{a.trades} → {b.trades}</td><td>{a.latestBuyer ?? "—"} → {b.latestBuyer ?? "—"}</td>
          <td>{a.rejected} → {b.rejected}</td><td>{a.skipped} → {b.skipped}</td>
          <td><button className="text-button" disabled={!!control.pending}
            onClick={() => verify(output,seed)}>Verify seed {seed}</button></td>
        </tr>)}</tbody>
      </table></div>
      {pair && <div className="ch-stack">
        <p>Verified seed {pair.seed} · {pair.baseline.result.checkpoint.sha256.slice(0,12)} → {pair.current.result.checkpoint.sha256.slice(0,12)}.
          Opening the pair replaces your editor and comparison. Export this study first to keep the other seeds.</p>
        <div className="ch-row">
          <button className="subtle-button" disabled={!!control.pending} onClick={() => open(pair)}>Open seed {pair.seed}</button>
          <button className="subtle-button" onClick={() => download("seed-" + pair.seed,pack(pair.baseline,pair.current))}>Save verified comparison</button>
        </div>
      </div>}
      <Effects analysis={output.analysis} />
      <button className="subtle-button" onClick={() => download("study", output)}>Export paired study</button>
    </>}
  </section>;
}
