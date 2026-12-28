import { SandboxResearchLab } from "./SandboxResearchLab";
import { MetricReference } from "./MetricReference";
import { EmptyState, PageHeader } from "./WorkspaceUI";
import { memo, useEffect, useState, type FormEvent } from "react";
import { RunResults } from "./RunResults";
import { useSandboxSelection } from "./SandboxWorldSelection";
import { fetchOptional, isGatewayId } from "./api";
import { useWorkstation } from "./store";
import type { ApiMode } from "./types";
import { sourceLabel, EndpointNotice, LoadingState } from "./GatewayStatus";

export const StrategyLab = memo(function StrategyLab() {
  const strategies = useWorkstation((state) => state.strategies);
  const status = useWorkstation((state) => state.optionalStatus.strategies);
  const mode = useWorkstation(state => state.mode);
  return (
    <>
      <PageHeader title="Strategy Lab" subtitle="Inspect strategy lifecycle state; order intents remain subject to server risk controls." />
      {status === "unavailable" && <section className="panel"><EndpointNotice endpoint="/api/v1/strategies" />
        {mode === "v1" && <button className="subtle-button" onClick={() => void useWorkstation.getState().refresh({ forceV1Probe: true })}>Retry strategy catalog</button>}</section>}
      {mode === "connecting" || (mode === "v1" && !status && !strategies.length) ? <LoadingState label="Loading strategies…" /> : status === "unavailable" ? null : strategies.length === 0 ? (
        <EmptyState title="No strategies reported" detail="Strategy controls appear when the server reports a strategy definition." />
      ) : (
        <div className="panel table-panel"><div className="table-scroll" role="region" aria-label="Strategy lifecycle" tabIndex={0}><table><thead><tr><th>Strategy</th><th>Version</th><th>Lifecycle</th><th>Last signal</th><th>Last error</th><th>Controls</th></tr></thead><tbody>
          {strategies.map((strategy) => <tr key={strategy.id}><th scope="row">{strategy.name}<small>{strategy.id}</small></th><td>{strategy.version}</td><td>{strategy.state}</td><td>{strategy.lastSignal ?? "—"}</td><td>{strategy.error ?? "—"}</td><td><StrategyControls id={strategy.id} state={strategy.state} /></td></tr>)}
        </tbody></table></div></div>
      )}
      <section className="panel info-panel">
        <div className="eyebrow">Strategy model reference</div>
        <p>SMA crossover · RSI mean reversion · Bollinger bands · Intraday VWAP reversion · Momentum breakout · Order-book imbalance</p>
        <small>The catalog above reports which definitions the connected service can run.</small>
      </section>
    </>
  );
});

function StrategyControls({ id, state }: { id: string; state: string }) {
  const mode = useWorkstation(state => state.mode);
  const readOnly = useWorkstation(state => state.health?.strategyCommandsAvailable === false);
  const [message, setMessage] = useState("");
  const [busy, setBusy] = useState(false);
  if (readOnly) return <span className="quiet-label">Read only</span>;
  async function command(action: string) {
    setBusy(true);
    try {
      await fetchOptional("/api/v1/strategies/" + encodeURIComponent(id) + "/commands", {
        method: "POST",
        body: JSON.stringify({ action }),
      });
      setMessage("Command accepted");
      await useWorkstation.getState().refreshOptional(true);
    } catch (error) {
      setMessage(error instanceof Error ? error.message : "Command unavailable");
    } finally {
      setBusy(false);
    }
  }
  const paused = state === "PAUSED";
  const canStart = ["CREATED", "CONFIGURED", "VALIDATED", "STOPPED"].includes(state);
  return <div className="button-row">
    <button className="subtle-button" disabled={busy || mode !== "v1" || !(paused || canStart)}
      onClick={() => void command(paused ? "resume" : "start")}>{paused ? "Resume" : "Start"}</button>
    <button className="subtle-button" disabled={busy || mode !== "v1" || state !== "RUNNING"}
      onClick={() => void command("pause")}>Pause</button>
    <span role="status" className="quiet-label">{message}</span>
  </div>;
}

export interface QueuedRun {
  id: string;
  dataset: string;
  strategy: string;
  datasetId: string;
  datasetHash: string;
  strategyId: string;
  strategyVersion?: string;
}

export const Backtesting = memo(function Backtesting({
  onMessage, runs, onQueued, onInspect,
}: {
  runs: QueuedRun[];
  onQueued: (run: QueuedRun) => void;
  onInspect: (id: string) => void;
  onMessage: (message: string, error?: boolean) => void;
}) {
  const { target: researchWorld } = useSandboxSelection();
  const datasets = useWorkstation((state) => state.datasets);
  const datasetStatus = useWorkstation((state) => state.optionalStatus.datasets);
  const supportsBacktests = useWorkstation(state => state.health?.backtestsAvailable !== false);
  const strategies = useWorkstation((state) => state.strategies);
  const strategyStatus = useWorkstation((state) => state.optionalStatus.strategies);
  const [dataset, setDataset] = useState("");
  const selectedDataset = datasets.find(item => item.id === dataset);
  const mode = useWorkstation(state => state.mode);
  const [strategy, setStrategy] = useState("");
  const [busy, setBusy] = useState(false);
  useEffect(() => {
    if (!strategies.some((item) => item.id === strategy)) setStrategy(strategies[0]?.id ?? "");
  }, [strategies, strategy]);
  useEffect(() => {
    if (dataset && !datasets.some((item) => item.id === dataset)) setDataset("");
  }, [datasets, dataset]);

  async function run(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!supportsBacktests || !selectedDataset || !strategy || mode !== "v1" || busy) return;
    setBusy(true);
    try {
      const result = await fetchOptional<{ run_id: string }>("/api/v1/backtests", {
        method: "POST",
        body: JSON.stringify({
          dataset_id: dataset,
          strategy_id: strategy,
          split: "chronological",
          execution_model: "BAR_APPROXIMATION_MODEL",
        }),
      });
      if (!isGatewayId(result?.run_id)) throw new Error("The server did not return a valid run identifier.");
      const definition = strategies.find(item => item.id === strategy);
      onQueued({ id: result.run_id, dataset: selectedDataset.label, strategy: definition?.name ?? strategy,
        datasetId: selectedDataset.id, datasetHash: selectedDataset.hash, strategyId: strategy, strategyVersion: definition?.version });
      onMessage("Backtest queued: " + result.run_id);
    } catch (error) {
      onMessage(error instanceof Error ? error.message : "Backtest endpoint unavailable.", true);
    } finally {
      setBusy(false);
    }
  }
  return (
    <>
      <PageHeader title="Backtesting" subtitle="Run a Sandbox baseline or use a connected dataset backtest service." />
      <SandboxResearchLab key={researchWorld ? `${researchWorld.instanceId}:${researchWorld.routeId}` : "default"} />
      {!supportsBacktests ? <section className="panel">
        <EmptyState title="Dataset backtests are unavailable on this gateway"
          detail="Use the Sandbox research tools above to test a baseline against simulated market history." />
      </section> : <div className="bento">
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">NEW RUN</div><h2>Backtest configuration</h2></div></div>
          {mode === "connecting" || (mode === "v1" && (!datasetStatus || !strategyStatus)) ? <LoadingState label="Loading backtest inputs…" />
            : mode !== "v1" ? <EmptyState title="Backtesting requires REST v1" detail="Connect the research gateway to load licensed datasets and strategy definitions." />
            : datasetStatus === "unavailable" || strategyStatus === "unavailable" ? <div>
              {datasetStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/datasets" />}
              {strategyStatus === "unavailable" && <EndpointNotice endpoint="/api/v1/strategies" />}
              <button className="subtle-button" onClick={() => void useWorkstation.getState().refresh({ forceV1Probe: true })}>Retry research inputs</button>
            </div> : datasets.length === 0 ? <EmptyState title="No licensed dataset is indexed" detail="Import a permitted local dataset before starting a run." /> : strategies.length === 0 ? <EmptyState title="No strategy is available" detail="A strategy definition from the local strategy API is required before a backtest can be queued." /> : (
            <form className="ticket-form" onSubmit={(event) => void run(event)}>
              <label>Dataset<select value={dataset} onChange={(event) => setDataset(event.target.value)} required><option value="">Select dataset</option>{datasets.map((item) => <option value={item.id} key={item.id}>{item.label} · {item.license}</option>)}</select></label>
              {selectedDataset && <dl className="facts">
                <dt>Source</dt><dd>{sourceLabel(selectedDataset.source)}</dd>
                <dt>Coverage</dt><dd>{selectedDataset.range || "Unavailable"}</dd>
                <dt>Dataset hash</dt><dd>{selectedDataset.hash || "Unavailable"}</dd>
              </dl>}
              <label>Strategy<select value={strategy} onChange={(event) => setStrategy(event.target.value)} required><option value="">Select strategy</option>{strategies.map((item) => <option value={item.id} key={item.id}>{item.name} · {item.version}</option>)}</select></label>
              <div className="model-note"><span className="eyebrow">EXECUTION MODEL</span><strong>Bar-based approximation</strong><small>Next-bar execution · only model supported by this backtest engine</small></div>
              <button className="primary-button" type="submit" disabled={busy || !selectedDataset || !strategy || mode !== "v1"}>{busy ? "Queueing…" : "Run backtest"}</button>
            </form>
          )}
        </section>
        <section className="panel">
          <div className="section-heading"><div><div className="eyebrow">RUN HISTORY</div><h2>Results and manifests</h2></div></div>
          {runs.length ? <ul className="queued-runs">{runs.map(run => <li key={run.id}>
            <strong>{run.id}</strong><span>{run.dataset} · {run.strategy}</span>
            <details className="run-inputs"><summary>Submitted inputs</summary>
              <dl className="facts"><dt>Dataset ID</dt><dd>{run.datasetId}</dd><dt>Dataset hash</dt><dd>{run.datasetHash || "Unavailable"}</dd>
                <dt>Strategy ID</dt><dd>{run.strategyId}</dd><dt>Strategy version</dt><dd>{run.strategyVersion || "Unavailable"}</dd></dl>
            </details>
            <button className="text-button" aria-label={"Inspect run " + run.id} onClick={() => onInspect(run.id)}>Inspect results →</button>
          </li>)}</ul>
            : <EmptyState title="No run queued in this session" detail="Queue a run here or inspect a stored run by ID in Analytics." />}
        </section>
      </div>}
    </>
  );
});

export const Replay = memo(function Replay({ onChronos }: { onChronos: () => void }) {
  const mode = useWorkstation((state) => state.mode);
  const available = useWorkstation(state => state.health?.marketReplayAvailable !== false);
  if (mode === "v1" && !available) return <>
    <PageHeader title="Market Replay" subtitle="This gateway cannot control recorded market sessions." />
    <section className="panel">
      <p>Chronos lets you step through simulated events and replay saved experiments.</p>
      <button className="subtle-button" onClick={onChronos}>Open Chronos</button>
    </section>
  </>;
  return <ReplayTransport mode={mode} />;
});

function ReplayTransport({ mode }: { mode: ApiMode }) {
  const [session, setSession] = useState("");
  const [speed, setSpeed] = useState("1x");
  const [eventSequence, setEventSequence] = useState("");
  const [busyAction, setBusyAction] = useState<string | null>(null);
  const sessionHint = "Enter a stored session ID. The local replay API validates availability when a command is sent.";
  const [message, setMessage] = useState(sessionHint);
  const [commandFailed, setCommandFailed] = useState(false);
  const sessionId = session.trim();
  const sessionReady = mode === "v1" && isGatewayId(sessionId);

  async function command(action: string, extra: Record<string, unknown> = {}) {
    if (mode !== "v1") {
      setMessage("Replay controls require the REST v1 API; the current server mode does not support them.");
      return;
    }
    if (!sessionReady) {
      setMessage("Enter a stored session ID before controlling replay.");
      return;
    }
    if (busyAction) return;
    setCommandFailed(false);
    setBusyAction(action);
    try {
      await fetchOptional("/api/v1/replay/" + encodeURIComponent(sessionId) + "/commands", {
        method: "POST",
        body: JSON.stringify({ action, ...extra }),
      });
      setMessage("Replay command accepted: " + action);
    } catch (error) {
      setCommandFailed(true);
      setMessage(error instanceof Error ? error.message : "Replay endpoint unavailable.");
    } finally {
      setBusyAction(null);
    }
  }
  const seekSequence = /^\d+$/.test(eventSequence) ? Number(eventSequence) : NaN;
  const seekReady = Number.isSafeInteger(seekSequence);
  const sessionStatus = mode !== "v1" ? mode === "legacy" ? "LEGACY MODE" : mode.toUpperCase() : session.trim() ? "SESSION ID ENTERED" : "NO SESSION";
  return (
    <>
      <PageHeader title="Market Replay" subtitle="Play recorded events on a virtual clock without modifying the source session." />
      <section className="panel replay-panel">
        <div className="section-heading"><div><div className="eyebrow">REPLAY TRANSPORT</div><h2>Deterministic session</h2></div><span className="quality-badge">{sessionStatus}</span></div>
        {mode !== "v1" && <div className="inline-notice">Replay commands are unavailable until the REST v1 service is connected.</div>}
        <label>Session ID<input value={session} disabled={busyAction !== null} onChange={(event) => {
          setSession(event.target.value);
          setEventSequence("");
          setMessage(sessionHint);
          setCommandFailed(false);
        }} placeholder="Stored .blog or imported session ID" autoComplete="off" /></label>
        <div className="replay-groups"><fieldset><legend>Playback</legend><div className="transport-controls">
          <button className="subtle-button" type="button" onClick={() => void command("play")} disabled={!sessionReady || busyAction !== null}>{busyAction === "play" ? "Starting…" : "Play"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("pause")} disabled={!sessionReady || busyAction !== null}>{busyAction === "pause" ? "Pausing…" : "Pause"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("step")} disabled={!sessionReady || busyAction !== null}>{busyAction === "step" ? "Stepping…" : "Step +1 event"}</button>
        </div></fieldset><fieldset><legend>Playback rate</legend><div className="transport-controls">
          <label>Speed<select disabled={!sessionReady || busyAction !== null} value={speed} onChange={(event) => setSpeed(event.target.value)}><option>1x</option><option>5x</option><option>10x</option><option>MAX</option></select></label>
          <button className="subtle-button" type="button" onClick={() => void command("speed", { speed })} disabled={!sessionReady || busyAction !== null}>{busyAction === "speed" ? "Applying…" : "Apply speed"}</button>
        </div>
        </fieldset><fieldset><legend>Event navigation</legend><div className="seek-controls">
          <label>Target event sequence<input disabled={!sessionReady || busyAction !== null} type="number" min="0" step="1" inputMode="numeric" value={eventSequence} onChange={(event) => setEventSequence(event.target.value)} placeholder="Enter an event sequence" /></label>
          <button className="subtle-button" type="button" onClick={() => void command("seek", { position: seekSequence })} disabled={!sessionReady || !seekReady || busyAction !== null}>{busyAction === "seek" ? "Seeking…" : "Seek to event"}</button>
        </div>
        </fieldset></div>
        <p className={commandFailed ? "inline-notice" : "body-copy"} role={commandFailed ? "alert" : "status"}>{message}</p>
      </section>
    </>
  );
}

export const Analytics = memo(function Analytics({ queuedRun }: { queuedRun: string }) {
  const mode = useWorkstation(state => state.mode);
  const supportsBacktests = useWorkstation(state => state.health?.backtestsAvailable !== false);
  return (
    <>
      <PageHeader title="Analytics" subtitle="Performance metrics are calculated from completed paper or backtest ledgers." />
      {supportsBacktests ? <RunResults initialId={queuedRun} connected={mode === "v1"} />
        : <EmptyState title="Dataset run lookup is unavailable" detail="Open Backtesting to inspect saved Sandbox research runs." />}
      <MetricReference />
    </>
  );
});
