import { useState } from "react";
import { WindowEditor, halt } from "./WindowEditor";
import { fork } from "./fork";
import type { Controller, Session } from "./useSession";

export function Branch({ control, session, compare }: { control: Controller; session: Session; compare: () => void }) {
  const [effect, set] = useState(halt);
  const cp = session.result.checkpoint;
  function split() {
    void control.work("Verifying common history and running both futures…", async signal => {
      const { draft, baseline, branch } = await fork(session,control.draft.until,effect,signal);
      return () => {
        control.pin(baseline);
        control.openCheckpoint(draft,branch);
        compare();
        control.inform("Verified shared history through revision " + cp.events + ". Original future pinned.");
      };
    });
  }
  return <details className="nx-player">
    <summary>Branch from revision {cp.events} · Compare two futures</summary>
    <fieldset disabled={!!control.pending} className="ch-stack">
      <p>Rewind or extend the horizon first. This uses checkpoint settings, replaces the pin with an unchanged continuation and opens the intervention as your current run. Save any draft edits first.</p>
      <WindowEditor locked value={effect} set={set} />
      <button className="primary-button" onClick={split}>Run both futures</button>
    </fieldset>
  </details>;
}
