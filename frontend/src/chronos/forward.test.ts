import { expect, it } from "vitest";
import { evaluateWindows } from "./forward";

const row = (label:string, values:number[]) => ({ label, samples:values.map((v,i) => ({time:String(i+1),pnl:String(v)})) });
it("selects at each cut without seeing the next window", () => {
  const windows = evaluateWindows([row("A",[1,3,-4,1000]),row("B",[1,4,30,2])]);
  expect(windows.map(w => w.label)).toEqual(["A","B","B"]);
  expect(windows.map(w => w.subsequent)).toEqual(["2","26","-28"]);
  expect(windows[0].tied).toBe(2);
  expect(() => evaluateWindows([row("C",[1])])).toThrow();
});
