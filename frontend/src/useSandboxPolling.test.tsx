import { render } from "@testing-library/react";
import { afterEach, describe, expect, it, vi } from "vitest";
import { useSandboxPolling } from "./useSandboxPolling";

function Poller({ read }: { read: (signal: AbortSignal) => Promise<void> }) {
  useSandboxPolling(read, true);
  return null;
}

describe("useSandboxPolling", () => {
  afterEach(() => {
    vi.useRealTimers();
    vi.restoreAllMocks();
  });

  it("swallows rejected poll reads without throwing unhandled rejections and keeps polling", async () => {
    vi.useFakeTimers();
    const read = vi.fn(async () => {
      throw new Error("transient network error");
    });
    const unhandled = vi.fn();
    window.addEventListener("unhandledrejection", unhandled);
    try {
      const { unmount } = render(<Poller read={read} />);
      await vi.advanceTimersByTimeAsync(1000);
      await vi.advanceTimersByTimeAsync(1000);
      expect(read).toHaveBeenCalledTimes(2);
      expect(unhandled).not.toHaveBeenCalled();
      unmount();
    } finally {
      window.removeEventListener("unhandledrejection", unhandled);
    }
  });
});
