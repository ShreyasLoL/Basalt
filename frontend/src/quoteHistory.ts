import { ApiError, fetchOptional, isGatewayId } from "./api";
import type { HistoryInterval } from "./types";

interface BarResponse {
  instrumentId?: string;
  interval?: string;
  priceUnit?: string;
  provider?: string;
  basis?: string;
  history_truncated?: boolean;
  limited?: boolean;
  as_of_ns?: string | null;
  bars?: Array<{
    open_time_ns: number;
    open_micro: number;
    high_micro: number;
    low_micro: number;
    close_micro: number;
    quote_count?: number;
    finalized?: boolean;
  }>;
}

export type Bar = NonNullable<BarResponse["bars"]>[number];

function normalizeHistory(rows: Bar[] | undefined): Bar[] {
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

export interface HistoryWindow {
  bars: Bar[];
  quotes?: { provider: string; truncated: boolean; limited: boolean; asOf: string | null };
}

function invalid(): never {
  throw new ApiError("History does not match the requested instrument, interval or price data.", 502);
}

const limit = 300;

export function readHistory(reply: BarResponse, id: string, interval: HistoryInterval): HistoryWindow {
  if (!Array.isArray(reply?.bars) || reply.bars.length > limit ||
      (reply.instrumentId !== undefined && reply.instrumentId !== id) ||
      (reply.interval !== undefined && reply.interval !== interval) ||
      (reply.priceUnit !== undefined && reply.priceUnit !== "MICRO_INR")) invalid();
  const bars = normalizeHistory(reply.bars);
  // Gateways predating the quote endpoint return only an array of minute bars.
  if (reply.basis === undefined && interval === "1m") return { bars };
  if (reply.basis !== "QUOTE" || reply.instrumentId !== id || reply.interval !== interval ||
      reply.priceUnit !== "MICRO_INR" || typeof reply.provider !== "string" || !reply.provider.trim() ||
      typeof reply.history_truncated !== "boolean" || typeof reply.limited !== "boolean" ||
      bars.length !== reply.bars.length) invalid();
  const width = interval === "1s" ? 1_000_000_000n : 60_000_000_000n;
  const asOf = reply.as_of_ns;
  if (bars.length === 0) {
    if (asOf !== null || reply.history_truncated || reply.limited) invalid();
  } else {
    if (typeof asOf !== "string" || !/^[1-9]\d{0,18}$/.test(asOf) ||
        BigInt(asOf) > 9_223_372_036_854_775_807n) invalid();
    const current = BigInt(asOf) / width;
    for (const [i, bar] of bars.entries()) {
      const start = BigInt(bar.open_time_ns);
      const last = i === bars.length - 1;
      if (start < 0n || start % width !== 0n || (last && start / width !== current) ||
          bar.low_micro <= 0 || bar.finalized !== !last ||
          !Number.isSafeInteger(bar.quote_count) || (bar.quote_count ?? 0) < 1) invalid();
    }
  }
  return { bars, quotes: { provider: reply.provider, truncated: reply.history_truncated,
    limited: reply.limited, asOf } };
}

export async function fetchHistory(id: string, interval: HistoryInterval, signal: AbortSignal) {
  if (!isGatewayId(id)) invalid();
  const reply = await fetchOptional<BarResponse>(
    "/api/v1/instruments/" + encodeURIComponent(id) + "/bars?interval=" + interval + "&limit=" + limit,
    { signal },
  );
  return readHistory(reply, id, interval);
}
