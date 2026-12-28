import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { study } from "./study";
import { buildPlan, preset } from "./plan";
import type { Session } from "./useSession";

function session(transit: string) {
  const draft = preset("race");
  draft.defaults.order = transit;
  return { until: draft.until, result: { status: "horizon", checkpoint: { config: buildPlan(draft).config } } } as Session;
}
function reply(skipped:unknown = 0) {
  return replyForRequest({ schema: 1, status: "horizon", checkpoint: checkpointFixture(),
    summary: { trades:1, sent:3, rejected:0, skipped, decisions:0 }, trace: [], inspection: { next_ns: null, actors: [{}], fills: [{ buyer: 13 }], orders: [], markets: [] },
    observed: { waiting: { count: 1, sum_ns: "3" } } });
}
afterEach(() => { vi.useRealTimers(); vi.unstubAllGlobals(); });

const limited = () => Response.json({ code:"CHRONOS_RATE" },{ status:429 });

it("retains a completed arm and retries only the rate-limited arm after one minute", async () => {
  vi.useFakeTimers();
  const send = vi.fn().mockImplementationOnce(reply()).mockResolvedValueOnce(limited()).mockImplementationOnce(reply());
  vi.stubGlobal("fetch",send);
  const progress = vi.fn(), waiting = vi.fn();
  const work = study(session("10"),session("9"),1,1,"all",new AbortController().signal,progress,waiting);
  await vi.advanceTimersByTimeAsync(59999);
  expect(waiting).toHaveBeenLastCalledWith(true);
  expect(send).toHaveBeenCalledTimes(2);
  await vi.advanceTimersByTimeAsync(1);
  expect((await work).rows).toHaveLength(1);
  expect(progress.mock.calls).toEqual([[1],[2]]);
  expect(send.mock.calls[1][1].body).toEqual(send.mock.calls[2][1].body);
  expect(waiting).toHaveBeenLastCalledWith(false);
});

it("cancels pending rate waits immediately and leaves no timer", async () => {
  vi.useFakeTimers();
  const send = vi.fn(limited);
  vi.stubGlobal("fetch",send);
  const controller = new AbortController();
  const work = study(session("10"),session("9"),1,1,"all",controller.signal,vi.fn());
  await vi.advanceTimersByTimeAsync(100);
  controller.abort();
  await expect(work).rejects.toMatchObject({ name:"AbortError" });
  expect(vi.getTimerCount()).toBe(0);
  expect(send).toHaveBeenCalledOnce();
});

it("keeps a second rate refusal and other failures visible", async () => {
  vi.useFakeTimers();
  const send = vi.fn(limited);
  vi.stubGlobal("fetch",send);
  const run = () => study(session("10"),session("9"),1,1,"ties",new AbortController().signal,vi.fn());
  const check = expect(run()).rejects.toMatchObject({ status:429 });
  await vi.advanceTimersByTimeAsync(60000);
  await check;
  expect(send).toHaveBeenCalledTimes(2);
  send.mockReturnValueOnce(Response.json({ code:"CHRONOS_BUSY" },{status:409}));
  await expect(run()).rejects.toMatchObject({ status:409 });
  expect(send).toHaveBeenCalledTimes(3);
});

it("pairs seeds and preserves independently configured routes", async () => {
  const calls: Record<string, unknown>[] = [];
  vi.stubGlobal("fetch", vi.fn((_path: string, init: RequestInit) => {
    calls.push(JSON.parse(String(init.body)).config);
    return reply()(_path, init);
  }));
  const a = session("10");
  const b = session("9");
  const progress = vi.fn();
  const comparison = await study(a, b, 4, 2, "ties", new AbortController().signal, progress);
  expect(calls.map(c => c.tie_seed)).toEqual([4,4,5,5]);
  expect(calls[0]).toMatchObject({ defaults: { order: "10" } });
  expect(calls[1]).toMatchObject({ defaults: { order: "9" } });
  expect(comparison.baseline.tie_seed).toBe(42);
  expect(comparison.analysis.map(row => row.name)).toEqual(["trades","rejected","sent","decisions","skipped"]);
  expect(progress).toHaveBeenLastCalledWith(4);
});

it("does not launch subsequent trials after cancellation", async () => {
  const controller = new AbortController();
  const send = vi.fn(reply());
  vi.stubGlobal("fetch", send);
  await expect(study(session("10"), session("9"), 0, 8, "all", controller.signal,
    () => controller.abort())).rejects.toThrow();
  expect(send).toHaveBeenCalledOnce();
});

it("rejects mismatched horizons and oversized sweeps before dispatch", async () => {
  const a = session("10");
  const signal = new AbortController().signal;
  await expect(study(a, { ...a, until: "5" }, 0, 1, "ties", signal, vi.fn())).rejects.toThrow(/horizon/);
  await expect(study(a, a, 0, 25, "ties", signal, vi.fn())).rejects.toThrow(/seeds/);
});

it.each([null,-1,1.5,"0"])("never shrinks the tested outcome family for invalid skipped=%s",async skipped => {
  const send = vi.fn().mockImplementationOnce(reply()).mockImplementationOnce(reply(skipped));
  vi.stubGlobal("fetch",send);
  const progress = vi.fn();
  await expect(study(session("10"),session("9"),0,2,"all",new AbortController().signal,progress))
    .rejects.toThrow(/Incomplete trial measurements/);
  expect(send).toHaveBeenCalledTimes(2);
  expect(progress).toHaveBeenCalledOnce();
});
