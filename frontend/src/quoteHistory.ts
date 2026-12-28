export interface BarResponse {
  bars?: Array<{
    open_time_ns: number;
    open_micro: number;
    high_micro: number;
    low_micro: number;
    close_micro: number;
  }>;
}

export type Bar = NonNullable<BarResponse["bars"]>[number];

export function normalizeHistory(rows: Bar[] | undefined): Bar[] {
  if (!Array.isArray(rows)) return [];
  // The chart accepts one candle per second. Keep the newest sample in each
  // second, even if the gateway sent it first. Exact ties use the last update.
  const bySecond = new Map<number, Bar>();
  for (const bar of rows) {
    if (!bar || !Number.isInteger(bar.open_time_ns)) continue;
    const second = Math.floor(bar.open_time_ns / 1_000_000_000);
    const { open_micro: open, high_micro: high, low_micro: low, close_micro: close } = bar;
    if (!Number.isSafeInteger(second) || ![open, high, low, close].every(Number.isSafeInteger) ||
        low > Math.min(open, close) || high < Math.max(open, close)) continue;
    const existing = bySecond.get(second);
    if (!existing || existing.open_time_ns <= bar.open_time_ns) bySecond.set(second, bar);
  }
  return Array.from(bySecond.values()).sort((left, right) => left.open_time_ns - right.open_time_ns);
}
