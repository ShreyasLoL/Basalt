import { expect, it } from "vitest";
import { describePairs, correlation, adjustHolm } from "./inference";
it("uses both binomial tails and handles underpowered and tied trials", () => {
  expect(describePairs([1,2,3,4,5,6])).toMatchObject({ p: .03125, interval:[1,6], median:3.5 });
  expect(describePairs([-3,-3,0])).toMatchObject({ p:.5, tied:1, interval:null });
  expect(describePairs([0,0])).toMatchObject({ p:null, standardized:null });
  expect(describePairs([-1,1])).toMatchObject({ p:1, mean:0 });
  expect(() => describePairs([NaN])).toThrow();
});
it("drops undefined correlations and recognizes perfect inverse response", () => {
  expect(correlation([1,1],[1,2])).toBeNull();
  expect(correlation([1,2,3],[5,3,1])).toBe(-1);
});
it("applies Holm correction in rank order while preserving ties and missing tests", () => {
  expect(adjustHolm([.02, null, .01, .02])).toEqual([.06,null,.04,.06]);
  expect(adjustHolm([.8, .7])).toEqual([1,1]);
  expect(adjustHolm([null])).toEqual([null]);
});
