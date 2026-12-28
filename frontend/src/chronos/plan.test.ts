import { describe, expect, it } from "vitest";
import { buildPlan, edit, preset } from "./plan";
import race from "../../../experiments/chronos/race.json";
import operating from "../../../experiments/chronos/operating.json";

describe("Chronos plans", () => {
  it("isolates the two Nexus preset treatments and preserves editable windows", () => {
    const outage = buildPlan(preset("supply"));
    const halted = buildPlan(preset("halt"));
    expect(outage.config.production).toMatchObject({start:2,periods:2,capacity_bps:0});
    expect(halted.config.windows?.[0]).toMatchObject({after:10,effect:"halt"});
    expect(buildPlan(edit(outage))).toEqual(outage);
    expect(buildPlan(edit(halted))).toEqual(halted);
    delete outage.config.production;
    delete halted.config.windows;
    expect(outage).toEqual(buildPlan(preset("operating")));
    expect(halted).toEqual(buildPlan(preset("race")));
  });
  it("rejects zero-duration windows and duplicate actor rules", () => {
    const plan = preset("halt");
    plan.world.windows![0].length=0;
    expect(() => buildPlan(plan)).toThrow(/length/);
    const draft = preset("operating");
    const rule = {actor:1, strategy:3, reports:false, sensitivity:1,horizon:1,risk_bps:10,max_spread:0};
    draft.world.rules=[rule,rule];
    expect(() => buildPlan(draft)).toThrow(/one strategy/);
  });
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
  it.each([
    ["capacity", 100000], ["service_limit", 100000], ["cascade", 1000000],
  ] as const)("enforces the desktop %s limit without adding implicit settings", (key, limit) => {
    const draft = preset("blank");
    expect(buildPlan(draft).config).not.toHaveProperty(key);
    draft.world[key] = limit;
    expect(buildPlan(draft).config[key]).toBe(limit);
    draft.world[key] = limit + 1;
    expect(() => buildPlan(draft)).toThrow(String(limit));
  });

  it("reserves space for every initial wake, command and operating close", () => {
    const manual = preset("race");
    manual.world.capacity = 3;
    expect(() => buildPlan(manual)).toThrow(/at least 4/);
    manual.world.capacity = 4;
    expect(buildPlan(manual).config.capacity).toBe(4);

    const automatic = preset("blank");
    delete automatic.world.autonomous;
    delete automatic.world.population;
    automatic.world.capacity = 96;
    expect(() => buildPlan(automatic)).toThrow(/at least 97/);
    automatic.world.capacity = 97;
    expect(buildPlan(automatic).config.capacity).toBe(97);
  });

  it("rejects numeric send times supplied through JSON", () => {
    const plan = JSON.parse(JSON.stringify(race));
    plan.config.commands[0].send_ns = 42;
    expect(() => buildPlan(edit(plan))).toThrow(/nanoseconds/);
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
