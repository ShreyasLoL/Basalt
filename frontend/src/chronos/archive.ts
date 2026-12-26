import { checkedJson, readFile } from "./files";
import type { Checkpoint, Plan } from "./model";
import { buildPlan, edit, ns } from "./plan";

export interface Entry {
  version: 1;
  name: string;
  saved: number;
  until: string;
  plan?: Plan;
  checkpoint?: Checkpoint;
  parent?: string;
}
export interface Row { key: string; raw: string; bytes: number; entry?: Entry }
export const prefix = "basalt.nexus.v1.";
export const draftKey = prefix + "draft";
export const recentPrefix = prefix + "run.";
export const namedPrefix = prefix + "saved.";
export const digest = /^[a-f0-9]{64}$/;

export function parseEntry(raw: string): Entry {
  if (raw.length > 72000) throw new Error("Oversized project.");
  const entry = checkedJson(raw,72000) as unknown as Entry;
  if (entry.version !== 1 || typeof entry.name !== "string" || !entry.name.trim() || entry.name.length > 96 ||
      !Number.isSafeInteger(entry.saved) || typeof entry.until !== "string" ||
      (entry.parent !== undefined && (typeof entry.parent !== "string" || !digest.test(entry.parent))) ||
      !!entry.plan === !!entry.checkpoint) throw new Error("Invalid local project.");
  ns(entry.until, "Saved horizon");
  const file = readFile(JSON.stringify(entry.plan || entry.checkpoint));
  if ("plan" in file) {
    if (!entry.plan || entry.until !== file.plan.until_ns) throw new Error("Invalid plan.");
    buildPlan(edit(file.plan));
  } else {
    const cp = file.checkpoint;
    if (!entry.checkpoint || !digest.test(cp.sha256) || !Number.isInteger(cp.events) || cp.events < 0 || cp.events > 100000 ||
        BigInt(ns(cp.time_ns, "Checkpoint")) > BigInt(entry.until)) throw new Error("Invalid checkpoint.");
  }
  return entry;
}

export function findRows(rows: Row[], query: string) {
  const terms = query.trim().toLowerCase().split(/\s+/);
  return rows.filter(({ entry: e }) => {
    const config = (e?.checkpoint ?? e?.plan)?.config;
    const haystack = [e?.name, config?.scenario, config?.population, e?.checkpoint?.sha256, e?.parent,
      e?.checkpoint ? "checkpoint" : e?.plan ? "plan" : "unreadable"].join(" ").toLowerCase();
    return terms.every(word => haystack.includes(word));
  });
}
