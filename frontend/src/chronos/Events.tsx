import { runLimits } from "./limits";
import { useEffect, useState } from "react";
import type { Controller, Session } from "./useSession";
import type { Matches, Trace } from "./model";
import { seek } from "./timeline";
import { EventSearch } from "./EventSearch";

function activity(row: Trace) {
  if (row.outcome) return row.outcome;
  if (row.instruction) return row.instruction.action + " #" + row.instruction.order;
  if (row.response?.error) return row.response.error;
  if (row.changes) return row.changes.map(c => "#" + c.order + " " + c.status).join(", ");
  if (row.quote) return "Market " + row.quote.market + " · seq " + row.quote.seq;
  return row.response?.order && row.response.order !== "0" ? "#" + row.response.order : "—";
}

export interface EventsProps {
  session: Session;
  control: Controller;
}

export function Events({ session, control, initialPage }: EventsProps & { initialPage?:Matches }) {
  const { result, offset } = session;
  const { trace, checkpoint } = result;
  const [phase, filter] = useState("");
  const [entity, focus] = useState("");
  const [selected, select] = useState<number>();
  const [jump, setJump] = useState(String(offset + 1));
  const revisions = new Map(trace.map((row,index) => [row.event,offset + index + 1]));
  const visible = trace.filter(row => (!phase || row.phase === phase) && (!entity || String(row.entity) === entity));
  const active = visible.find(r => r.event === selected) ?? visible[0];
  // Event IDs are assigned at scheduling time. Only commit order identifies a cut.
  const revision = active ? revisions.get(active.event)! : 0;
  function replayTo(n: number) {
    void control.work("Replaying to event…", async signal => {
      const next = await seek(session,n,signal);
      return () => { control.display(next); control.inform("Timeline moved to revision " + n + "."); };
    });
  }
  const count = control.draft.rows || runLimits.pageRows;
  const previous = Math.max(0, offset - count);
  const next = offset + trace.length;
  useEffect(() => {
    filter(""); focus(""); select(undefined); setJump(String(offset + 1));
  }, [offset]);
  function load(start: number) {
    void control.windowAt(start);
  }
  return <div className="ch-stack">
    <div className="ch-row"><h2>Event log</h2>
      <span>{trace.length ? (offset+1) + "–" + next : "No rows loaded"} of {checkpoint.events.toLocaleString()}</span>
    </div>
    <EventSearch session={session} control={control} initialPage={initialPage} active={active} jump={revision => {
      if (revision === offset + 1 && trace.length) {
        filter(""); focus(""); select(undefined);
      } else load(revision-1);
    }} />
    <div className="ch-row">
      <button className="subtle-button" disabled={!offset || !!control.pending} onClick={() => load(previous)}>Previous</button>
      <button className="subtle-button" disabled={next >= checkpoint.events || !!control.pending}
        onClick={() => load(next)}>{trace.length ? "Next" : "Load trace"}</button>
      <label>Start at revision<input type="number" min={1} max={checkpoint.events} value={jump} onChange={e => setJump(e.target.value)} /></label>
      <button className="subtle-button" disabled={!Number.isInteger(+jump) || +jump < 1 || +jump > checkpoint.events || !!control.pending}
        onClick={() => load(+jump-1)}>Go</button>
    </div>
    <div className="ch-row">
      <label>Phase<select value={phase} onChange={e => filter(e.target.value)}>
        <option value="">All phases</option>{[...new Set(trace.map(r => r.phase))].map(p => <option key={p}>{p}</option>)}
      </select></label>
      <label>Entity<input type="search" inputMode="numeric" placeholder="Actor or market" value={entity} onChange={e => focus(e.target.value)} /></label>
      <span>{visible.length} in window</span>
    </div>
    {active ? <>
      <div className="table-scroll" tabIndex={0}><table aria-label="Chronos events">
        <thead><tr>{["Event", "Revision", "Time (ns)", "Phase", "Entity", "Parent", "Activity"].map(x => <th key={x}>{x}</th>)}</tr></thead>
        <tbody>{visible.map(r => <tr key={r.event} className={active.event === r.event ? "ch-selected" : ""}>
          <td><button className="text-button" aria-pressed={active.event === r.event} onClick={() => select(r.event)}>#{r.event}</button></td>
          <td>{revisions.get(r.event)}</td><td>{r.time_ns}</td><td>{r.phase}</td><td>{r.entity}</td><td>{r.parent || "Root"}</td><td>{activity(r)}</td>
        </tr>)}</tbody>
      </table></div>
      <h3>Event #{active.event} · {active.phase} · Round {active.round}</h3>
      <div className="ch-row">
        <span>Revision {revision}</span>
        <button className="subtle-button" disabled={!!control.pending} onClick={() => replayTo(revision-1)}>Stop before event</button>
        <button className="subtle-button" disabled={!!control.pending} onClick={() => replayTo(revision)}>Stop after event</button>
      </div>
      <pre tabIndex={0}>{JSON.stringify(active, null, 2)}</pre>
    </> : <p>{trace.length ? "No matching events. Clear the filters or try another window." : "Load a trace or advance the simulation to inspect events."}</p>}
  </div>;
}
