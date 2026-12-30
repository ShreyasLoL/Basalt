import { runLimits } from "./limits";
import { useState } from "react";
import { PageHeader } from "../WorkspaceUI";
import { NumberField, TimeField } from "./Fields";
import { CommandEditor } from "./CommandEditor";
import { LatencyEditor } from "./LatencyEditor";
import { WorldEditor } from "./WorldEditor";
import { Execution } from "./Execution";
import { Markets } from "./Markets";
import { LedgerPanel } from "./LedgerPanel";
import { Charts } from "./Charts";
import { Operations } from "./Operations";
import { Tournament } from "./Tournament";
import { Participants } from "./Participants";
import { Compare } from "./Compare";
import { DifferencePanel } from "./DifferencePanel";
import { StudyPanel } from "./StudyPanel";
import { Timing } from "./Timing";
import { RunFiles } from "./RunFiles";
import { Library } from "./Library";
import { Playback } from "./Playback";
import { seek } from "./timeline";
import { Branch } from "./Branch";
import { Shocks } from "./Shocks";
import { StrategyEditor } from "./StrategyEditor";
import { Events } from "./Events";
import type { Matches } from "./model";
import { lookupEvents } from "./lookup";
import { preset, presets, type Preset } from "./plan";
import { useSession, type Controller, type Session } from "./useSession";
import "./chronos.css";

function Controls({ control }: { control: Controller }) {
  const { draft, change, session, run, pending, stop } = control;
  const checkpoint = session?.result.checkpoint;
  const next = session?.result.inspection.next_ns;
  const exhausted = checkpoint && checkpoint.events >= runLimits.events;
  return <div className="panel ch-controls">
    <fieldset disabled={!!pending} className="ch-row">
      <TimeField label="Horizon (ns)" value={draft.until} onChange={until => change({ until })} />
      <NumberField label="Event budget" min={1} max={runLimits.events} value={draft.budget} onChange={budget => change({ budget })} />
      <NumberField label="Trace rows" max={runLimits.traceRows} value={draft.rows} onChange={rows => change({ rows })} />
      <button className="primary-button" onClick={() => void run()}>Run from start</button>
      <button className="subtle-button" disabled={exhausted} onClick={() => void run(!!session, true)}>Step once</button>
      <button className="subtle-button" disabled={!session || exhausted} onClick={() => void run(true)}>Resume</button>
    </fieldset>
    {pending && <div className="ch-row"><progress aria-label="Chronos running" /><button className="text-button" onClick={stop}>Stop</button></div>}
    {control.error && <p role="alert">{control.error}</p>}
    <div role="status">{pending || control.notice}</div>
    {control.edited && <div className="ch-row">
      <span className="warning">Unapplied experiment edits. Step and Resume keep the previous settings.</span>
      <button className="subtle-button" disabled={!!pending} onClick={control.restoreSettings}>Restore checkpoint settings</button>
    </div>}
    {checkpoint && <div className="ch-row ch-hint">
      <span>{exhausted ? "Desktop event limit reached. Start a new simulation." :
        "Step advances to the next event. Resume uses the checkpoint. Run from start applies edited settings."}</span>
      {!exhausted && next && <button className="text-button" disabled={!!pending}
        onClick={() => change({ until: next })}>Set horizon to next event · {next} ns</button>}
    </div>}
    <div className="ch-storage">
      <RunFiles control={control} />
      <Library control={control} />
    </div>
  </div>;
}

function Output({ session, control }: { session: Session; control: Controller }) {
  const [view, show] = useState("Execution");
  const { baseline, pin } = control;
  const { result } = session;
  const { checkpoint: cp, summary: s } = result;
  // A quiet interval can change the requested horizon without changing
  // this checkpoint. Alternate variants may have events in that interval.
  const studyKey = cp.sha256 + "/" + session.until;
  const [found, setFound] = useState<{ digest:string; page:Matches }>();
  function traceOrder(id:string) {
    void control.work("Tracing order history…", async signal => {
      const page = await lookupEvents(session,{ by:"order", id, after:0 },signal);
      return () => {
        setFound({ digest:cp.sha256, page });
        show("Events");
        control.inform("Found " + page.count + " events for order #" + id + ".");
      };
    });
  }
  return <section className="panel ch-stack" aria-label="Simulation results">
    <div className="ch-row"><h2>Run results</h2>
      <button className="text-button" disabled={!!control.pending} onClick={() => pin(session)}>{baseline ? "Replace baseline" : "Pin baseline"}</button>
      <span className={result.status === "horizon" ? "positive" : "warning"}>{result.paused ? "Breakpoint reached" : result.status === "horizon" ? "Horizon reached" : "Event budget reached"}</span>
    </div>
    <div className="ch-totals">{[["Virtual time", cp.time_ns + " ns"], ["Events", cp.events], ["Trades", s.trades], ["Pending", s.pending]].map(([k, v]) =>
      <div key={k}><span>{k}</span><strong>{v !== undefined && v !== null ? v.toLocaleString() : "—"}</strong></div>)}</div>
    <Playback control={control} session={session} />
    <Branch control={control} session={session} compare={() => show("Compare")} />
    <div className="ch-switch" role="group" aria-label="Inspect run">
      {["Execution", "Events", "Markets", "Charts", "Companies", "Participants", "Ledger", "Timing", "Compare", "Sweep"].map(v => <button key={v} aria-pressed={v === view} onClick={() => { setFound(undefined); show(v); }}>{v}</button>)}
    </div>
    {view === "Markets" && <Markets result={result} traceOrder={traceOrder} pending={!!control.pending} />}
    {view === "Charts" && <Charts result={result} />}
    {view === "Companies" && <Operations result={result} />}
    {view === "Ledger" && <LedgerPanel result={result} />}
    <div hidden={view !== "Sweep"}><Tournament key={studyKey} control={control} session={session} /></div>
    {view === "Participants" && <Participants session={session} control={control} />}
    <div hidden={view !== "Compare"}>
    {baseline ? <div className="ch-stack">
      <Compare baseline={baseline} current={session} />
      <DifferencePanel key={"diff"+baseline.result.checkpoint.sha256+cp.sha256} control={control} baseline={baseline} current={session} />
      {baseline.until === session.until && baseline.result.status === "horizon" && result.status === "horizon" &&
        <StudyPanel key={baseline.result.checkpoint.sha256 + studyKey} baseline={baseline} current={session} control={control} />}
      <button className="subtle-button" disabled={!!control.pending} onClick={() => pin(undefined)}>Clear baseline</button>
    </div> : <p>Pin this run as the baseline, change one setting and run from start to compare results.</p>}
    </div>
    {view === "Timing" && <Timing result={result} />}
    {view === "Execution" && <Execution result={result} pending={!!control.pending} traceOrder={traceOrder} jump={revision => {
      void control.work("Replaying to settlement…", async signal => {
        const cut = await seek(session,revision,signal);
        const event = cut.result.trace.at(-1);
        if (!event?.trades || event.phase !== "settle") throw new Error("The target revision did not reproduce a fill.");
        return () => {
          control.display({ ...cut, offset:revision-1, result:{ ...cut.result, trace:[event] } });
          show("Events");
          control.inform("Showing the settlement at revision " + revision + ".");
        };
      });
    }} />}
    {view === "Events" && <Events key={cp.sha256} control={control} session={session}
      initialPage={found?.digest === cp.sha256 ? found.page : undefined} />}
    <details><summary>Checkpoint · {cp.sha256.slice(0,12)}</summary><pre tabIndex={0}>{JSON.stringify(cp,null,2)}</pre></details>
  </section>;
}

export default function ChronosLab() {
  const control = useSession();
  const { draft, change, session, pending } = control;
  const [section, select] = useState("World");
  return <div className="chronos">
    <PageHeader title="Chronos" subtitle="Load a preset or edit the experiment, then run it on a separate clock. Your Sandbox stays unchanged." />
    <Controls control={control} />
    <div className="ch-layout">
      <section className="panel">
        <fieldset className="ch-stack" disabled={!!pending}>
          <div className="ch-row"><h2>Experiment</h2>
            <select aria-label="Load preset" value="" onChange={e => change(preset(e.target.value as Preset))}>
              <option value="" disabled>Load preset…</option>
              {Object.entries(presets).map(([k,v]) => <option key={k} value={k}>{v}</option>)}
            </select>
          </div>
          <div className="ch-switch" role="group" aria-label="Edit experiment">
            {["World","Latency","Orders","Shocks","Strategies"].map(v => <button key={v} aria-pressed={section === v} onClick={() => select(v)}>{v}</button>)}
          </div>
          {section === "World" && <WorldEditor draft={draft} change={change} />}
          {section === "Latency" && <LatencyEditor draft={draft} change={change} />}
          {section === "Orders" && <CommandEditor draft={draft} change={change} />}
          {section === "Shocks" && <Shocks draft={draft} change={change} />}
          {section === "Strategies" && <StrategyEditor draft={draft} change={change} />}
        </fieldset>
      </section>
      {session ? <Output session={session} control={control} /> : <section className="panel ch-stack">
        <div className="ch-row"><h2>Scheduled activity</h2><span>{draft.world.population ?? 96} traders · 12 instruments</span></div>
        {draft.commands.map((c,i) => <div key={i} className="ch-preview">
          <strong>{c.send_ns} ns</strong><span>Actor {c.actor || "—"}</span>
          <span className={c.action === "buy" ? "positive" : "warning"}>{c.action.toUpperCase()} #{c.order || "—"}</span>
          <span>{c.action !== "cancel" && (c.quantity + " @ " + c.price)}</span>
        </div>)}
        <p>{draft.world.autonomous !== false ? "Strategies will generate instructions at their own scheduled intervals." :
          draft.commands.length ? "Times above are send times. Run the simulation to see arrival priority, service delays and fills." :
          "Add an instruction under Orders or enable autonomous strategies to start trading."}</p>
        <details><summary>Try a latency experiment</summary>
          <p>Load Liquidity race, run from start and pin the baseline. In Latency, add an override for actor 25 and set Order transit to 9 ns. Run again to see who buys the last unit.</p>
        </details>
        <details><summary>Branch a race before the fill</summary>
          <p>Load Liquidity race, set the event budget to 10 and run from start. Open Branch from revision 10 and run both futures. Find the first different event under Compare.</p>
        </details>
        <details><summary>Measure a supply interruption</summary>
          <p>Run Autonomous economy and pin the baseline. Run Supply outage from the same horizon. Inspect Companies for the directly affected periods and Compare for changes at other firms.</p>
        </details>
      </section>}
    </div>
  </div>;
}
