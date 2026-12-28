import type { Checkpoint } from "./model";

// Chronos transports signed 64-bit, nonnegative clock values as decimal text.
// Check the runtime type first so a number cannot pass via RegExp coercion.
export function isNanoseconds(value: unknown): value is string {
  return typeof value === "string" && /^(0|[1-9]\d{0,18})$/.test(value) &&
    BigInt(value) <= 9_223_372_036_854_775_807n;
}

const fields = new Set<keyof Checkpoint>([
  "schema", "config", "events", "time_ns", "history_sha256", "queue_sha256",
  "local_sha256", "exchange_sha256", "busy", "tail_ns", "sha256",
]);

// Only the native replay can establish that the stored state is reproducible.
// Check the wire shape before we display, persist or request that replay.
export function isCheckpoint(value: unknown): value is Checkpoint {
  if (!value || typeof value !== "object" || Array.isArray(value) ||
      !Object.keys(value).every(key => fields.has(key as keyof Checkpoint))) return false;
  const cp = value as Partial<Checkpoint>;
  return cp.schema === 1 && cp.config?.version === 1 &&
    typeof cp.events === "number" && Number.isSafeInteger(cp.events) && cp.events >= 0 && cp.events <= 100000 &&
    typeof cp.busy === "number" && Number.isSafeInteger(cp.busy) && cp.busy >= 0 && cp.busy <= cp.events &&
    isNanoseconds(cp.time_ns) && isNanoseconds(cp.tail_ns) &&
    [cp.sha256, cp.history_sha256, cp.queue_sha256, cp.local_sha256, cp.exchange_sha256]
      .every(value => typeof value === "string" && /^[0-9a-f]{64}$/.test(value));
}

// Compare every replay field, including the component hashes and service cursor.
// Object member order is immaterial. Command and latency sample order matter.
function canonical(value: unknown) {
  return JSON.stringify(value, (_, item) => {
    if (item === null || typeof item !== "object" || Array.isArray(item)) return item;
    return Object.fromEntries(Object.keys(item).sort().map(key => [key, item[key]]));
  });
}

export function sameCheckpoint(left: Checkpoint, right: Checkpoint) {
  return left.sha256 === right.sha256 && canonical(left) === canonical(right);
}
