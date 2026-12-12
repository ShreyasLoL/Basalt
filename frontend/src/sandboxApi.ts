import { ApiError, fetchOptional } from "./api";
import { SANDBOX_CHANGED, SANDBOX_INSTANCE_CHANGED, sandboxHeaders } from "./sandboxSignals";

export function isTransientSandboxReadError(error: unknown): boolean {
  return error instanceof TypeError || (error instanceof ApiError && (error.status === 408 || error.status >= 500));
}

// A mismatch is a discovery signal, never a reason to replay a mutation.
export async function fetchSandbox<T>(path: string, instanceId: string | undefined, init: RequestInit = {}): Promise<T> {
  const headers = new Headers(init.headers);
  for (const [name, value] of Object.entries(sandboxHeaders(instanceId))) headers.set(name, value);
  try {
    return await fetchOptional<T>(path, { ...init, headers });
  } catch (error) {
    if (init.signal?.aborted) throw error;
    if (error instanceof ApiError && error.code === "SANDBOX_INSTANCE_CHANGED") {
      window.dispatchEvent(new CustomEvent(SANDBOX_INSTANCE_CHANGED, { detail: instanceId }));
      window.dispatchEvent(new CustomEvent(SANDBOX_CHANGED, { detail: { instanceMismatch: instanceId } }));
    } else if (error instanceof ApiError && error.code === "SANDBOX_STORAGE_UNCERTAIN") {
      window.dispatchEvent(new Event(SANDBOX_CHANGED));
    }
    throw error;
  }
}
