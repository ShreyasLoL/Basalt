import { checkpointFixture } from "./test/checkpoint";
import { act, cleanup, renderHook } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { useSession, type Session } from "./useSession";
import { advanceFrame, seek } from "./timeline";
import { buildPlan, preset } from "./plan";

const draft = preset("race");
const checkpoint = checkpointFixture({ config: buildPlan(draft).config });
const result = { schema:1, status:"horizon", checkpoint, summary:{}, observed:{ waiting:{} },
  trace:[], inspection:{ actors:[{}], markets:[], orders:[], fills:[], next_ns:"2000" } };
const session = { until:"1000", offset:15, result:{ ...result,
  trace:[{ event:17, phase:"settle", time_ns:"130" }] } } as unknown as Session;
afterEach(() => { cleanup(); vi.unstubAllGlobals(); });

it("retains the trace window on Resume when a later horizon contains no new events", async () => {
  vi.stubGlobal("fetch",vi.fn().mockResolvedValueOnce(Response.json(result)));
  const hook = renderHook(useSession);
  act(() => hook.result.current.openCheckpoint({ ...draft,until:"1500" },session));
  await act(async () => hook.result.current.run(true));
  expect(hook.result.current.session).toMatchObject({ until:"1500", offset:15, result:{ trace:session.result.trace } });
});

it("keeps the selected page when playing a completed run", async () => {
  vi.stubGlobal("fetch",vi.fn().mockResolvedValueOnce(Response.json(result)));
  const next = await advanceFrame(session,"1000",100,"",new AbortController().signal);
  expect(next.offset).toBe(15);
  expect(next.result.trace).toEqual(session.result.trace);
});

it("rejects a changed queue at the current revision during seek and playback", async () => {
  const changed = { ...result, checkpoint: { ...checkpoint, queue_sha256: "f".repeat(64) } };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(changed)));
  const signal = new AbortController().signal;
  await expect(seek(session, checkpoint.events, signal)).rejects.toThrow(/diverged/);
  await expect(advanceFrame(session, "1000", 100, "", signal)).rejects.toThrow(/diverged/);
});

it("refuses a changed checkpoint at the same revision", async () => {
  const changed = { ...result, checkpoint:{ ...checkpoint, sha256:"b".repeat(64) } };
  vi.stubGlobal("fetch",vi.fn().mockResolvedValueOnce(Response.json(changed)));
  await expect(advanceFrame(session,"1000",100,"",new AbortController().signal)).rejects.toThrow(/diverged/);
});
