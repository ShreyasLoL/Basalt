import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { fork } from "./fork";
import { halt } from "./WindowEditor";
import { buildPlan, preset } from "./plan";
import type { Session } from "./useSession";
import { locateDifference } from "./divergence";

const plan = buildPlan(preset("race"));
const cp = checkpointFixture({ config: plan.config, events: 2, time_ns: "1" });
const result = { schema:1,status:"event_limit",checkpoint:cp, observed:{waiting:{}},summary:{},
  trace:[],inspection: { next_ns: "1",actors:[{}],fills:[],orders:[],markets:[]} };
const session = { until:plan.until_ns, result, offset:0 } as unknown as Session;
afterEach(() => vi.unstubAllGlobals());

it("advances both arms from the same verified cut without changing the parent", async () => {
  const send = vi.fn().mockImplementationOnce(replyForRequest({ ...result, checkpoint:{ ...cp,sha256:"b".repeat(64) } }))
    .mockImplementationOnce(replyForRequest({ ...result, checkpoint:{...cp,events:30} }))
    .mockImplementationOnce(replyForRequest({ ...result, checkpoint:{...cp,events:29} }));
  vi.stubGlobal("fetch",send);
  const { branch, baseline } = await fork(session,"1000",halt,new AbortController().signal);
  expect(branch.parent).toBe(cp.sha256);
  expect(baseline.result.checkpoint.events).toBe(30);
  const [cut,original,changed] = send.mock.calls.map(call => JSON.parse(call[1].body));
  expect(cut.config.windows[0].after).toBe(2);
  expect(original.resume.sha256).toBe(cp.sha256);
  expect(changed.resume.sha256).toBe("b".repeat(64));
  expect(session.result.checkpoint.config.windows).toBeUndefined();
});

it.each(["queue_sha256","local_sha256","history_sha256","exchange_sha256","busy","tail_ns"])(
  "rejects divergence in %s before continuing either future", async k => {
    const send = vi.fn(replyForRequest({ ...result, checkpoint:{ ...cp,[k]:k === "busy" ? 1 : k === "tail_ns" ? "2" : "f".repeat(64) } }));
    vi.stubGlobal("fetch",send);
    await expect(fork(session,"1000",halt,new AbortController().signal)).rejects.toThrow(k);
    expect(send).toHaveBeenCalledOnce();
  });

it("locates first divergent revision regardless of schedule IDs", async () => {
  const side = (n:number) => ({ until:"1000", offset:0, result:{ ...result,
    checkpoint:{ ...cp, config:{ ...cp.config,tie_seed:n }, events:1234, history_sha256:String(n).padStart(64,"0") } } }) as unknown as Session;
  const send = vi.fn((_route,init) => {
    const { max_events:n, config, trace_limit } = JSON.parse(init.body);
    return Response.json({ ...result,checkpoint:{ ...cp,config,events:n,history_sha256:String(n<903 ? 0 : config.tie_seed).padStart(64,"0") },
      trace:trace_limit ? [{ event:1600+config.tie_seed }] : [] });
  });
  vi.stubGlobal("fetch",send);
  const diff = await locateDifference(side(1),side(2),new AbortController().signal,vi.fn());
  expect(diff).toMatchObject({ revision:903,common:902,left:{ event:1601 },right:{ event:1602 } });
  expect(send.mock.calls.length).toBeLessThan(26);
});
