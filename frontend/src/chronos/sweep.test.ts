import { afterEach, expect, it, vi } from "vitest";
import { sweep, variants } from "./sweep";
import { mark } from "./wealth";
import type { Session } from "./useSession";
const trader = { id:1, strategy:2, risk:3500, cash:100, opening:100, reports:true, sensitivity:2, horizon:3, positions:[] };
const result = { schema:1,status:"horizon",checkpoint:{ config:{ version:1, profiles:[{ actor:1, paths:{ ack:"3" } }] },
  sha256:"a".repeat(64) }, observed:{waiting:{}}, summary:{trades:2,rejected:0},
  trace:[],inspection:{actors:[trader],markets:[],orders:[],fills:[]} };
const session = { result, until:"400", offset:0 } as unknown as Session;
afterEach(() => vi.unstubAllGlobals());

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
    return Response.json({ ...result,inspection:{ ...result.inspection,actors:[{ ...trader,cash }] } });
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
