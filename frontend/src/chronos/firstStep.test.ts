import { checkpointFixture } from "./test/checkpoint";
import { act, cleanup, renderHook } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { useSession } from "./useSession";
import { buildPlan, preset } from "./plan";

const draft = preset("blank");
draft.until = "1";
draft.commands.push({ actor:1, order:1, action:"sell", price:50, quantity:1, send_ns:"10" });
const checkpoint = checkpointFixture({ config: buildPlan(draft).config, events: 0, time_ns: "1" });
const empty = { schema:1, status:"horizon", checkpoint, summary:{}, observed:{ waiting:{} },
  trace:[], inspection:{ actors:[{}], markets:[], orders:[], fills:[], next_ns:"10" } };
const first = { ...empty, status:"event_limit",
  checkpoint:{ ...checkpoint, events:1, time_ns:"10", sha256:"b".repeat(64) } };

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });

it("steps from genesis to the first scheduled event even across an empty horizon", async () => {
  const send = vi.fn().mockResolvedValueOnce(Response.json(empty)).mockResolvedValueOnce(Response.json(first));
  vi.stubGlobal("fetch",send);
  const hook = renderHook(useSession);
  act(() => hook.result.current.change(draft));
  await act(async () => hook.result.current.run(false,true));
  expect(hook.result.current.draft.until).toBe("10");
  expect(hook.result.current.session).toMatchObject({ offset:0, until:"10", result:{ checkpoint:first.checkpoint } });
  expect(send).toHaveBeenCalledTimes(2);
  expect(JSON.parse(send.mock.calls[1][1].body)).toMatchObject({ until_ns:"10", max_events:1, resume:checkpoint });
});

it("does not publish an empty intermediate result or send the follow-up step after Stop", async () => {
  const hook = renderHook(useSession);
  const send = vi.fn().mockImplementation(() => {
    hook.result.current.stop();
    return Response.json(empty);
  });
  vi.stubGlobal("fetch",send);
  act(() => hook.result.current.change(draft));
  await act(async () => hook.result.current.run(false,true));
  expect(send).toHaveBeenCalledOnce();
  expect(hook.result.current.session).toBeUndefined();
  expect(hook.result.current.draft.until).toBe("1");
});

it("does not extend a normal run over an intentionally short horizon", async () => {
  const send = vi.fn().mockResolvedValueOnce(Response.json(empty));
  vi.stubGlobal("fetch",send);
  const hook = renderHook(useSession);
  act(() => hook.result.current.change(draft));
  await act(async () => hook.result.current.run());
  expect(send).toHaveBeenCalledOnce();
  expect(hook.result.current.session?.result.checkpoint.events).toBe(0);
});
