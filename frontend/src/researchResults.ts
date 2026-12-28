function record(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

export interface Measurement {
  profile_name: string;
  implementation: string;
  orders_processed: number;
  throughput_ops_per_sec: number;
  total_time_ms: number;
  p50_latency_ns: number;
  p95_latency_ns: number;
  p99_latency_ns: number;
  events_accepted?: number;
  events_dropped?: number;
  queue_high_water?: number;
}

function count(value: unknown): value is number {
  return typeof value === "number" && Number.isSafeInteger(value) && value >= 0;
}

function isMeasurement(row: unknown): row is Measurement {
  if (!record(row) || typeof row.profile_name !== "string" || !row.profile_name.trim() ||
      typeof row.implementation !== "string" || !row.implementation.trim() ||
      !count(row.orders_processed)) return false;
  const timings = [row.throughput_ops_per_sec, row.total_time_ms, row.p50_latency_ns,
    row.p95_latency_ns, row.p99_latency_ns];
  if (!timings.every(value => typeof value === "number" && Number.isFinite(value) && value >= 0)) return false;

  const { events_accepted, events_dropped, queue_high_water } = row;
  // Older HTTP servers omitted delivery statistics. Preserve that distinction.
  if (events_accepted === undefined && events_dropped === undefined && queue_high_water === undefined) return true;
  if (!count(events_accepted) || !count(events_dropped) || !count(queue_high_water)) return false;
  return row.implementation !== "BoundedMarketEventBus" ||
    (events_accepted + events_dropped === row.orders_processed && queue_high_water <= events_accepted);
}

export function benchmarkResults(payload: unknown): Measurement[] {
  if (!record(payload) || !Array.isArray(payload.results) || !payload.results.every(isMeasurement)) {
    throw new Error("Invalid benchmark measurements returned by the gateway.");
  }
  return payload.results;
}
