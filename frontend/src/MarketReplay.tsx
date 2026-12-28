import { memo, useState } from "react";
import { fetchOptional, isGatewayId } from "./api";
import { useWorkstation } from "./store";
import type { ApiMode } from "./types";
import { PageHeader } from "./WorkspaceUI";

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
  const invalidSession = sessionId.length > 0 && !isGatewayId(sessionId);
  const invalidPosition = eventSequence.length > 0 && !seekReady;
  const sessionStatus = mode !== "v1" ? mode === "legacy" ? "LEGACY MODE" : mode.toUpperCase()
    : invalidSession ? "INVALID SESSION ID" : sessionReady ? "SESSION ID ENTERED" : "NO SESSION";
  return (
    <>
      <PageHeader title="Market Replay" subtitle="Play recorded events on a virtual clock without modifying the source session." />
      <section className="panel replay-panel">
        <div className="section-heading"><div><div className="eyebrow">REPLAY TRANSPORT</div><h2>Deterministic session</h2></div><span className="quality-badge">{sessionStatus}</span></div>
        {mode !== "v1" && <div className="inline-notice">Replay commands are unavailable until the REST v1 service is connected.</div>}
        <label>Session ID<input value={session} disabled={busyAction !== null} aria-invalid={invalidSession}
          aria-describedby={invalidSession ? "session-error" : undefined} onChange={(event) => {
          setSession(event.target.value);
          setEventSequence("");
          setMessage(sessionHint);
          setCommandFailed(false);
        }} placeholder="Stored .blog or imported session ID" autoComplete="off" /></label>
        {invalidSession && <p className="inline-notice" id="session-error">Enter a valid stored session ID. A single or double dot cannot identify a session.</p>}
        <div className="replay-groups"><fieldset><legend>Playback</legend><div className="transport-controls">
          <button className="subtle-button" type="button" onClick={() => void command("play")} disabled={!sessionReady || busyAction !== null}>{busyAction === "play" ? "Starting…" : "Play"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("pause")} disabled={!sessionReady || busyAction !== null}>{busyAction === "pause" ? "Pausing…" : "Pause"}</button>
          <button className="subtle-button" type="button" onClick={() => void command("step")} disabled={!sessionReady || busyAction !== null}>{busyAction === "step" ? "Stepping…" : "Step +1 event"}</button>
        </div></fieldset><fieldset><legend>Playback rate</legend><div className="transport-controls">
          <label>Speed<select disabled={!sessionReady || busyAction !== null} value={speed} onChange={(event) => setSpeed(event.target.value)}><option>1x</option><option>5x</option><option>10x</option><option>MAX</option></select></label>
          <button className="subtle-button" type="button" onClick={() => void command("speed", { speed })} disabled={!sessionReady || busyAction !== null}>{busyAction === "speed" ? "Applying…" : "Apply speed"}</button>
        </div>
        </fieldset><fieldset><legend>Event navigation</legend><div className="seek-controls">
          <label>Target event sequence<input disabled={!sessionReady || busyAction !== null} type="number" min="0" step="1" inputMode="numeric"
            aria-invalid={invalidPosition} aria-describedby={invalidPosition ? "sequence-error" : undefined}
            value={eventSequence} onChange={(event) => setEventSequence(event.target.value)} placeholder="Enter an event sequence" /></label>
          <button className="subtle-button" type="button" onClick={() => void command("seek", { position: seekSequence })} disabled={!sessionReady || !seekReady || busyAction !== null}>{busyAction === "seek" ? "Seeking…" : "Seek to event"}</button>
        </div>
        {invalidPosition && <p className="inline-notice" id="sequence-error">Use digits only, from 0 to {Number.MAX_SAFE_INTEGER}.</p>}
        </fieldset></div>
        <p className={commandFailed ? "inline-notice" : "body-copy"} role={commandFailed ? "alert" : "status"}>{message}</p>
      </section>
    </>
  );
}
