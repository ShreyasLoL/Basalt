import { useEffect } from "react";

export function useSandboxPolling(read: (signal: AbortSignal) => Promise<void>, enabled = true) {
  useEffect(() => {
    if (!enabled) return;
    let stopped = false;
    let activeRead: AbortController | undefined;
    let timer = window.setTimeout(poll, 1000);

    async function poll() {
      // A slow response gets time to complete without being superseded by the
      // next poll. A stalled connection eventually releases the polling slot.
      const request = new AbortController();
      activeRead = request;
      const timeout = window.setTimeout(() => request.abort(), 10000);
      try {
        await read(request.signal);
      } catch {
        // Callers surface read failures; prevent unhandled rejections between polls.
      } finally {
        activeRead = undefined;
        window.clearTimeout(timeout);
        if (!stopped) timer = window.setTimeout(poll, 1000);
      }
    }

    return () => {
      stopped = true;
      activeRead?.abort();
      window.clearTimeout(timer);
    };
  }, [enabled, read]);
}
