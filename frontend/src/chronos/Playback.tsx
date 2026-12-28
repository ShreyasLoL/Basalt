import { runLimits } from "./limits";
import { useEffect, useState } from "react";
import { controls } from "./plan";
import { advanceFrame, breakpoints, seek, waitFrame } from "./timeline";
import type { Controller, Session } from "./useSession";

export function Playback({ control, session }: { control: Controller; session: Session }) {
  const [speed, pace] = useState(100);
  const [pause, choose] = useState("");
  const [target, move] = useState<number>();
  const { checkpoint: cp } = session.result;
  useEffect(() => move(undefined), [cp.sha256]);
  const tip = Math.max(cp.events, session.tip ?? 0);
  const playing = control.pending === "Playing timeline…";
  function jump(n: number) {
    void control.work("Reconstructing revision…", async signal => {
      const next = await seek(session, n, signal);
      return () => { control.display(next); move(undefined); control.inform("Replayed to revision " + n + "."); };
    });
  }
  function play() {
    move(undefined);
    void control.work("Playing timeline…", async signal => {
      const until = controls(control.draft).until_ns;
      let cursor = session;
      for (;;) {
        const next = await advanceFrame(cursor, until, speed, pause, signal);
        signal.throwIfAborted();
        control.display(next);
        const { paused, status, checkpoint } = next.result;
        if (paused || status === "horizon" || checkpoint.events >= runLimits.events || checkpoint.events <= cursor.result.checkpoint.events)
          return () => control.inform((paused ? "Breakpoint" : "Playback ended") + " at revision " + checkpoint.events + ".");
        cursor = next;
        await waitFrame(signal);
      }
    });
  }
  return <div className="ch-stack nx-player">
    <div className="ch-row">
      <h3>Timeline · {cp.events.toLocaleString()} / {tip.toLocaleString()}</h3>
      {playing && <button className="subtle-button" onClick={control.stop}>Pause</button>}
    </div>
    <fieldset className="ch-stack" disabled={!!control.pending}>
      <div className="ch-row">
        <button className="subtle-button" disabled={!cp.events} onClick={() => jump(0)}>Rewind</button>
        <button className="subtle-button" disabled={!cp.events} onClick={() => jump(cp.events-1)}>Back one</button>
        <label>Recorded revision<input type="range" min={0} max={tip} value={target ?? cp.events}
          onChange={e => move(e.target.valueAsNumber)} /></label>
        <button className="subtle-button" disabled={target === undefined || target > tip}
          onClick={() => target !== undefined && jump(target)}>Seek {target ?? cp.events}</button>
      </div>
      <div className="ch-row">
        <label>Events per frame<select value={speed} onChange={e => pace(Number(e.target.value))}>
          {[1,10,100,500,runLimits.traceRows].map(n => <option key={n}>{n}</option>)}</select></label>
        <label>Pause on<select value={pause} onChange={e => choose(e.target.value)}>
          {Object.entries(breakpoints).map(([id,text]) => <option key={id} value={id}>{text}</option>)}</select></label>
        <button className="primary-button" disabled={cp.events >= runLimits.events} onClick={play}>Play</button>
      </div>
      <p>Playback advances the checkpoint through the selected horizon. Rewind a completed run to play it again.</p>
    </fieldset>
  </div>;
}
