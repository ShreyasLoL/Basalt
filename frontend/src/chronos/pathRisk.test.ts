import { expect, it } from "vitest";
import { checkPath, pathRisk } from "./pathRisk";
function samples(values:string[]) {
  return values.map((wealth,revision) => ({ wealth, revision, time:"1", cash:100, reserved:25, known:100 }));
}
it("retains exact peak loss and recovery despite wealth outside JS safe integers", () => {
  const rows = samples(["9007199254740993","9007199254740995","9007199254740990","9007199254740994","9007199254740995"]);
  rows[3].known = 85;
  rows[4].known = 114;
  checkPath(rows,4);
  expect(pathRisk(rows)).toMatchObject({ peak:1,trough:2,loss:"5",recovery:4,gapAt:3,gap:"15",
    drawdowns:["0","0","5","1","0"] });
  expect(pathRisk(rows.slice(0,4)).recovery).toBe(-1);
});
it("handles a flat path and rejects missing or impossible samples", () => {
  const rows = samples(["1","1"]);
  expect(pathRisk(rows)).toMatchObject({ loss:"0", recovery:-1 });
  expect(() => checkPath(rows,2)).toThrow(/endpoint/);
  expect(() => checkPath([rows[0],rows[0],rows[1]],1)).toThrow(/sample/);
  expect(() => checkPath([{ ...rows[0],reserved:101 }],0)).toThrow(/sample/);
});
