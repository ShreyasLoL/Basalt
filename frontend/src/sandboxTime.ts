// JSON numbers are accepted only while exact; larger timestamps use decimal strings.
export type SandboxNanoseconds = number | string;
export function validSandboxNanoseconds(value: unknown): value is SandboxNanoseconds {
  if (typeof value === "number") return Number.isSafeInteger(value) && value >= 0;
  return typeof value === "string" && /^(0|[1-9]\d{0,18})$/.test(value) && BigInt(value) <= 9_223_372_036_854_775_807n;
}
export function compactNanoseconds(value: bigint): SandboxNanoseconds {
  return value <= BigInt(Number.MAX_SAFE_INTEGER) ? Number(value) : value.toString();
}
