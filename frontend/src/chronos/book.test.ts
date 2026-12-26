import { expect, it } from "vitest";
import { depth, transfers } from "./book";
it("builds price priority depth independently of order sequence", () => {
  const o = { id:"1", market:9, price:12, side:"Buy", remaining:3, actor:1 };
  expect(depth([o, { ...o, market:8 }, { ...o, price:15 }, { ...o, side:"Sell" }, o],9,"Buy"))
    .toEqual([{ price:15, size:3, total:3 },{ price:12, size:6, total:9 }]);
});
it("keeps transfer direction and exact notional beyond safe float precision", () => {
  const f = { id:1, market:9, price:999999999999, quantity:999999999, seller:1, buyer:2, buy:"2", sell:"1", time_ns:"1" };
  const rows = transfers([f, f, { ...f, buyer:1, seller:2 }],9);
  expect(rows).toHaveLength(2);
  expect(rows[0].gross).toBe(2n*999999999999n*999999999n);
});
