import { expect, it } from "vitest";
import { settingsDiff } from "./settingsDiff";

it("locates exact route changes and retains the order of empirical samples", () => {
  const a = { version:1, profiles:[{ actor:13, paths:{ order:["3","9"], service:"8" } }] };
  const b = { version:1, profiles:[{ actor:13, paths:{ service:"8", order:["3","9"] } }] };
  expect(settingsDiff(a,b)).toEqual([]);
  b.profiles[0].paths.order.reverse();
  expect(settingsDiff(a,{ ...b, tie_seed:0 })).toEqual([
    { path:"profiles[0].paths.order[0]", before:"3", after:"9" },
    { path:"profiles[0].paths.order[1]", before:"9", after:"3" },
    { path:"tie_seed", before:"Absent", after:"0" },
  ]);
});
