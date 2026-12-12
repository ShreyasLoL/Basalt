export const SANDBOX_CHANGED = "basalt:sandbox-changed";
export const SANDBOX_INSTANCE_CHANGED = "basalt:sandbox-instance-changed";
export const SANDBOX_STATUS_CHANGED = "basalt:sandbox-status-changed";
export const SANDBOX_STATUS_UNAVAILABLE = "basalt:sandbox-status-unavailable";
export type SandboxStatusChange = { scope: string; revision: number; pacing?: string; clock: "RUNNING" | "PAUSED" };
export const validSandboxInstance = (value: unknown): value is string | undefined => value === undefined || (typeof value === "string" && /^[0-9a-f]{32}$/.test(value));
export const validSandboxRoute = (worldId: unknown, routeId: unknown): boolean => {
  if (typeof worldId !== "string" || !worldId) return false;
  if (routeId === undefined) return /^[A-Za-z0-9_-]+$/.test(worldId);
  return typeof routeId === "string" && /^[A-Za-z0-9_-]{1,128}$/.test(routeId);
};
export const sandboxScope = (worldId: string, instanceId?: string) => `${worldId}:${instanceId ?? "legacy"}`;
export const sandboxHeaders = (instanceId?: string): Record<string, string> => instanceId ? { "X-Basalt-Instance": instanceId } : {};
export const validPacingGeneration = (value: unknown): value is string | undefined => value === undefined || (typeof value === "string" && /^(0|[1-9]\d{0,19})$/.test(value) && BigInt(value) <= 18446744073709551615n);
