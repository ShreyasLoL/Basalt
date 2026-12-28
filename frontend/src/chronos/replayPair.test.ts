import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { replayPair } from "./replayPair";
import type { Study } from "./study";
const digest = "a".repeat(64);
const plan = { version:1, tie_seed:42, strategy_seed:90 };
const result = { schema:1, status:"horizon", checkpoint: checkpointFixture({ config: plan, sha256: digest }),
  summary:{}, trace:[], inspection: { next_ns: null, actors:[{}], fills:[], orders:[], markets:[] }, observed:{ waiting:{} } };
const sample = { until_ns:"1000", mode:"ties", baseline:plan, current:plan, rows:[
  { seed:12, baseline:{ digest }, current:{ digest } },
] } as unknown as Study;

afterEach(() => vi.unstubAllGlobals());
it("replays the selected seed with original routes and verifies both digests", async () => {
  const send = vi.fn(replyForRequest(result));
  vi.stubGlobal("fetch", send);
  const pair = await replayPair(sample,12,new AbortController().signal);
  expect(pair.current.until).toBe("1000");
  for (const call of send.mock.calls)
    expect(JSON.parse(String(call[1].body)).config).toEqual({ ...plan, tie_seed:12 });
  expect(plan.tie_seed).toBe(42);
});

it("rejects an incomplete second arm and never publishes a partial pair", async () => {
  const send = vi.fn().mockImplementationOnce(replyForRequest(result))
    .mockImplementationOnce(replyForRequest({ ...result, status:"event_limit", inspection:{ ...result.inspection, next_ns:"200" } }));
  vi.stubGlobal("fetch",send);
  const signal = new AbortController().signal;
  await expect(replayPair(sample,3,signal)).rejects.toThrow(/outside/);
  expect(send).not.toHaveBeenCalled();
  await expect(replayPair({ ...sample,mode:"all" },12,signal)).rejects.toThrow(/current/);
  expect(JSON.parse(send.mock.calls[1][1].body).config).toMatchObject({ strategy_seed:12, economy_seed:12, latency_seed:12, tie_seed:12 });
});
