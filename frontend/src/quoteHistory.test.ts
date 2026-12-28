import { expect, it } from "vitest";
import { readHistory } from "./quoteHistory";

const bar = { open_time_ns: 1_800_000_000_000_000_000, open_micro: 1008500, high_micro: 1008500,
  low_micro: 1003500, close_micro: 1008500, quote_count: 12, finalized: false };
const reply = { instrumentId: "9001", interval: "1m", basis: "QUOTE", provider: "SYNTHETIC",
  priceUnit: "MICRO_INR", as_of_ns: "1800000012000000000", history_truncated: false, limited: false, bars: [bar] };

it("retains the exact session cursor and distinguishes evicted from limited bars", () => {
  const window = readHistory({ ...reply, history_truncated: true, as_of_ns: "1800000059999999999" }, "9001", "1m");
  expect(window.quotes).toEqual({ provider: "SYNTHETIC", truncated: true, limited: false, asOf: "1800000059999999999" });
  expect(window.bars).toEqual([bar]);
});

it.each([
  { instrumentId: "9002" }, { interval: "1s" }, { priceUnit: "TICKS" }, { basis: "FILL" },
  { as_of_ns: "1800000060000000000" }, { as_of_ns: null }, { as_of_ns: 1_800_000_012_000_000_000 },
  { bars: [bar, bar] }, { bars: [{ ...bar, finalized: true }] }, { bars: [{ ...bar, high_micro: 1 }] },
  { bars: [{ ...bar, quote_count: 0 }] }, { bars: [{ ...bar, open_time_ns: 1_800_000_001_000_000_000 }] },
  { bars: Array(301).fill(bar) }, { history_truncated: "true" },
])("rejects corrupt or mismatched quote windows (%#)", patch => {
  expect(() => readHistory({ ...reply, ...patch } as typeof reply, "9001", "1m")).toThrow(/History/);
});

it("distinguishes an idle instrument from an invalid empty response", () => {
  expect(readHistory({ ...reply, as_of_ns: null, bars: [] }, "9001", "1m").bars).toEqual([]);
  expect(() => readHistory({ ...reply, bars: [] }, "9001", "1m")).toThrow();
  expect(() => readHistory({}, "9001", "1m")).toThrow();
  expect(readHistory({ bars: [] }, "external", "1m")).toEqual({ bars: [] });
});
