import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { sweep, variants } from "./sweep";
import { walkForward } from "./forward";
import { mark } from "./wealth";
import type { Session } from "./useSession";
const trader = { id:1, strategy:2, risk:3500, cash:100, opening:100, reports:true, sensitivity:2, horizon:3, positions:[] };
// The first walk-forward cut is at 100 ns. All stubbed replies must fit it.
const result = { schema:1,status:"horizon",checkpoint:checkpointFixture({ time_ns: "100", config: { version: 1, profiles: [{ actor: 1, paths: { ack: "3" } }] } }), observed:{waiting:{}}, summary:{trades:2,rejected:0},
  trace:[],inspection: { next_ns: null,actors:[trader],markets:[],orders:[],fills:[]} };
const session = { result, until:"400", offset:0 } as unknown as Session;
afterEach(() => { vi.useRealTimers(); vi.unstubAllGlobals(); });

it.each(["forward","sweep"])("continues a %s study after one rate refusal without double counting",async kind => {
  vi.useFakeTimers();
  const send = vi.fn(replyForRequest(result))
    .mockImplementationOnce(replyForRequest(result))
    .mockReturnValueOnce(Response.json({ code:"CHRONOS_RATE" },{status:429}));
  vi.stubGlobal("fetch",send);
  const signal = new AbortController().signal;
  const update = vi.fn(), waiting = vi.fn();
  const task = kind === "forward" ? walkForward(session,1,"order","1,3",signal,update,waiting) :
    sweep(session,1,"order","1,3",0,signal,update,waiting);
  await vi.advanceTimersByTimeAsync(60000);
  await task;
  const total = kind === "forward" ? 8 : 6;
  expect(waiting.mock.calls).toEqual([[true],[false]]);
  expect(send).toHaveBeenCalledTimes(total+1);
  expect(update).toHaveBeenCalledTimes(total);
  expect(update).toHaveBeenLastCalledWith(total,total);
});

it("preserves non-varied rules and latency overrides", () => {
  const arms = variants(session,1,"strategy","");
  expect(arms).toHaveLength(8);
  expect(arms[4].config.rules?.[0]).toMatchObject({ risk_bps:3500,strategy:4,horizon:3,sensitivity:2 });
  expect(variants(session,1,"service","1,2")[0].config.profiles?.[0].paths).toEqual({ack:"3",service:"1"});
  expect(() => variants(session,1,"risk_bps","5,5")).toThrow();
  expect(() => variants(session,1,"market","1,1e6")).toThrow();
});
it("ranks by training seeds even when the third seed flips the winner", async () => {
  const send = vi.fn((_route,init) => {
    const { config } = JSON.parse(init.body);
    const cash = 100 + config.rules[0].risk_bps * (config.tie_seed === 2 ? -1 : 1);
    return Response.json({ ...result,checkpoint:{ ...result.checkpoint,config },inspection:{ ...result.inspection,actors:[{ ...trader,cash }] } });
  });
  vi.stubGlobal("fetch",send);
  const data = await sweep(session,1,"risk_bps","1,2",0,new AbortController().signal,vi.fn());
  expect(data.rows[0]).toMatchObject({ label:"2",score:"4" });
  expect(data.rows[0].samples[2].pnl).toBe("-2");
});
it("includes all positions and distinguishes passive appreciation from trading", () => {
  const a = { ...session.result.inspection.actors[0], cash:70, positions:[[1,1,2],[2,4,4]] as [number,number,number][] };
  const markets = [{ id:1,reference:20,last:40 },{ id:2,reference:10,last:null }] as Session["result"]["inspection"]["markets"];
  expect(mark(a,markets)).toMatchObject({ opening:160n,value:190n,pnl:30n,excess:10n });
});
