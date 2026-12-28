// The desktop route caps a run independently of the offline worker.
// pageRows is the UI fallback when browsing an initially untraced run.
export const runLimits = {
  events: 100_000,
  traceRows: 1_024,
  pageRows: 256,
} as const;

// Defaults mirror chronos::Config. The desktop endpoint limits pending
// events more tightly than the offline calendar.
export const queueLimits = [
  { key: "service_limit", label: "Service slots", initial: 1_024, max: 100_000 },
  { key: "capacity", label: "Pending events", initial: 100_000, max: 100_000 },
  { key: "cascade", label: "Same-time events", initial: 100_000, max: 1_000_000 },
] as const;
