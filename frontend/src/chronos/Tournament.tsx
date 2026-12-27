import { useState } from "react";
import { NumberField } from "./Fields";
import { waitMessage } from "./trial";
import { ForwardPanel } from "./ForwardPanel";
import { download } from "./files";
import { edit } from "./plan";
import { axes, sweep, type Axis, type Campaign } from "./sweep";
import type { Controller, Session } from "./useSession";

export function Tournament({ control, session }: { control: Controller; session: Session }) {
  const [actor, choose] = useState(1);
  const [axis, vary] = useState<Axis>("strategy");
  const [points, values] = useState("1000, 3000, 6000");
  const [seed, first] = useState(0);
  const [progress, update] = useState("");
  const [waiting, setWaiting] = useState(false);
  const [last, show] = useState<Campaign>();
  function run() {
    update("");
    void control.work("Running sweep…", async signal => {
      const study = await sweep(session,actor,axis,points,seed,signal,(n,total) => update(n+" of "+total),setWaiting);
      return () => { show(study); control.inform("Completed " + study.rows.length + " variants."); };
    });
  }
  return <div className="ch-stack">
    <h2>Parameter sweep</h2>
    <p>Each variant changes one participant’s settings. All four streams share the same seed in a trial. Rank by total actor P&amp;L over the first two seeds. The third seed is held out of the ranking.</p>
    <fieldset disabled={!!control.pending} className="ch-stack">
      <div className="ch-row">
        <label>Test participant<select value={actor} onChange={e => choose(+e.target.value)}>
          {session.result.inspection.actors.map(a => <option key={a.id} value={a.id}>Actor {a.id} · {a.market}</option>)}</select></label>
        <label>Vary<select value={axis} onChange={e => vary(e.target.value as Axis)}>
          {Object.entries(axes).map(([k,v]) => <option key={k} value={k}>{v}</option>)}</select></label>
        <NumberField label="Starting seed" value={seed} onChange={first}/>
      </div>
      {axis !== "strategy" && <label>Values separated by commas<input value={points} maxLength={180} onChange={e => values(e.target.value)} /></label>}
      {session.result.status !== "horizon" ? <p>Resume to the horizon before running a sweep.</p> :
        <button className="primary-button" onClick={run}>Run sweep</button>}
    </fieldset>
    {control.pending === "Running sweep…" && <div className="ch-row"><span>Completed {progress || "0"}</span>
      {waiting && <span role="status">{waitMessage}</span>}
      <button className="text-button" onClick={control.stop}>Cancel sweep</button></div>}
    {session.result.status === "horizon" && <ForwardPanel control={control} session={session} actor={actor} axis={axis} points={points} />}
    {last && <>
      <h3>{axes[last.axis]} · Actor {last.actor} · Seeds {last.rows[0].samples.map(s => s.seed).join(", ")}</h3>
      <div className="table-scroll" tabIndex={0}><table aria-label="Sweep rankings">
        <thead><tr><th>Variant</th><th>Training P&amp;L</th><th>Holdout P&amp;L</th><th>Holdout market trades</th><th>Settings</th></tr></thead>
        <tbody>{last.rows.map(r => <tr key={r.label}>
          <td>{r.label}</td><td>{r.score}</td><td>{r.samples[2].pnl}</td><td>{r.samples[2].trades}</td>
          <td><button className="text-button" disabled={!!control.pending} onClick={() => {
            control.change(edit({ schema:1, config:r.config, until_ns:last.until }));
            control.inform("Variant loaded with original seeds. Run from start to apply.");
          }}>Load {r.label}</button></td>
        </tr>)}</tbody>
      </table></div>
      <p>One holdout seed is a diagnostic. Repeated selection on its results introduces bias. Validate changes on fresh seeds.</p>
      <button className="subtle-button" onClick={() => download("sweep",last)}>Export sweep</button>
    </>}
  </div>;
}
