import type { Checkpoint, Plan } from "./model";

export function download(name: string, value: unknown) {
  const link = document.createElement("a");
  const url = URL.createObjectURL(new Blob([JSON.stringify(value)], { type: "application/json" }));
  link.href = url;
  link.download = "chronos-" + name + ".json";
  document.body.appendChild(link);
  try { link.click(); } finally {
    link.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
  }
}

// JSON.parse would silently round large numbers and collapse repeated keys.
// Validate tokens before sending the original values to the native decoder.
export function readFile(text: string): { plan: Plan } | { checkpoint: Checkpoint } {
  const fail = () => new Error("Choose an original Chronos 1 plan or checkpoint with integer fields and unique keys.");
  if (text.length > 65536) throw fail();
  const depth: Set<string>[] = [];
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
  const data = JSON.parse(text);
  if (data?.schema !== 1 || !data.config || typeof data.config !== "object") throw fail();
  if (typeof data.sha256 === "string" && typeof data.time_ns === "string") return { checkpoint: data };
  if (typeof data.until_ns === "string" && Object.keys(data).every(k =>
    ["schema","until_ns","config","max_events","trace_limit"].includes(k))) return { plan: data };
  throw fail();
}
