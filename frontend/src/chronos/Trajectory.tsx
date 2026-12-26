import { useState } from "react";
import { download } from "./files";
import { execute, type PathPoint } from "./model";
import type { Controller, Session } from "./useSession";

export function Trajectory({ session, control, id }: { session: Session; control: Controller; id: number }) {
  const [rows, set] = useState<PathPoint[]>([]);
  const [index, cursor] = useState(0);
  const [metric, select] = useState<"wealth"|"cash"|"known"|"reserved">("wealth");
  const cp = session.result.checkpoint;
  function load() {
    void control.work("Sampling actor history…", async signal => {
      const result = await execute({ schema:1, config:cp.config, until_ns:session.until, max_events:cp.events,
        trace_limit:0, track_actor:id },signal);
      const path = result.inspection.path;
      if (result.checkpoint.sha256 !== cp.sha256 || !path?.length || path.at(-1)?.revision !== cp.events)
        throw new Error("Could not verify the actor history.");
      return () => { set(path); cursor(path.length-1); control.inform("Verified " + path.length + " portfolio samples."); };
    });
  }
  if (!rows.length) return <button className="subtle-button" disabled={!!control.pending} onClick={load}>Load actor history</button>;
  const values = rows.map(r => BigInt(r[metric]));
  const min = values.reduce((a,b) => a < b ? a : b), max = values.reduce((a,b) => a > b ? a : b);
  const x = (i: number) => rows[i].revision / Math.max(1,cp.events)*590+5;
  const y = (i: number) => max === min ? 70 : 134-Number(12800n*(values[i]-min)/(max-min))/100;
  return <div className="nx-chart">
    <div className="ch-row">
      <label>Portfolio history<select value={metric} onChange={e => select(e.target.value as typeof metric)}>
        <option value="wealth">Marked wealth</option><option value="cash">Settled cash</option>
        <option value="known">Reported cash</option><option value="reserved">Reserved cash</option>
      </select></label>
      <button className="text-button" onClick={() => download("actor-"+id,{ actor:id, checkpoint:cp.sha256, rows })}>Export samples</button>
    </div>
    <svg viewBox="0 0 600 140" role="img" aria-label={metric+" by revision"}>
      <polyline points={values.map((_,i) => x(i)+","+y(i)).join(" ")} fill="none" stroke="var(--green)" strokeWidth="2"/>
      <line x1={x(index)} x2={x(index)} y1="0" y2="140" stroke="var(--muted)"/>
      <circle cx={x(index)} cy={y(index)} r="4" fill="var(--amber)"/>
    </svg>
    <label>Revision {rows[index].revision} · {rows[index].time} ns · {values[index].toLocaleString()} minor units
      <input aria-label="Portfolio sample" type="range" min={0} max={rows.length-1} value={index} onChange={e => cursor(+e.target.value)}/>
    </label>
    <small>Sample range {min.toLocaleString()} – {max.toLocaleString()} · {rows.length} observations</small>
  </div>;
}
