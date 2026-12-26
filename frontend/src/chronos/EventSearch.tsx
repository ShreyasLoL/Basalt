import { useState } from "react";
import type { EventsProps } from "./Events";
import type { Lookup, Matches, Trace } from "./model";
import { lookupEvents, validId } from "./lookup";
import { download } from "./files";

const modes = { order:"Order ID", event:"Event ID", parent:"Children of event" };
type Mode = Lookup["by"];
interface Props extends EventsProps {
  active?: Trace;
  jump: (revision:number) => void;
  initialPage?: Matches;
}

export function EventSearch({ session, control, active, jump, initialPage }: Props) {
  const [by, choose] = useState<Mode>(initialPage?.by ?? "order");
  const [id, enter] = useState(initialPage?.id ?? "");
  const [page, show] = useState<Matches | undefined>(initialPage);
  function search(by: Mode, id: string, after = 0) {
    choose(by);
    enter(id);
    void control.work("Searching committed history…",async signal => {
      const found = await lookupEvents(session,{ by,id,after },signal);
      return () => {
        show(found);
        control.inform("Found " + found.count + " matching events after revision " + after + ".");
      };
    });
  }
  const orders = [...new Set([active?.instruction?.order,active?.response?.order,
    ...(active?.changes ?? []).map(c => c.order)].filter((v): v is string => !!v && validId(v)))];
  return <div className="ch-stack">
    <fieldset className="ch-row" disabled={!!control.pending}>
      <label>Search by<select value={by} onChange={e => choose(e.target.value as Mode)}>
        {Object.entries(modes).map(([key,label]) => <option key={key} value={key}>{label}</option>)}
      </select></label>
      <label>Lookup ID<input type="search" inputMode="numeric" maxLength={20} value={id}
        onChange={e => enter(e.target.value)} onKeyDown={e => {
          if (e.key === "Enter" && validId(id)) { e.preventDefault(); search(by,id); }
        }}/></label>
      <button className="subtle-button" disabled={!validId(id)} onClick={() => search(by,id)}>Search whole run</button>
      {active && <>
        {!!active.parent && <button className="text-button" onClick={() => search("event",String(active.parent))}>Find parent #{active.parent}</button>}
        <button className="text-button" onClick={() => search("parent",String(active.event))}>Children of #{active.event}</button>
        {orders.slice(0,4).map(order => <button key={order} className="text-button" onClick={() => search("order",order)}>Trace order #{order}</button>)}
      </>}
    </fieldset>
    {page && <div className="ch-stack">
      <div className="ch-row">
        <strong>{modes[page.by]} {page.id} · {page.hits.length} of {page.count} after revision {page.after}</strong>
        <button className="text-button" onClick={() => show(undefined)}>Close matches</button>
        <button className="text-button" onClick={() => download("event-matches",{ checkpoint:session.result.checkpoint.sha256,page })}>Export match page</button>
      </div>
      {page.by === "order" && <p>Matches instructions, acknowledgements and account reports that reference this order ID.</p>}
      {!!page.hits.length && <div className="table-scroll" tabIndex={0}><table aria-label="Matching events">
        <thead><tr>{["Revision","Event","Time (ns)","Phase","Entity","Outcome"].map(label => <th key={label}>{label}</th>)}</tr></thead>
        <tbody>{page.hits.map(row => <tr key={row.revision}>
          <td><button className="text-button" disabled={!!control.pending} onClick={() => jump(row.revision)}>Open #{row.revision}</button></td>
          <td>{row.event}</td><td>{row.time_ns}</td><td>{row.phase}</td><td>{row.entity}</td>
          <td>{row.outcome || (row.trades ? row.trades + " fills" : "—")}</td>
        </tr>)}</tbody>
      </table></div>}
      {page.count > page.hits.length && <button className="subtle-button" disabled={!!control.pending}
        onClick={() => search(page.by,page.id,page.hits.at(-1)!.revision)}>Next matches</button>}
    </div>}
  </div>;
}
