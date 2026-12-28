const maxBytes = 4 * 1024 * 1024;
const chunkBytes = 16 * 1024;

type Progress = { received: number; complete: boolean };

type ResearchUpload<T extends Progress> = {
  file: File;
  path: string;
  signal: AbortSignal;
  send: <R>(path: string, init: RequestInit) => Promise<R>;
  settings?: Record<string, number>;
  onProgress: (received: number, total: number) => void;
  onComplete: (response: T, hash: string) => void;
};

function hex(bytes: Uint8Array) {
  return Array.from(bytes, byte => byte.toString(16).padStart(2, "0")).join("");
}

// The server accepts sequential 16 KiB chunks. Retain the upload until the
// caller has checked the final response against the requested operation.
export async function uploadResearchFile<T extends Progress>({
  file, path, signal, send, settings, onProgress, onComplete,
}: ResearchUpload<T>) {
  if (file.size === 0 || file.size > maxBytes) {
    throw new Error(settings ? "Choose a nonempty history JSON file no larger than 4 MiB." : "Choose a nonempty JSON file no larger than 4 MiB.");
  }
  if (!globalThis.crypto?.subtle) throw new Error("SHA-256 is unavailable in this browser.");
  signal.throwIfAborted();
  const bytes = new Uint8Array(await file.arrayBuffer());
  signal.throwIfAborted();
  if (bytes.length !== file.size) throw new Error("The selected file changed while being read.");
  const hash = hex(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)));
  signal.throwIfAborted();
  try {
    for (let offset = 0; offset < bytes.length; offset += chunkBytes) {
      signal.throwIfAborted();
      const chunk = bytes.subarray(offset, offset + chunkBytes);
      const response = await send<T>(`${path}/chunk`, {
        method: "POST", signal,
        body: JSON.stringify({ ...settings, sha256: hash, total: bytes.length, offset, hex: hex(chunk) }),
      });
      signal.throwIfAborted();
      const received = offset + chunk.length;
      if (!response || response.received !== received || response.complete !== (received === bytes.length)) {
        throw new Error(settings ? "The server returned an invalid history import response." : "The archive returned an invalid import response.");
      }
      if (response.complete) return onComplete(response, hash);
      onProgress(received, bytes.length);
    }
  } catch (error) {
    // A cancelled request must not also cancel its cleanup request.
    try {
      await send(`${path}/cancel`, { method: "POST", body: JSON.stringify({ sha256: hash }) });
    } catch { /* The bounded transfer also expires on the server. */ }
    throw error;
  }
}
