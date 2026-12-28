import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { connectWebSocket, fetchOptional, getDashboardSnapshot } from "./api";

class FakeWebSocket extends EventTarget {
  static instances: FakeWebSocket[] = [];
  readonly sent: string[] = [];

  constructor(readonly address: string) {
    super();
    FakeWebSocket.instances.push(this);
  }

  send(value: string) { this.sent.push(value); }
  close() { this.dispatchEvent(new Event("close")); }
  open() { this.dispatchEvent(new Event("open")); }
  message(value: Record<string, unknown>) {
    this.dispatchEvent(new MessageEvent("message", { data: JSON.stringify(value) }));
  }
}

describe("WebSocket v1 stream client", () => {
  beforeEach(() => {
    FakeWebSocket.instances = [];
    vi.useFakeTimers();
    vi.stubGlobal("WebSocket", FakeWebSocket);
    vi.stubGlobal("crypto", { randomUUID: () => "request-id" });
  });

  afterEach(() => {
    vi.useRealTimers();
    vi.unstubAllGlobals();
  });

  it("resumes from the last event, coalesces quotes, preserves executions, and reconnects", async () => {
    const lastSequence = { value: 42 };
    const onFrames = vi.fn((frames: Record<string, unknown>[]) => {
      lastSequence.value = Math.max(lastSequence.value, ...frames.map((frame) => Number(frame.event_seq ?? 0)));
    });
    const onStatus = vi.fn();
    const onGap = vi.fn();
    const dispose = connectWebSocket(onFrames, onStatus, () => lastSequence.value, onGap);
    const first = FakeWebSocket.instances[0];

    expect(first.address).toBe("ws://localhost:3000/api/v1/stream");
    first.open();
    expect(JSON.parse(first.sent[0])).toMatchObject({ type: "subscribe", last_event_seq: 42 });
    first.message({ schema_version: 1, type: "quote", event_seq: 43, instrument_id: 1, payload: { last_price_micro: 100 } });
    first.message({ schema_version: 1, type: "quote", event_seq: 44, instrument_id: 1, payload: { last_price_micro: 101 } });
    first.message({ schema_version: 1, type: "quote", event_seq: 43, instrument_id: 1, payload: { last_price_micro: 100 } });
    first.message({ schema_version: 1, type: "execution", event_seq: 45, instrument_id: 1, payload: { quantity: 2 } });
    await vi.advanceTimersByTimeAsync(50);

    const firstBatch = onFrames.mock.calls[0][0];
    expect(firstBatch).toHaveLength(2);
    expect(firstBatch.find((frame) => frame.type === "quote")).toMatchObject({ event_seq: 44 });
    expect(firstBatch.find((frame) => frame.type === "execution")).toMatchObject({ event_seq: 45 });
    first.message({ schema_version: 1, type: "replay_gap", event_seq: 46, payload: { latest_event_seq: 46 } });
    await vi.advanceTimersByTimeAsync(50);
    expect(onGap).toHaveBeenCalledOnce();

    first.close();
    await vi.advanceTimersByTimeAsync(250);
    const second = FakeWebSocket.instances[1];
    expect(second).toBeDefined();
    second.open();
    expect(JSON.parse(second.sent[0])).toMatchObject({ type: "subscribe", last_event_seq: 46 });
    expect(onStatus).toHaveBeenCalledWith(true);
    expect(onGap).toHaveBeenCalledTimes(2);
    dispose();
    onFrames.mockClear();
    second.message({ schema_version: 1, type: "quote", event_seq: 47, instrument_id: 1 });
    await vi.advanceTimersByTimeAsync(1000);
    expect(onFrames).not.toHaveBeenCalled();
    expect(FakeWebSocket.instances).toHaveLength(2);
  });
});

function marketRow(instrumentId: string) {
  return { instrumentId, symbol: "SIM" + instrumentId, exchange: "SIM", priceUnit: "MICRO_INR", quality: "OK" };
}

it.each(["health", "watch", "snapshot"])("keeps a failing %s request out of the independent legacy book", async stage => {
  const fetcher = vi.fn(async (url: string) => {
    if (url.endsWith("/health") && stage !== "health") return Response.json({ state: "OK" });
    if (url.endsWith("/watch") && stage === "snapshot") return Response.json({ instruments: [marketRow("1")] });
    return Response.json({ message: "Market data unavailable" }, { status: 503 });
  });
  vi.stubGlobal("fetch", fetcher);
  try {
    await expect(getDashboardSnapshot()).rejects.toThrow("Market data unavailable");
    expect(fetcher.mock.calls.some(([url]) => url.startsWith("/api/state"))).toBe(false);
  } finally {
    vi.unstubAllGlobals();
  }
});

it.each([
  { book: { instrumentId: "2" } },
  { book: { priceUnit: "TICKS" } },
  { book: { asks: null } },
  { book: { restingOrders: [{ side: "BUY", id: 0 }] } },
  { trades: [{ instrumentId: "2", priceUnit: "MICRO_INR", aggressorSide: "BUY" }] },
  { activity: [null] },
])("rejects inconsistent or unusable instrument data %j", async patch => {
  const book = { instrumentId: "1", priceUnit: "MICRO_INR", bids: [], asks: [], restingOrders: [] };
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json({ state: "OK" }))
    .mockResolvedValueOnce(Response.json({ instruments: [marketRow("1")] }))
    .mockResolvedValueOnce(Response.json({ trades: [], activity: [], ...patch, book: { ...book, ...patch.book } }));
  vi.stubGlobal("fetch", fetcher);
  try {
    await expect(getDashboardSnapshot()).rejects.toThrow(/instrument snapshot/i);
    expect(fetcher).toHaveBeenCalledTimes(3);
  } finally {
    vi.unstubAllGlobals();
  }
});

it.each([
  [{}, ["1m"]],
  [{ historical_bars_available: false, historical_bar_intervals: ["1s"] }, []],
  [{ historical_bars_available: true, historical_bar_intervals: ["1m", "1s", "1s", "5h"] }, ["1s", "1m"]],
  [{ historical_bar_intervals: "1s" }, []],
] as const)("negotiates chart intervals from gateway health (%#)", async (health, expected) => {
  vi.stubGlobal("fetch", async (url: string) => Response.json(url.endsWith("/health")
    ? { state: "OK", ...health } : { instruments: [] }));
  try {
    expect((await getDashboardSnapshot()).health?.historicalBarIntervals).toEqual(expected);
  } finally { vi.unstubAllGlobals(); }
});

it("loads depth and fills for the selected instrument", async () => {
  const fetch = vi.fn(async (url: string) => {
    const body = url.endsWith("/health") ? { state: "OK" }
      : url.endsWith("/watch") ? { instruments: [marketRow("1"), marketRow("2")] }
      : { book: { instrumentId: "2", priceUnit: "MICRO_INR", bids: [], asks: [], restingOrders: [] }, trades: [], activity: [] };
    return new Response(JSON.stringify(body));
  });
  vi.stubGlobal("fetch", fetch);
  try {
    const snapshot = await getDashboardSnapshot({ instrumentId: "2" });
    expect(snapshot.data.selectedInstrumentId).toBe("2");
    expect(fetch.mock.calls.map(([url]) => url)).toContain("/api/v1/instruments/2/snapshot?depth=20");
  } finally {
    vi.unstubAllGlobals();
  }
});

it("distinguishes empty acknowledgments from unreadable and rejected commands", async () => {
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(new Response(null, { status: 204 }))
    .mockResolvedValueOnce(new Response("<html>Gateway unavailable</html>"))
    .mockResolvedValueOnce(Response.json({ accepted: false, message: "Session is closed" })));
  try {
    const command = () => fetchOptional("/api/v1/replay/session/commands", { method: "POST" });
    await expect(command()).resolves.toBeUndefined();
    await expect(command()).rejects.toThrow("unreadable response");
    await expect(command()).rejects.toThrow("Session is closed");
  } finally {
    vi.unstubAllGlobals();
  }
});

it("treats lowercase mutation methods with accepted=false as rejected", async () => {
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(Response.json({ accepted: false, message: "Rejected lowercase" })));
  try {
    await expect(fetchOptional("/api/v1/replay/session/commands", { method: "post" })).rejects.toThrow("Rejected lowercase");
  } finally {
    vi.unstubAllGlobals();
  }
});

it("closes cleanly when WebSocket send throws during subscribe", () => {
  class ThrowingSocket extends FakeWebSocket {
    override send() { throw new Error("socket closed"); }
  }
  FakeWebSocket.instances = [];
  vi.useFakeTimers();
  vi.stubGlobal("WebSocket", ThrowingSocket);
  vi.stubGlobal("crypto", { randomUUID: () => "request-id" });
  const onStatus = vi.fn();
  const dispose = connectWebSocket(vi.fn(), onStatus, () => 0, vi.fn());
  try {
    const socket = FakeWebSocket.instances.at(-1)!;
    expect(() => socket.open()).not.toThrow();
    expect(onStatus).toHaveBeenCalledWith(false);
  } finally {
    dispose();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  }
});

it.each([[null], [marketRow("1"), marketRow("1")], [{ ...marketRow("2"), quality: {} }]])(
  "rejects invalid or ambiguous market rows before selecting a book", async (...instruments) => {
    const fetcher = vi.fn().mockResolvedValueOnce(Response.json({ state: "OK" }))
      .mockResolvedValueOnce(Response.json({ instruments }));
    vi.stubGlobal("fetch", fetcher);
    try {
      await expect(getDashboardSnapshot()).rejects.toThrow(/market watch payload/i);
      expect(fetcher).toHaveBeenCalledTimes(2);
    } finally {
      vi.unstubAllGlobals();
    }
  },
);

it("preserves caller-supplied Idempotency-Key and rejects a malformed watch payload", async () => {
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json({ ok: true }))
    .mockResolvedValueOnce(Response.json({ state: "OK" }))
    .mockResolvedValueOnce(Response.json({ instruments: null }));
  vi.stubGlobal("fetch", fetcher);
  vi.stubGlobal("crypto", { randomUUID: () => "generated-id" });
  try {
    await fetchOptional("/api/v1/orders", { method: "POST", headers: { "Idempotency-Key": "caller-key" } });
    const sentHeaders = new Headers(fetcher.mock.calls[0][1].headers);
    expect(sentHeaders.get("Idempotency-Key")).toBe("caller-key");
    expect(sentHeaders.get("X-Request-ID")).toBe("generated-id");
    await expect(getDashboardSnapshot()).rejects.toThrow(/market watch payload/i);
  } finally {
    vi.unstubAllGlobals();
  }
});

it("does not drop unsequenced quotes behind sequenced quotes in a WS batch", async () => {
  FakeWebSocket.instances = [];
  vi.useFakeTimers();
  vi.stubGlobal("WebSocket", FakeWebSocket);
  vi.stubGlobal("crypto", { randomUUID: () => "request-id" });
  const onFrames = vi.fn();
  const dispose = connectWebSocket(onFrames, vi.fn(), () => 0, vi.fn());
  try {
    const socket = FakeWebSocket.instances[0];
    socket.open();
    socket.message({ schema_version: 1, type: "quote", event_seq: 10, instrument_id: 1, payload: { last_price_micro: 100 } });
    socket.message({ schema_version: 1, type: "quote", instrument_id: 1, payload: { last_price_micro: 200 } });
    await vi.advanceTimersByTimeAsync(50);
    expect(onFrames).toHaveBeenCalledTimes(1);
    expect(onFrames.mock.calls[0][0][0]).toMatchObject({ payload: { last_price_micro: 200 } });
  } finally {
    dispose();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  }
});

it("orders sequenced frames strictly even when an unsequenced frame sits between them", async () => {
  FakeWebSocket.instances = [];
  vi.useFakeTimers();
  vi.stubGlobal("WebSocket", FakeWebSocket);
  vi.stubGlobal("crypto", { randomUUID: () => "request-id" });
  const onFrames = vi.fn();
  const dispose = connectWebSocket(onFrames, vi.fn(), () => 0, vi.fn());
  try {
    const socket = FakeWebSocket.instances[0];
    socket.open();
    socket.message({ schema_version: 1, type: "execution", event_seq: 2, instrument_id: 1, payload: { execution_id: 2 } });
    socket.message({ schema_version: 1, type: "heartbeat", payload: {} });
    socket.message({ schema_version: 1, type: "execution", event_seq: 1, instrument_id: 1, payload: { execution_id: 1 } });
    await vi.advanceTimersByTimeAsync(50);
    expect(onFrames).toHaveBeenCalledTimes(1);
    const seqs = onFrames.mock.calls[0][0].map((frame: Record<string, unknown>) => frame.event_seq ?? null);
    expect(seqs).toEqual([1, 2, null]);
  } finally {
    dispose();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  }
});
