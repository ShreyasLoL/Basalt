import { it, expect } from "vitest";
import { actorChanges, companyChanges } from "./impact";
import type { Result } from "./model";
function sample(id: number, cash: number, period: number) {
  return { inspection:{ actors:[{ id,market:9001,cash,opening:100,positions:[] }], markets:[],
    reports:[{ company:1,period,cash,profit:cash-10,produced:4,dividends:0,failed:false }] } } as unknown as Result;
}

it("never pairs unrelated operators, periods or participant identities", () => {
  const a = sample(1,60,1), b = sample(2,40,2);
  expect(actorChanges(a,b)).toEqual([]);
  expect(companyChanges(a,b)).toEqual([]);
  const next = sample(1,90,1);
  expect(actorChanges(a,next)[0].difference).toBe(30n);
  expect(companyChanges(a,next)[0]).toMatchObject({ cash:30, profit:30, output:0, failure:0 });
});
