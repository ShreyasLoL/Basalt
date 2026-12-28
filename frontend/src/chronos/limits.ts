// The desktop route caps a run independently of the offline worker.
// pageRows is the UI fallback when browsing an initially untraced run.
export const runLimits = {
  events: 100_000,
  traceRows: 1_024,
  pageRows: 256,
} as const;
