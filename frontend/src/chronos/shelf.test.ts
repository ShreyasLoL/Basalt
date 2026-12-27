import { afterEach, expect, it, vi } from "vitest";
import { draftKey, findRows, namedPrefix, recentPrefix, type Entry } from "./archive";
import { listEntries, removeEntry, saveEntry } from "./shelf";
import { buildPlan, preset } from "./plan";
import { recover } from "./recover";
import type { Checkpoint } from "./model";

const plan = buildPlan(preset("race"));
const draft: Entry = { version: 1, name: "Reference", saved: 1, until: plan.until_ns, plan };
afterEach(() => { localStorage.clear(); vi.unstubAllGlobals(); });

it("rotates automatic runs while preserving drafts, bookmarks, unreadable data and other workspaces", () => {
  localStorage.setItem("other", "user data");
  localStorage.setItem(namedPrefix + "broken", "!");
  saveEntry(localStorage, draftKey, draft);
  saveEntry(localStorage, namedPrefix + "1", draft);
  for (let i = 0; i < 16; i++) {
    const sha256 = i.toString(16).repeat(64);
    const checkpoint = { schema: 1, config: plan.config, sha256, time_ns: "1", events: i } as unknown as Checkpoint;
    saveEntry(localStorage, recentPrefix + sha256, { ...draft, plan: undefined, checkpoint, saved: i });
  }
  const rows = listEntries(localStorage);
  expect(rows).toHaveLength(15);
  expect(findRows(rows, "reference 36 plan")).toHaveLength(2);
  expect(findRows(rows, "checkpoint 0000")).toHaveLength(0);
  expect(findRows(rows, "unreadable")).toHaveLength(1);
  expect(localStorage.getItem("other")).toBe("user data");
});

it("rejects stale deletes and refuses invalid drafts without destroying recovery data", () => {
  saveEntry(localStorage, draftKey, draft);
  const row = listEntries(localStorage)[0];
  saveEntry(localStorage, draftKey, { ...draft, saved: 2 });
  expect(() => removeEntry(localStorage, row)).toThrow();
  expect(() => saveEntry(localStorage, draftKey, { ...draft, until: "-2" })).toThrow();
  expect(listEntries(localStorage)[0].entry?.saved).toBe(2);
});

it("refreshes recency and clears obsolete fork metadata when revisiting an automatic save", () => {
  function capture(digit:string,saved:number,parent?:string) {
    const sha256 = digit.repeat(64);
    const checkpoint = { schema:1,config:plan.config,sha256,time_ns:"1",events:12 } as unknown as Checkpoint;
    saveEntry(localStorage,recentPrefix+sha256,{ ...draft,plan:undefined,checkpoint,saved,parent,
      name:parent ? "Original future" : "Reopened run" });
  }
  capture("0",1,"d".repeat(64));
  for (let i=1; i<12; i++) capture(i.toString(16),i+1);
  capture("0",13);
  const latest = listEntries(localStorage)[0].entry;
  expect(latest?.name).toBe("Reopened run");
  expect(latest?.saved).toBe(13);
  expect(latest?.parent).toBeUndefined();
  capture("c",14);
  const remaining = listEntries(localStorage).map(r => r.entry?.checkpoint?.sha256);
  expect(remaining).toHaveLength(12);
  expect(remaining).toContain("0".repeat(64));
  expect(remaining).not.toContain("1".repeat(64));
});

it("reuses unchanged bookmarks and invalidates replacements and deletions", () => {
  saveEntry(localStorage, namedPrefix + "1", draft);
  const first = listEntries(localStorage);
  saveEntry(localStorage, draftKey, { ...draft, saved: 2 });
  const second = listEntries(localStorage, first);
  expect(second[1]).toBe(first[0]);
  localStorage.setItem(namedPrefix + "1", "damaged");
  localStorage.removeItem(draftKey);
  const third = listEntries(localStorage, second);
  expect(third).toHaveLength(1);
  expect(third[0].entry).toBeUndefined();
  expect(third[0].raw).toBe("damaged");
});

it("fails closed on a different replay digest", async () => {
  const checkpoint = { config: plan.config, sha256: "a".repeat(64), events: 8 } as Checkpoint;
  vi.stubGlobal("fetch", vi.fn().mockResolvedValue(Response.json({
    schema: 1, checkpoint, status: "horizon", summary: {}, trace: [], observed: { waiting: {} },
    inspection: { actors: [{}], fills: [], markets: [], orders: [] },
  })));
  await expect(recover({ ...draft, plan: undefined, checkpoint: { ...checkpoint, sha256: "b".repeat(64) } },
    new AbortController().signal)).rejects.toThrow(/diverged/);
});
