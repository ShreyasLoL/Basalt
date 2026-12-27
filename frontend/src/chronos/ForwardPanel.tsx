import { useState } from "react";
import { walkForward } from "./forward";
import { waitMessage } from "./trial";
import { axes, type Axis } from "./sweep";
import { download } from "./files";
import type { Controller, Session } from "./useSession";

interface Props { session: Session; control: Controller; actor: number; axis: Axis; points: string }

export function ForwardPanel({ session,control,actor,axis,points }: Props) {
  const [output,show] = useState<Awaited<ReturnType<typeof walkForward>>>();
  const [progress,update] = useState("");
  const [waiting,setWaiting] = useState(false);
  function test() {
    update("");
    void control.work("Testing forward windows…", async signal => {
      const result = await walkForward(session,actor,axis,points,signal,(i,n) => update(i+" / "+n),setWaiting);
      return () => { show(result); control.inform("Completed three forward evaluations."); };
    });
  }
  return <details>
    <summary>Walk-forward evaluation</summary>
    <p>Uses the selected variants and the original run’s seeds. At each quarter, select the best cumulative actor P&amp;L to date and observe that same variant over the next quarter. Ties use input order. Each world runs independently, so these changes cannot be added into a trading return.</p>
    <button className="subtle-button" disabled={!!control.pending} onClick={test}>Test forward windows</button>
    {control.pending === "Testing forward windows…" && <div className="ch-row">
      <span>Completed {progress || "0"}</span>
      {waiting && <span role="status">{waitMessage}</span>}
      <button className="text-button" onClick={control.stop}>Cancel forward evaluation</button>
    </div>}
    {output && <>
      <h3>Actor {output.actor} · {axes[output.axis]}</h3>
      <div className="table-scroll" tabIndex={0}><table><thead><tr>
        <th>Cut (ns)</th><th>Chosen</th><th>Tied leaders</th><th>P&amp;L to cut</th><th>Test end (ns)</th><th>Subsequent change</th>
      </tr></thead><tbody>{output.windows.map(w => <tr key={w.cut}>
        <td>{w.cut}</td><td>{w.label}</td><td>{w.tied}</td><td>{w.train}</td><td>{w.until}</td><td>{w.subsequent}</td>
      </tr>)}</tbody></table></div>
      <button className="text-button" onClick={() => download("forward",output)}>Export forward evaluation</button>
    </>}
  </details>;
}
