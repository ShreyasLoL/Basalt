import { afterEach, expect, it, vi } from "vitest";
import { checkpointFixture } from "./test/checkpoint";
import { readFile } from "./files";
import { execute } from "./runApi";

afterEach(() => vi.unstubAllGlobals());

it.each([
  { events: undefined },
  { events: 100001 },
  { time_ns: "001" },
  { time_ns: "9223372036854775808" },
  { config: {} },
  { schema: 2 },
  { busy: 29 },
  { tail_ns: 0 },
  { local_sha256: ["a".repeat(64)] },
  { history_sha256: "z".repeat(64) },
  { queue_sha256: undefined },
  { exchange_sha256: "a" },
  { sha256: ["a".repeat(64)] },
  { until_ns: "123" },
])("rejects malformed checkpoint fields in files and server replies %#", async patch => {
  const checkpoint = { ...checkpointFixture(), ...patch };
  const result = {
    schema: 1, status: "horizon", checkpoint, trace: [], summary: {}, observed: { waiting: {} },
    inspection: { next_ns: null, actors: [{}], markets: [], fills: [], orders: [] },
  };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(result)));
  expect.soft(() => readFile(JSON.stringify(checkpoint))).toThrow();
  const request = { schema: 1, config: { version: 1 }, until_ns: "1000" };
  await expect(execute(request, new AbortController().signal)).rejects.toThrow(/Incomplete Chronos/);
});

it.each(["fresh", "resumed"] as const)("checks the requested configuration on a %s run", async mode => {
  const config = { version: 1, defaults: { order: ["1", "2"] } };
  const request = { schema: 1, until_ns: "1000", ...(mode === "fresh"
    ? { config } : { resume: checkpointFixture({ config, events: 1 }) }) };
  const reply = (order: string[]) => Response.json({
    schema: 1, status: "horizon", trace: [], summary: {}, observed: { waiting: {} },
    checkpoint: checkpointFixture({ config: { defaults: { order }, version: 1 } }),
    inspection: { next_ns: null, actors: [{}], markets: [], fills: [], orders: [] },
  });
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(reply(["2", "1"])).mockResolvedValueOnce(reply(["1", "2"])));
  const signal = new AbortController().signal;
  await expect(execute(request, signal)).rejects.toThrow(/configuration/);
  expect((await execute(request, signal)).checkpoint.config).toEqual(config);
});

const prefix = checkpointFixture({ events: 4, time_ns: "20" });
const advance = { schema: 1, resume: prefix, until_ns: "30", max_events: 2 };
function answer(events: number, time_ns: string, next_ns: unknown, status = "horizon") {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({
    schema: 1, status, checkpoint: checkpointFixture({ events, time_ns }), trace: [],
    observed: { waiting: {} }, summary: {}, inspection: { next_ns, actors: [{}], markets: [], fills: [], orders: [] },
  })));
}

it.each([
  [3, "25", "31"],
  [7, "25", "31"],
  [5, "19", "31"],
  [5, "31", "32"],
  [5, "25", "24"],
  [5, "25", "0031"],
  [5, "25", 31],
  [5, "25", "9223372036854775808"],
] as const)("rejects a response outside the requested revision or clock bounds %#", async (events, now, next) => {
  answer(events, now, next);
  await expect(execute(advance, new AbortController().signal)).rejects.toThrow(/timeline/);
});

it.each([
  ["horizon", "30"], ["event_limit", "31"], ["event_limit", null], ["horizon", undefined],
] as const)("rejects %s when the next calendar event is %s", async (status, next) => {
  answer(6, "25", next, status);
  await expect(execute(advance, new AbortController().signal)).rejects.toThrow(/timeline/);
});

it("allows simultaneous events at the horizon and the full additional event budget", async () => {
  answer(6, "30", "30", "event_limit");
  const result = await execute(advance, new AbortController().signal);
  expect(result.checkpoint.events).toBe(6);
});

it("allows an empty replay at the exact signed clock limit", () => {
  const checkpoint = checkpointFixture({ time_ns: "9223372036854775807", events: 0, busy: 0 });
  expect(readFile(JSON.stringify(checkpoint))).toEqual({ checkpoint });
});
