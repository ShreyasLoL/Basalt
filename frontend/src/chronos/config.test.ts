import { expect, it } from "vitest";
import { readFile } from "./files";
import { buildPlan, edit, preset } from "./plan";
import { checkpointFixture } from "./test/checkpoint";

const order = { send_ns: "10", actor: 1, order: 1, price: 50, quantity: 1 };
const rule = { actor: 1, strategy: 2, risk_bps: 500, horizon: 1, sensitivity: 2, max_spread: 0 };
const cases = [
  { capcity: 3 },
  { scenario: "missing" },
  { autonomous: "false" },
  { economy_seed: null },
  { rules: [{ ...rule, reports: "false" }] },
  { windows: [{ effect: "unknown", actor: 1, after: 0, length: 5, extra_ns: "0" }] },
  { production: { firm: 1, start: 2 } },
  { commands: [{ ...order, action: "cancel" }] },
  { commands: [{ ...order, action: "bid" }] },
  { commands: [{ ...order, action: "sell", quantity: null }] },
  { commands: [{ ...order, action: "buy", send_ns: 1 }] },
  { defaults: { ask: "9" } },
  { defaults: { market: "1..2" } },
  { defaults: { service: "[1,2]" } },
  { defaults: { order: [1, 2] } },
  { defaults: { order: ["0", "01"] } },
  { defaults: { observe: [] } },
  { defaults: { service: { min: 1, max: 2 } } },
  { defaults: { report: { min: "1", max: "2", noise: "3" } } },
  { profiles: [{ actor: 3, paths: { ack: null } }] },
  { profiles: [{ actor: 3, paths: {}, default: true }] },
];

it.each(cases)("rejects unsupported config in both plans and checkpoints %#", patch => {
  const config = { version: 1, ...patch };
  const plan = { schema: 1, config, until_ns: "1000" };
  expect.soft(() => readFile(JSON.stringify(plan))).toThrow();
  expect(() => readFile(JSON.stringify({ ...checkpointFixture(), config }))).toThrow();
});

it("keeps zero seeds, explicit empty sections and typed delays intact across file editing", () => {
  const draft = preset("blank");
  draft.world.economy_seed = 0;
  draft.keepEmpty = { commands: true, profiles: true, defaults: true };
  const plan = buildPlan(draft);
  for (const defaults of [{}, { order: ["1", "2"], report: { min: "0", max: "4" }, market: "0" }]) {
    const input = { ...plan, config: { ...plan.config, defaults } };
    const file = readFile(JSON.stringify(input));
    if (!("plan" in file)) throw new Error("Expected an editable plan.");
    expect(buildPlan(edit(file.plan))).toEqual(input);
  }
});
