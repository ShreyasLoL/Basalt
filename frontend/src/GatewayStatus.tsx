import type { FeedQualityState } from "./types";

export function sourceLabel(source: string | null): string {
  if (!source) return "SOURCE UNAVAILABLE";
  return source.replaceAll("_", " ");
}

export function StatusDot({ state }: { state: FeedQualityState | "OK" | "ERROR" | "UNKNOWN" }) {
  const color = state === "OK" ? "green" : state === "STALE" || state === "DEGRADED" ? "amber" : state === "ERROR" || state === "DISCONNECTED" ? "red" : "neutral";
  return <span className={"status-dot " + color} aria-hidden="true" />;
}

export function QualityBadge({ quality }: { quality: FeedQualityState }) {
  return <span className={"quality-badge " + quality.toLowerCase()}>{quality}</span>;
}

export function EndpointNotice({ endpoint }: { endpoint: string }) {
  return <div className="inline-notice">Data unavailable from <code>{endpoint}</code>.</div>;
}

export function LoadingState({ label }: { label: string }) {
  return <div className="loading-state" role="status">
    <span>{label}</span><div className="loading-lines" aria-hidden="true"><i /><i /><i /></div>
  </div>;
}
