import type { Config } from "./model";

export interface SettingDiff { path: string; before: string; after: string }

function describe(value: unknown) {
  return value === undefined ? "Absent" : typeof value === "string" ? value : JSON.stringify(value);
}

// Compare by path so a single changed rule remains visible in a long list.
// Arrays keep their original order because instruction order can affect scheduling.
export function settingsDiff(before: Config, after: Config): SettingDiff[] {
  const changes: SettingDiff[] = [];
  function visit(path: string, left: unknown, right: unknown) {
    if (left === right) return;
    if (Array.isArray(left) && Array.isArray(right)) {
      for (let i = 0; i < Math.max(left.length, right.length); ++i)
        visit(path + "[" + i + "]", left[i], right[i]);
    } else if (left && right && typeof left === "object" && typeof right === "object" &&
        !Array.isArray(left) && !Array.isArray(right)) {
      const a = left as Record<string, unknown>, b = right as Record<string, unknown>;
      for (const field of [...new Set([...Object.keys(a), ...Object.keys(b)])].sort())
        visit(path ? path + "." + field : field, a[field], b[field]);
    } else {
      changes.push({ path, before:describe(left), after:describe(right) });
    }
  }
  visit("", before, after);
  return changes;
}
