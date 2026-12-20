import { describe, expect, it } from "vitest";
import { buildPlan, edit, preset } from "./plan";
import race from "../../../experiments/chronos/race.json";
import operating from "../../../experiments/chronos/operating.json";

describe("Chronos plans", () => {
  it("preserves the two native reference configurations", () => {
    expect(buildPlan(preset("race")).config).toEqual(race.config);
    expect(buildPlan(preset("operating")).config).toEqual(operating.config);
    expect(buildPlan(preset("cancel")).config.commands?.[2]).toEqual({ actor: 1, order: 101, send_ns: "100", action: "cancel" });
  });
  it("isolates the 15-second private report treatment from all other settings", () => {
    const slow = buildPlan(preset("slow"));
    const ordinary = buildPlan(preset("operating"));
    expect(slow.config.defaults?.report).toBe("15000000000");
    expect(ordinary.config.defaults?.report).toBe("70000");
    slow.config.defaults!.report = ordinary.config.defaults!.report;
    expect(slow).toEqual(ordinary);
  });

  it("keeps large decimal times and per-actor inheritance exact", () => {
    const draft = preset("race");
    draft.until = "9223372036854775807";
    draft.profiles.push({ actor: 13, paths: { market: "9..12", service: "[0, 0, 9007199254740993]" } });
    const plan = buildPlan(draft);
    expect(plan.config.profiles?.[0].paths).toEqual({ market: { min: "9", max: "12" }, service: ["0", "0", "9007199254740993"] });
    expect(buildPlan(edit(plan))).toEqual(plan);
  });
  it("rejects invalid delays and ambiguous financial inputs", () => {
    const d = preset("race");
    for (const bad of ["-1", "1..0", "[1,]", "1.5", "00", "9223372036854775808"]) {
      d.defaults.service = bad;
      expect(() => buildPlan(d)).toThrow();
    }
    d.defaults.service = "0";
    d.commands[1].order = 101;
    expect(() => buildPlan(d)).toThrow(/repeats/);
    d.commands[1].order = 102;
    d.world.population = 12;
    expect(() => buildPlan(d)).toThrow(/actor/);
  });
});
