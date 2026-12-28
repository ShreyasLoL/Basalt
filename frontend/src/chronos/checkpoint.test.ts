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
    inspection: { actors: [{}], markets: [], fills: [], orders: [] },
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
    inspection: { actors: [{}], markets: [], fills: [], orders: [] },
  });
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(reply(["2", "1"])).mockResolvedValueOnce(reply(["1", "2"])));
  const signal = new AbortController().signal;
  await expect(execute(request, signal)).rejects.toThrow(/configuration/);
  expect((await execute(request, signal)).checkpoint.config).toEqual(config);
});

it("allows an empty replay at the exact signed clock limit", () => {
  const checkpoint = checkpointFixture({ time_ns: "9223372036854775807", events: 0, busy: 0 });
  expect(readFile(JSON.stringify(checkpoint))).toEqual({ checkpoint });
});
