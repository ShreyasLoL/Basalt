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

it("allows an empty replay at the exact signed clock limit", () => {
  const checkpoint = checkpointFixture({ time_ns: "9223372036854775807", events: 0, busy: 0 });
  expect(readFile(JSON.stringify(checkpoint))).toEqual({ checkpoint });
});
