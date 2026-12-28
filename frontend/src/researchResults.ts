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

export interface RunReport {
  status?: string;
  metrics?: { name: string; units: string; status: string; value: number | null }[];
  manifest?: { basalt_revision?: string; dataset?: { id?: string; sha256?: string }; result_hashes?: { output_sha256?: string } };
}

function optionalText(value: unknown) {
  return value === undefined || typeof value === "string";
}

function validManifest(value: unknown) {
  if (!record(value)) return false;
  const { dataset, result_hashes } = value;
  return optionalText(value.basalt_revision) &&
    (dataset === undefined || (record(dataset) && optionalText(dataset.id) && optionalText(dataset.sha256))) &&
    (result_hashes === undefined || (record(result_hashes) && optionalText(result_hashes.output_sha256)));
}

function isRunReport(value: unknown, id: string): value is RunReport {
  if (!record(value) || (value.run_id !== undefined && value.run_id !== id)) return false;
  const { status, metrics, manifest } = value;
  if (status === undefined && metrics === undefined && manifest === undefined) return false;
  return optionalText(status) && (manifest === undefined || validManifest(manifest)) &&
    (metrics === undefined || (Array.isArray(metrics) && metrics.every(metric =>
      record(metric) && typeof metric.name === "string" && typeof metric.units === "string" &&
      typeof metric.status === "string" && (metric.value === null || Number.isFinite(metric.value)))));
}

export function runReport(value: unknown, id: string): RunReport {
  if (!isRunReport(value, id)) throw new Error("Invalid or mismatched run report. Check the run ID and retry.");
  return value;
}
