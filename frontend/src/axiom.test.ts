import { describe, expect, it } from "vitest";
import { design, snapshot } from "./axiom";

const seed = "18446744073709551615";
const plan = design("steady", seed, "24", "600", "2000");

describe("Axiom interchange", () => {
  it("retains uint64 precision without accepting injected JSON or over-budget designs", () => {
    expect(plan).toContain('"' + 'seeds":[' + seed + ']');
    for (const input of ["18446744073709551616", "-1", "1,1", "1],", "01", "1e4"]) {
      expect(() => design("steady", input, "24", "600", "2000")).toThrow();
    }
    expect(() => design("steady", "1", "25", "300030", "2000")).toThrow(/history/);
    expect(() => design("steady", "1", "9987", "1000000", "2000")).toThrow();
  });

  it("refuses a partial run with invented details or inconsistent coverage", () => {
    const config = { traders: 24, scenario: "steady", steps: 600, sample: 60 };
    const names = ["control", "bonus"];
    const pending = { schema: 1, kind: "axiom", collection: "a".repeat(64), worker: "b".repeat(64),
      plan, selected: 0, currency: "BSC", multiple: 12, detail: null,
      runs: names.map((name, index) => ({ index, case: name, point: 0, seed, config, status: "pending" })),
      groups: names.map(name => ({ n: 1, case: name, point: 0, metrics: {}, effects: {} })) };
    expect(snapshot(JSON.stringify(pending)).plan).toBe(plan);
    for (const change of [{ schema: 2 }, { detail: {} }, { groups: [] }, { runs: [] }, { selected: 2 }]) {
      expect(() => snapshot(JSON.stringify({ ...pending, ...change }))).toThrow();
    }
  });
});
