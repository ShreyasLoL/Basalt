import { checkpointFixture } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { draftKey, findRows, namedPrefix, recentPrefix, type Entry } from "./archive";
import { listEntries, removeEntry, saveEntry } from "./shelf";
import { buildPlan, preset } from "./plan";
import { recover } from "./recover";

const plan = buildPlan(preset("race"));
const draft: Entry = { version: 1, name: "Reference", saved: 1, until: plan.until_ns, plan };
afterEach(() => { localStorage.clear(); vi.unstubAllGlobals(); });

function run(digit: string, saved = 1): Entry {
  const checkpoint = checkpointFixture({ config: plan.config, sha256: digit.repeat(64), time_ns: "1", events: 1 });
  return { ...draft, plan: undefined, checkpoint, saved };
}

it.each([
  { saved: 8_640_000_000_000_001 },
  { checkpoint: null },
  { parent: "a".repeat(64) },
])("keeps invalid draft metadata available only for recovery %#", patch => {
  const raw = JSON.stringify({ ...draft, ...patch });
  localStorage.setItem(draftKey, raw);
  expect(listEntries(localStorage)[0].entry).toBeUndefined();
  expect(() => saveEntry(localStorage, draftKey, draft)).toThrow();
  expect(localStorage.getItem(draftKey)).toBe(raw);
});

it("preserves unreadable drafts for explicit removal before autosaving", () => {
  localStorage.setItem(draftKey, "damaged");
  expect(() => saveEntry(localStorage, draftKey, draft)).toThrow();
  expect(localStorage.getItem(draftKey)).toBe("damaged");
  removeEntry(localStorage, listEntries(localStorage)[0]);
  saveEntry(localStorage, draftKey, draft);
  expect(listEntries(localStorage)[0].entry).toEqual(draft);
});

it("allows a horizon change but protects a different replay state under the same digest", () => {
  const first = run("b");
  const key = recentPrefix + first.checkpoint!.sha256;
  saveEntry(localStorage, key, first);
  const extended = { ...first, saved: 2, until: "2000" };
  saveEntry(localStorage, key, extended);
  const conflict = { ...extended, saved: 3, checkpoint: { ...first.checkpoint!, busy: 1 } };
  expect(() => saveEntry(localStorage, key, conflict)).toThrow(/previous local run was preserved/i);
  expect(localStorage.getItem(key)).toBe(JSON.stringify(extended));
});

it("does not overwrite or rotate a checkpoint stored under the wrong digest", () => {
  const key = recentPrefix + "a".repeat(64);
  const raw = JSON.stringify(run("b"));
  localStorage.setItem(key, raw);
  expect(listEntries(localStorage)[0].entry).toBeUndefined();
  expect(() => saveEntry(localStorage, key, run("a"))).toThrow();
  for (let i = 0; i < 12; i++) {
    const digit = (i + 1).toString(16).padStart(2, "0");
    const next = run("0", i + 2);
    const digest = digit.repeat(32);
    next.checkpoint!.sha256 = digest;
    saveEntry(localStorage, recentPrefix + digest, next);
  }
  expect(localStorage.getItem(key)).toBe(raw);
});

it("rechecks eviction candidates if another tab replaces a run during rotation", () => {
  for (let i = 0; i < 12; i++) {
    const entry = run(i.toString(16), i + 1);
    saveEntry(localStorage, recentPrefix + entry.checkpoint!.sha256, entry);
  }
  const oldest = recentPrefix + "0".repeat(64);
  const replacement = JSON.stringify(run("0", 99));
  const store: Storage = {
    get length() { return localStorage.length; },
    key: index => localStorage.key(index),
    setItem: (key, value) => localStorage.setItem(key, value),
    removeItem: key => localStorage.removeItem(key),
    clear: () => localStorage.clear(),
    getItem(key) {
      const raw = localStorage.getItem(key);
      if (key === oldest) localStorage.setItem(key, replacement);
      return raw;
    },
  };
  saveEntry(store, recentPrefix + "f".repeat(64), run("f", 13));
  expect(localStorage.getItem(oldest)).toBe(replacement);
});

it("keeps automatic checkpoints out of the draft slot and plans out of run slots", () => {
  expect(() => saveEntry(localStorage, draftKey, run("a"))).toThrow();
  const key = recentPrefix + "b".repeat(64);
  localStorage.setItem(key, JSON.stringify(draft));
  expect(listEntries(localStorage)[0].entry).toBeUndefined();
});

it("refuses collisions between named saves", () => {
  const key = namedPrefix + "shared";
  saveEntry(localStorage, key, draft);
  expect(() => saveEntry(localStorage, key, run("b"))).toThrow();
  expect(listEntries(localStorage)[0].entry).toEqual(draft);
});

it("rotates automatic runs while preserving drafts, bookmarks, unreadable data and other workspaces", () => {
  localStorage.setItem("other", "user data");
  localStorage.setItem(namedPrefix + "broken", "!");
  saveEntry(localStorage, draftKey, draft);
  saveEntry(localStorage, namedPrefix + "1", draft);
  for (let i = 0; i < 16; i++) {
    const sha256 = i.toString(16).repeat(64);
    const checkpoint = checkpointFixture({ config: plan.config, sha256, time_ns: "1", events: i });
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
    const checkpoint = checkpointFixture({ config: plan.config, sha256, time_ns: "1", events: 12 });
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
  const checkpoint = checkpointFixture({ config: plan.config, events: 8 });
  vi.stubGlobal("fetch", vi.fn().mockResolvedValue(Response.json({
    schema: 1, checkpoint, status: "horizon", summary: {}, trace: [], observed: { waiting: {} },
    inspection: { next_ns: null, actors: [{}], fills: [], markets: [], orders: [] },
  })));
  await expect(recover({ ...draft, plan: undefined, checkpoint: { ...checkpoint, sha256: "b".repeat(64) } },
    new AbortController().signal)).rejects.toThrow(/diverged/);
});
