import { ActivityList } from "./ActivityList";
import { EmptyState, Metric, MetricBand, PageHeader } from "./WorkspaceUI";
import { formatEventTime, formatNumber } from "./format";
import { memo, useEffect, useState } from "react";
import { fetchOptional } from "./api";
import { STREAM_EVENT_CAPACITY, useWorkstation } from "./store";
import { isFeedQuality, type FeedQualityState } from "./types";
import { sourceLabel, StatusDot, QualityBadge, EndpointNotice, LoadingState } from "./GatewayStatus";

interface Provider {
  id: string;
  name: string;
  state: string;
  source: string;
  quality: FeedQualityState;
  subscriptions?: number;
}

function providerInventory(rows: unknown): Provider[] {
  if (!Array.isArray(rows)) throw new Error("Provider inventory unavailable");
  const ids = new Set<string>();
  return rows.map(row => {
    const { id, name, state, source, quality, subscriptions } = row ?? {};
    if (typeof id !== "string" || !id.trim() || ids.has(id) || typeof name !== "string" ||
        typeof state !== "string" || typeof source !== "string" || !isFeedQuality(quality) ||
        (subscriptions != null && (!Number.isSafeInteger(subscriptions) || subscriptions < 0))) {
      throw new Error("Invalid provider inventory");
    }
    ids.add(id);
    // Keep only display fields in component state, even if a gateway returns extra data.
    return { id, name, state, source, quality, subscriptions: subscriptions ?? undefined };
  });
}

export const DataSources = memo(function DataSources() {
  const rows = useWorkstation(state => state.marketWatch);
  const mode = useWorkstation((state) => state.mode);
  const [sources, setSources] = useState<Provider[]>([]);
  const [status, setStatus] = useState<"loading" | "ready" | "unavailable">("loading");
  const [attempt, setAttempt] = useState(0);
  useEffect(() => {
    if (mode !== "v1") {
      setSources([]);
      setStatus(mode === "connecting" ? "loading" : "unavailable");
      return;
    }
    setStatus("loading");
    const controller = new AbortController();
    void fetchOptional<{ providers: unknown }>("/api/v1/data-sources", { signal: controller.signal }).then((response) => {
      if (!controller.signal.aborted) {
        setSources(providerInventory(response?.providers));
        setStatus("ready");
      }
    }).catch(() => {
      if (!controller.signal.aborted) setStatus("unavailable");
    });
    return () => controller.abort();
  }, [mode, attempt]);
  return (
    <>
      <PageHeader title="Data Sources" subtitle="Provider connectivity is separate from internal simulated liquidity." />
      {mode === "connecting" || (mode === "v1" && status === "loading") ? <LoadingState label="Loading provider inventory…" />
        : status === "unavailable" ? <section className="panel"><EndpointNotice endpoint="/api/v1/data-sources" />
          {mode === "v1" && <button className="subtle-button" onClick={() => setAttempt(value => value + 1)}>Retry providers</button>}</section>
        : sources.length === 0 ? <EmptyState title="No provider adapters connected" detail="Synthetic and recorded data remain available offline; provider credentials are never displayed." /> : (
        <section className="panel table-panel"><div className="table-scroll" role="region" aria-label="Provider inventory" tabIndex={0}><table><thead><tr><th>Provider</th><th>State</th><th>Source type</th><th>Quality</th><th>Subscriptions</th></tr></thead><tbody>{sources.map((source) => <tr key={source.id}><td>{source.name}</td><td>{source.state}</td><td>{source.source}</td><td><QualityBadge quality={source.quality} /></td><td>{formatNumber(source.subscriptions)}</td></tr>)}</tbody></table></div></section>
      )}
      <section className="panel table-panel">
        <div className="section-heading"><h2>Quote provenance</h2><span className="quiet-label">{mode === "disconnected" ? "Last recorded snapshot" : "Market snapshot"}</span></div>
        {rows.length ? <div className="table-scroll" role="region" aria-label="Quote provenance" tabIndex={0}>
          <table><thead><tr><th>Instrument</th><th>Exchange</th><th>Source</th><th>Feed</th><th>Event time (ms)</th><th>Receive time (ms)</th></tr></thead>
            <tbody>{rows.map(row => <tr key={row.instrumentId}><th scope="row">{row.symbol}<small>{row.instrumentId}</small></th>
              <td>{row.exchange}</td><td>{sourceLabel(row.source)}</td><td><QualityBadge quality={row.quality} /></td>
              <td>{formatEventTime(row.eventTimeNs)}</td><td>{formatEventTime(row.receiveTimeNs)}</td></tr>)}</tbody></table>
        </div> : <p className="table-empty">Awaiting instrument quotes.</p>}
      </section>
    </>
  );
});

export const SystemMonitor = memo(function SystemMonitor() {
  const mode = useWorkstation((state) => state.mode);
  const metrics = useWorkstation((state) => state.systemMetrics);
  const activity = useWorkstation((state) => state.activity);
  const streamEventCount = useWorkstation((state) => state.streamEvents.length);
  const streamConnected = useWorkstation((state) => state.streamConnected);
  const lastEventSeq = useWorkstation((state) => state.lastEventSeq);
  const replayGapDetected = useWorkstation((state) => state.replayGapDetected);
  const status = useWorkstation((state) => state.optionalStatus.systemMetrics);
  const restOnly = useWorkstation(state => state.health?.websocketAvailable === false);
  const streamDotState = streamConnected ? "OK" : restOnly ? "DEGRADED" : "ERROR";
  const streamLabel = streamConnected
    ? "Stream connected"
    : mode === "legacy"
      ? "Stream unavailable in legacy mode"
      : restOnly ? "REST polling · gateway has no stream" : "Stream disconnected";
  return (
    <>
      <PageHeader title="System Monitor" subtitle="Pipeline timings and queue health come from measured local telemetry." />
      <section className="panel stream-status">
        <div><StatusDot state={streamDotState} /><strong role="status">{streamLabel}</strong></div>
        <span className="mono">Last event sequence: {lastEventSeq || "—"}</span>
        {replayGapDetected && <span className="warning-copy">Sequence recovery requested; REST snapshot reconciliation is in progress.</span>}
        <span className="quiet-label">Bounded event buffer · {streamEventCount}/{STREAM_EVENT_CAPACITY}</span>
      </section>
      {status === "unavailable" && <EndpointNotice endpoint="/api/v1/system/metrics" />}
      {metrics ? (
        <>
          <MetricBand label="Runtime counters"><Metric label="Event rate" value={metrics.eventRate === null ? "—" : formatNumber(metrics.eventRate) + " / s"} /><Metric label="Queue depth" value={formatNumber(metrics.queueDepth)} /><Metric label="Replacements" value={formatNumber(metrics.replacements)} /><Metric label="Dropped events" value={formatNumber(metrics.dropped)} tone={metrics.dropped ? "warning" : "neutral"} /></MetricBand>
          <section className="panel">
            <div className="section-heading"><h2>Event ordering</h2></div>
            <dl className="facts">
              <dt>Duplicates</dt><dd>{formatNumber(metrics.duplicates)}</dd>
              <dt>Out of order</dt><dd>{formatNumber(metrics.outOfOrder)}</dd>
            </dl>
          </section>
          <section className="panel table-panel"><div className="section-heading"><div><div className="eyebrow">T0–T10 PIPELINE</div><h2>Stage latency</h2></div><span className="quiet-label">Nanoseconds · monotonic clock</span></div>{metrics.stages.length ? <div className="table-scroll" role="region" aria-label="Pipeline latency" tabIndex={0}><table><thead><tr><th>Stage</th><th>p50 ns</th><th>p95 ns</th><th>p99 ns</th></tr></thead><tbody>{metrics.stages.map((stage) => <tr key={stage.name}><td>{stage.name}</td><td className="mono">{formatNumber(stage.p50Ns)}</td><td className="mono">{formatNumber(stage.p95Ns)}</td><td className="mono">{formatNumber(stage.p99Ns)}</td></tr>)}</tbody></table></div> : <p className="table-empty">No stage timings reported.</p>}</section>
        </>
      ) : <EmptyState title="No runtime telemetry" detail="Latency, queue, duplicate and ordering metrics remain unavailable until the system metrics endpoint responds." />}
      <section className="panel"><div className="section-heading"><div><div className="eyebrow">AUDIT TRAIL</div><h2>Recent system events</h2></div></div><ActivityList records={activity} /></section>
    </>
  );
});

export const Settings = memo(function Settings() {
  const mode = useWorkstation((state) => state.mode);
  const health = useWorkstation((state) => state.health);
  return (
    <>
      <PageHeader title="Settings" subtitle="Runtime posture and credential handling for this local workstation." />
      <section className="panel settings-grid" aria-label="Runtime configuration">
        <div><div className="eyebrow">API MODE</div><strong>{mode.toUpperCase()}</strong><small>Schema-versioned REST with legacy CLOB compatibility fallback.</small></div>
        <div><div className="eyebrow">Workstation origin</div><strong>{window.location.origin}</strong><small>API requests use this origin. The default gateway bind is 127.0.0.1:8080.</small></div>
        <div><div className="eyebrow">SIMULATION</div><strong>Paper only</strong><small>No brokerage order placement is implemented.</small></div>
        <div><div className="eyebrow">HEALTH</div><strong>{health?.state ?? "UNKNOWN"}</strong><small>{health?.message ?? "No health response"}</small></div>
      </section>
      <section className="panel info-panel"><div className="eyebrow">CREDENTIALS</div><p>Provider tokens are loaded by the local service from environment or protected configuration and are never rendered in this page.</p></section>
    </>
  );
});
