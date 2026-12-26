import { expect, it } from "vitest";
import { reconcile } from "./reconcile";
import type { Result } from "./model";

function fixture() {
  return { working:2, markets:[{id:11, company:1}],
    actors:[
      { id:1, market:11, opening:10, cash:15, reserved_cash:0, assets:1, reserved_assets:1, positions:[[11,2,1]] },
      { id:2, market:11, opening:30, cash:25, reserved_cash:8, assets:1, reserved_assets:0, positions:[[11,0,1]] },
    ],
    ledger:{ issued:100, currency:"BSC", reservations:2,
      investors:{ opening:40, held:40, reserved:8 }, household:{ opening:35, held:30, reserved:0 },
      firms:{ opening:25, held:30, reserved:0 }, treasuries:[{ company:1, opening:25, held:30 }],
      assets:[{ market:11, issued:2, held:2, reserved:1 }] },
  } as unknown as Result["inspection"];
}

it("balances currency and units while counting locked resources exactly once", () => {
  expect(reconcile(fixture())).toMatchObject({ errors:[], issued:100, held:100, reserved:8,
    assets:[{ counted:2,reserved:1,ok:true }] });
});
it("finds missing bilateral transfers even when the reported supply still matches", () => {
  const data = fixture();
  data.actors[0].cash -= 5;
  data.actors[1].positions[0][2] = 0;
  expect(reconcile(data)?.errors).toEqual(["Participant cash","Actor 2 inventory","Market 11 shares"]);
});
it("flags orphan locks, missing treasuries, changed supply and duplicate assets", () => {
  const data = fixture();
  data.ledger!.assets.push(data.ledger!.assets[0]);
  data.ledger!.household.held++;
  data.ledger!.treasuries.pop();
  data.working--;
  expect(reconcile(data)?.errors).toEqual(["Currency supply","Order and reservation counts","Company treasuries","Instrument roster"]);
});
