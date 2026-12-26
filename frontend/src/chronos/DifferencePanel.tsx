import { useState } from "react";
import type { CompareProps } from "./Compare";
import type { Controller } from "./useSession";
import { locateDifference, type Difference } from "./divergence";

export function DifferencePanel({ control, baseline, current }: CompareProps & { control:Controller }) {
  const [output, show] = useState<Difference>();
  const [range, update] = useState("");
  function search() {
    void control.work("Searching event histories…", async signal => {
      const diff = await locateDifference(baseline,current,signal,(lo,hi) => update(lo+"–"+hi));
      return () => { show(diff); control.inform("Compared committed event histories."); };
    });
  }
  return <div className="ch-stack">
    <div className="ch-row">
      <button className="subtle-button" disabled={!!control.pending} onClick={search}>Find first different event</button>
      {control.pending === "Searching event histories…" && <span>{range}</span>}
    </div>
    {output && <>
      <p>{output.common} shared committed events. {output.left || output.right ?
        "First difference at revision " + output.revision + "." : "Both event histories match. Configuration and future queues may differ."}</p>
      {(output.left || output.right) && <div className="ch-grid">
        {[output.left,output.right].map((row,i) => <div key={i}><h3>{i ? "Current" : "Baseline"}</h3>
          {row ? <pre tabIndex={0}>{JSON.stringify(row,null,2)}</pre> : <p>Run ended.</p>}
        </div>)}
      </div>}
    </>}
  </div>;
}
