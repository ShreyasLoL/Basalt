import { isCheckpoint, isNanoseconds } from "./checkpoint";
import type { Checkpoint, Plan } from "./model";

export function download(name: string, value: unknown) {
  saveFile(name + ".json", new Blob([JSON.stringify(value)], { type: "application/json" }));
}

// Salvage malformed JSON as plain text. Re-serializing would add quotes and
// escapes and could hide the original problem (for example, duplicate keys).
export function downloadUnreadable(raw: string) {
  saveFile("unreadable-save.txt", new Blob([raw], { type: "text/plain;charset=utf-8" }));
}

function saveFile(filename: string, blob: Blob) {
  const link = document.createElement("a");
  const url = URL.createObjectURL(blob);
  link.href = url;
  link.download = "chronos-" + filename;
  document.body.appendChild(link);
  try { link.click(); } finally {
    link.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
  }
}

// JSON.parse would silently round large numbers and collapse repeated keys.
// Validate tokens before sending the original values to the native decoder.
const fail = () => new Error("Choose an original Chronos 1 plan or checkpoint with integer fields and unique keys.");
export function checkedJson(text: string, limit: number): Record<string,unknown> {
  if (text.length > limit) throw fail();
  const depth: Set<string>[] = [];
  try {
    for (const token of text.matchAll(/"(?:\\.|[^"\\])*"|[{}\[\]]|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?/g)) {
      const v = token[0];
      if (v === "{" || v === "[") {
        if (depth.length >= 24) throw fail();
        depth.push(new Set());
      } else if (v === "}" || v === "]") depth.pop();
      else if (v.startsWith('"')) {
        const end = token.index + v.length;
        if (text.slice(end).trimStart().startsWith(":")) {
          const keys = depth.at(-1);
          const key: string = JSON.parse(v);
          if (!keys || keys.has(key)) throw fail();
          keys.add(key);
        }
      } else if (!/^\d+$/.test(v) || !Number.isSafeInteger(Number(v))) throw fail();
    }
  } catch {
    throw fail();
  }
  let data: Record<string, unknown>;
  try {
    data = JSON.parse(text) as Record<string, unknown>;
  } catch {
    throw fail();
  }
  if (!data || typeof data !== "object" || Array.isArray(data)) throw fail();
  return data;
}

export function readFile(text: string): { plan: Plan } | { checkpoint: Checkpoint } {
  const data = checkedJson(text,65536);
  if (data.schema !== 1 ||
      !data.config || typeof data.config !== "object" || Array.isArray(data.config)) throw fail();
  if (isCheckpoint(data)) return { checkpoint: data };
  if ("version" in data.config && data.config.version === 1 && isNanoseconds(data.until_ns) && Object.keys(data).every(k =>
    ["schema","until_ns","config","max_events","trace_limit"].includes(k))) return { plan: data as unknown as Plan };
  throw fail();
}
