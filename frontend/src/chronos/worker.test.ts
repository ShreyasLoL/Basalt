// @vitest-environment node
import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { expect, it } from "vitest";
import { readFile } from "./files";
import { sameCheckpoint } from "./checkpoint";
import { buildPlan, edit, preset, presets, type Preset } from "./plan";
import type { Request } from "./model";

// Frontend-only development does not require a native build. CI supplies the
// worker built by the same job, and a missing or broken executable must fail.
const worker = process.env.BASALT_CHRONOS_WORKER;
function run(request: Request) {
  const wire = execFileSync(resolve(worker!), {
    input: JSON.stringify({ ...request, trace_limit: 0 }), encoding: "utf8", timeout: 15_000, stdio: "pipe",
  });
  const { checkpoint, status, summary, observed } = JSON.parse(wire);
  const opened = readFile(JSON.stringify(checkpoint));
  if (!("checkpoint" in opened)) throw new Error("Worker returned a plan in place of a checkpoint.");
  expect(opened.checkpoint.config).toEqual("resume" in request ? request.resume.config : request.config);
  return { checkpoint: opened.checkpoint, status, summary, observed };
}

it.runIf(worker).each(Object.keys(presets) as Preset[])("preserves %s through native verification and editing", key => {
  const plan = buildPlan(preset(key));
  const { checkpoint } = run({ ...plan, max_events: 0 });
  expect(checkpoint.events).toBe(0);
  expect(buildPlan(edit({ ...plan, config: checkpoint.config }))).toEqual(plan);
});

it.runIf(worker).each([false, true])("matches native initial capacity with autonomous=%s", autonomous => {
  const draft = preset("race");
  draft.world.autonomous = autonomous;
  const initial = autonomous ? 40 : 4;
  draft.world.capacity = initial;
  const plan = buildPlan(draft);
  expect(run({ ...plan, max_events: 0 }).checkpoint.events).toBe(0);
  draft.world.capacity = initial - 1;
  expect(() => buildPlan(draft)).toThrow(/at least/);
  expect(() => run({ ...plan, config: { ...plan.config, capacity: initial - 1 }, max_events: 0 })).toThrow(/calendar full/);
});

it.runIf(worker).each(["race", "halt", "operating", "supply"])(
  "resumes the desktop %s file to the same native state as uninterrupted execution",
  name => {
    const file = readFile(readFileSync(resolve("../experiments/chronos", name + ".json"), "utf8"));
    if (!("plan" in file)) throw new Error("Expected a bundled Chronos plan.");
    const plan = file.plan;
    const reference = run(plan);
    // In the liquidity race both buyers have arrived but neither has finished.
    const cut = name === "race" ? 13 : 1;
    const { checkpoint } = run({ ...plan, max_events: cut });
    expect(checkpoint.events).toBe(cut);
    if (name === "race") expect(checkpoint.busy).toBe(2);
    const resumed = run({ schema: 1, resume: checkpoint, until_ns: plan.until_ns });
    expect(sameCheckpoint(resumed.checkpoint, reference.checkpoint)).toBe(true);
    expect(resumed).toEqual(reference);
  },
  50_000,
);
