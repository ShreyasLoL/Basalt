export type SandboxAmount = number | string;

export function validSandboxAmount(value: unknown, maximum = 18_446_744_073_709_551_615n): value is SandboxAmount {
  if (typeof value === "number") return Number.isSafeInteger(value) && value >= 0 && BigInt(value) <= maximum;
  return typeof value === "string" && /^(0|[1-9]\d{0,19})$/.test(value) && BigInt(value) <= maximum;
}

export const maxSandboxCash = 9_223_372_036_854_775_807n;
export function validSandboxId(value: unknown): value is SandboxAmount {
  return validSandboxAmount(value) && BigInt(value) > 0n;
}
export const validSandboxOrderId = validSandboxId;
export function sandboxWireId(value: string): SandboxAmount {
  return BigInt(value) <= BigInt(Number.MAX_SAFE_INTEGER) ? Number(value) : value;
}
