export const SANDBOX_CHANGED = "basalt:sandbox-changed";
export const validSandboxInstance = (value: unknown): value is string | undefined => value === undefined || (typeof value === "string" && /^[0-9a-f]{32}$/.test(value));
export const sandboxScope = (worldId: string, instanceId?: string) => `${worldId}:${instanceId ?? "legacy"}`;
export const sandboxHeaders = (instanceId?: string): Record<string, string> => instanceId ? { "X-Basalt-Instance": instanceId } : {};
