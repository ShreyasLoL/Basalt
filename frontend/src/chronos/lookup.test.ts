import { checkpointFixture } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { lookupEvents, validId } from "./lookup";
import type { Session } from "./useSession";

const checkpoint = checkpointFixture();
const session = { until:"1000", result:{ checkpoint } } as Session;
const query = { by:"event", id:"17", after:0 } as const;
const signal = new AbortController().signal;
function reply(event:number,revision:number,digest=checkpoint.sha256) {
  return Response.json({ schema:1, status:"horizon", summary:{}, trace:[], observed:{ waiting:{} },
    checkpoint:{ ...checkpoint, sha256:digest }, inspection: { next_ns: null, actors:[{}], fills:[], markets:[], orders:[],
      lookup:{ ...query,count:1,hits:[{ event,revision }] } } });
}
afterEach(() => vi.unstubAllGlobals());

it("validates decimal IDs without rounding automatic orders", () => {
  expect(validId("18446744073709551615")).toBe(true);
  for (const id of ["-1","0","01","1e3","18446744073709551616"]) expect(validId(id)).toBe(false);
});

it("maps scheduled IDs to committed positions with a verified bounded replay", async () => {
  const send = vi.fn().mockResolvedValueOnce(reply(17,16));
  vi.stubGlobal("fetch",send);
  const page = await lookupEvents(session,query,signal);
  expect(page.hits[0].revision).toBe(16);
  expect(JSON.parse(send.mock.calls[0][1].body)).toMatchObject({ max_events:28,trace_limit:0,lookup:query });
});

it("rejects event search when the service cursor differs under the same ID", async () => {
  const changed = await reply(17, 1).json();
  changed.checkpoint.busy = 1;
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(Response.json(changed)));
  await expect(lookupEvents(session, query, signal)).rejects.toThrow(/replay diverged/);
});

it("rejects a different run, another target or a revision past the checkpoint", async () => {
  vi.stubGlobal("fetch",vi.fn().mockResolvedValueOnce(reply(17,16,"b".repeat(64)))
    .mockResolvedValueOnce(reply(18,16)).mockResolvedValueOnce(reply(17,29)));
  for (let i=0; i<3; ++i) await expect(lookupEvents(session,query,signal)).rejects.toThrow();
});
