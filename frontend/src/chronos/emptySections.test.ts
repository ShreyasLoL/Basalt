import { act, cleanup, renderHook } from "@testing-library/react";
import { afterEach, expect, it } from "vitest";
import { branchPlan } from "./fork";
import { buildPlan, edit, preset } from "./plan";
import { useSession, type Session } from "./useSession";
import { halt } from "./WindowEditor";

const config = { version:1, population:24, autonomous:false, defaults:{}, profiles:[], commands:[] };
const plan = { schema:1, config, until_ns:"50" };
const session = { until:"50", offset:0, result:{ checkpoint:{ config, time_ns:"1", events:0 } } } as unknown as Session;

afterEach(cleanup);

it("distinguishes explicit empty sections from omitted sections across control changes", () => {
  for (const extra of [ {}, { defaults:{} }, { profiles:[] }, { commands:[] }, config ]) {
    const original = { version:1, ...extra };
    const draft = edit({ ...plan, config:original });
    expect(buildPlan({ ...draft, until:"75", budget:13, rows:0 }).config).toStrictEqual(original);
  }
});

it("restores checkpoint section presence along with the settings and keeps edited controls", () => {
  const hook = renderHook(useSession);
  act(() => hook.result.current.openCheckpoint(edit(plan),session));
  act(() => hook.result.current.change({ ...preset("blank"), until:"100", budget:33, rows:0 }));
  expect(buildPlan(hook.result.current.draft).config).not.toHaveProperty("commands");
  act(() => hook.result.current.restoreSettings());
  expect(buildPlan(hook.result.current.draft)).toStrictEqual({
    schema:1, config, until_ns:"100", max_events:33, trace_limit:0,
  });
});

it("adds only the requested intervention when branching a plan with empty collections", () => {
  const branch = branchPlan(session,"100",halt);
  expect(branch.config).toStrictEqual({ ...config, windows:[{ ...halt,after:0 }] });
});
