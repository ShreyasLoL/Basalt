import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { EMPTY_DASHBOARD, type MarketRow } from "./types";
import { useWorkstation } from "./store";

const marketRow: MarketRow = {
  instrumentId: "NSE:123",
  symbol: "BASALT",
  exchange: "NSE",
  priceUnit: "MICRO_INR",
  lastPrice: null,
  bidPrice: null,
  askPrice: null,
  spread: null,
  volume: null,
  source: "LIVE_PROVIDER",
  quality: "OK",
  eventTimeNs: null,
  receiveTimeNs: null,
};

describe("bounded WebSocket event store", () => {
  beforeEach(() => useWorkstation.setState(EMPTY_DASHBOARD));

  it("applies typed quote frames to the matching instrument", () => {
    useWorkstation.setState({ marketWatch: [marketRow] });
    useWorkstation.getState().applyStreamFrames([{
      schema_version: 1,
      type: "quote",
      event_seq: 21,
      instrument_id: "NSE:123",
      event_time_ns: 100,
      receive_time_ns: 110,
      source: "LIVE_PROVIDER",
      quality: "STALE",
      payload: { last_price_micro: 1_234_500, bid_micro: 1_234_000, ask_micro: 1_235_000, volume: 12 },
    }]);

    const state = useWorkstation.getState();
    expect(state.marketWatch[0]).toMatchObject({
      lastPrice: 1_234_500,
      bidPrice: 1_234_000,
      askPrice: 1_235_000,
      volume: 12,
      quality: "STALE",
      eventTimeNs: 100,
      receiveTimeNs: 110,
    });
    expect(state.lastEventSeq).toBe(21);
  });

  it("bounds retained stream history and records sequence-gap recovery", () => {
    const frames = Array.from({ length: 600 }, (_, index) => ({
      schema_version: 1,
      type: "heartbeat",
      event_seq: index + 1,
    }));
    useWorkstation.getState().applyStreamFrames(frames);
    useWorkstation.getState().applyStreamFrames([{
      schema_version: 1,
      type: "replay_gap",
      event_seq: 601,
      payload: { latest_event_seq: 601 },
    }]);

    const state = useWorkstation.getState();
    expect(state.streamEvents).toHaveLength(512);
    expect(state.lastEventSeq).toBe(601);
    expect(state.replayGapDetected).toBe(true);
    expect(state.activity.at(-1)?.action).toBe("STREAM_GAP");
  });

  afterEach(() => {
    vi.restoreAllMocks();
    vi.unstubAllGlobals();
  });

  it("rejects another account, duplicate positions and malformed amounts even after a valid snapshot", async () => {
    const position = { instrumentId: "9001", quantity: 3, averageCostMicro: 123, markMicro: null };
    const snapshot = { accountId: "1", cashMicro: 25, positions: [position] };
    let response: unknown = snapshot;
    vi.stubGlobal("fetch", async (url: string) =>
      Response.json(url.endsWith("/portfolio/1") ? response : {}));
    useWorkstation.setState({ mode: "v1", optionalStatus: {} });
    await useWorkstation.getState().refreshOptional(true);
    expect(useWorkstation.getState().portfolio).toMatchObject(snapshot);
    for (const invalid of [
      { accountId: "2" }, { cashMicro: Number.MAX_SAFE_INTEGER + 1 }, { feesMicro: 0.5 },
      { positions: [position, position] }, { positions: [{ ...position, markSource: {} }] },
      { positions: [{ ...position, quantity: 0.5 }] },
    ]) {
      response = { ...snapshot, ...invalid };
      await useWorkstation.getState().refreshOptional(true);
      expect.soft(useWorkstation.getState().portfolio).toBeNull();
      expect.soft(useWorkstation.getState().optionalStatus.portfolio).toBe("unavailable");
    }
  });

  it("discards limits explicitly identifying another paper account", async () => {
    useWorkstation.setState({ mode: "v1", optionalStatus: {} });
    vi.stubGlobal("fetch", async () => Response.json({ accountId: "2", killSwitch: false, limits: [], rejections: [] }));
    await useWorkstation.getState().refreshOptional(true);
    expect(useWorkstation.getState().risk).toBeNull();
    expect(useWorkstation.getState().optionalStatus.risk).toBe("unavailable");
  });

  it("keeps malformed optional resources out of workspace state", async () => {
    useWorkstation.setState({ mode: "v1", optionalStatus: {} });
    vi.stubGlobal("fetch", async () => Response.json({ schema_version: 1 }));
    await useWorkstation.getState().refreshOptional(true);
    const state = useWorkstation.getState();
    expect(state.portfolio).toBeNull();
    expect(state.risk).toBeNull();
    expect(state.systemMetrics).toBeNull();
    expect(Object.values(state.optionalStatus)).toEqual(Array(5).fill("unavailable"));
  });

  it.each([
    { killSwitch: "false" },
    { killSwitch: null },
    { limits: [{ name: "Cash", used: "500", limit: 600, unit: "micro-INR" }] },
    { rejections: [{ code: "LIMIT", message: {}, eventSeq: 1 }] },
  ])("does not publish malformed limit or kill-switch data %j", async patch => {
    useWorkstation.setState({ mode: "v1", optionalStatus: {} });
    vi.stubGlobal("fetch", async () => Response.json({ killSwitch: true, limits: [], rejections: [], ...patch }));
    await useWorkstation.getState().refreshOptional(true);
    expect(useWorkstation.getState().risk).toBeNull();
    expect(useWorkstation.getState().optionalStatus.risk).toBe("unavailable");
  });

  it("reconciles a gap reported while a snapshot request is in flight", async () => {
    let release!: (response: Response) => void;
    const first = new Promise<Response>(resolve => { release = resolve; });
    let probes = 0;
    vi.stubGlobal("fetch", async (url: string) => {
      if (url.endsWith("/health")) {
        if (++probes === 1) return first;
        return Response.json({ state: "OK" });
      }
      if (url.endsWith("/watch")) return Response.json({ instruments: [] });
      return Response.json({}, { status: 404 });
    });
    const pending = useWorkstation.getState().refresh();
    useWorkstation.getState().markReplayGap();
    await useWorkstation.getState().refresh({ reconcile: true });
    release(Response.json({ state: "OK" }));
    await pending;
    expect(probes).toBe(2);
    expect(useWorkstation.getState().replayGapDetected).toBe(false);
  });

  it("merges REST refresh by sequence without regressing lastEventSeq or overwriting newer stream state", async () => {
    useWorkstation.setState({
      ...EMPTY_DASHBOARD,
      mode: "v1",
      connected: true,
      streamConnected: true,
      lastEventSeq: 120,
      replayGapDetected: false,
      marketWatch: [{
        ...marketRow,
        lastPrice: 1_500_000,
        bidPrice: null,
        askPrice: 1_501_000,
        volume: 90,
        eventTimeNs: 5_000,
        receiveTimeNs: 5_010,
      }],
      trades: [{
        tradeId: 99,
        instrumentId: "NSE:123",
        price: 1_500_000,
        priceUnit: "MICRO_INR",
        quantity: 10,
        buyOrderId: 11,
        sellOrderId: 12,
        aggressorSide: "BUY",
        eventTimeNs: 5_000,
        model: "PAPER",
      }],
      activity: [{
        eventSeq: 120,
        action: "ORDER",
        status: "FILLED",
        message: "Newer stream fill",
        eventTimeNs: 5_000,
      }],
    });

    vi.stubGlobal("fetch", vi.fn(async (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.includes("/api/v1/health")) {
        return new Response(JSON.stringify({ schema_version: 1, state: "OK", version: "1.0.0" }), {
          status: 200,
          headers: { "Content-Type": "application/json" },
        });
      }
      if (url.includes("/api/v1/market/watch")) {
        return new Response(JSON.stringify({
          instruments: [{
            ...marketRow,
            lastPrice: 1_400_000,
            bidPrice: 1_399_000,
            askPrice: 1_401_000,
            volume: 40,
            eventTimeNs: 3_000,
            receiveTimeNs: 3_010,
          }],
        }), { status: 200, headers: { "Content-Type": "application/json" } });
      }
      if (url.includes("/snapshot")) {
        return new Response(JSON.stringify({
          book: {
            instrumentId: "NSE:123",
            priceUnit: "MICRO_INR",
            bids: [],
            asks: [],
            restingOrders: [],
            bestBid: 1_499_000,
            bestAsk: 1_501_000,
            spread: 2_000,
          },
          trades: [{
            tradeId: 50,
            instrumentId: "NSE:123",
            price: 1_400_000,
            priceUnit: "MICRO_INR",
            quantity: 5,
            buyOrderId: 1,
            sellOrderId: 2,
            aggressorSide: "SELL",
            eventTimeNs: 3_000,
            model: "PAPER",
          }],
          activity: [{
            eventSeq: 80,
            action: "ORDER",
            status: "NEW",
            message: "Older REST snapshot event",
            eventTimeNs: 3_000,
          }],
        }), { status: 200, headers: { "Content-Type": "application/json" } });
      }
      return new Response(JSON.stringify({}), { status: 404 });
    }));

    await useWorkstation.getState().refresh();
    const state = useWorkstation.getState();

    expect(state.lastEventSeq).toBe(120);
    expect(state.marketWatch[0].lastPrice).toBe(1_500_000);
    expect(state.marketWatch[0].bidPrice).toBeNull();
    expect(state.marketWatch[0].eventTimeNs).toBe(5_000);
    expect(state.trades.map((trade) => trade.tradeId)).toEqual([50, 99]);
    expect(state.activity.map((record) => record.eventSeq)).toEqual([80, 120]);
  });

  it("filters stream executions to the selected instrument and deduplicates trade IDs", () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, selectedInstrumentId: "NSE:123" });
    useWorkstation.getState().applyStreamFrames([
      {
        schema_version: 1,
        type: "execution",
        event_seq: 1,
        instrument_id: "NSE:OTHER",
        payload: { execution_id: 10, price_micro: 100, quantity: 1, aggressor_side: "BUY" },
      },
      {
        schema_version: 1,
        type: "execution",
        event_seq: 2,
        instrument_id: "NSE:123",
        payload: { execution_id: 11, price_micro: 200, quantity: 2, aggressor_side: "BUY" },
      },
      {
        schema_version: 1,
        type: "execution",
        event_seq: 3,
        instrument_id: "NSE:123",
        payload: { execution_id: 11, price_micro: 200, quantity: 2, aggressor_side: "BUY" },
      },
    ]);

    const state = useWorkstation.getState();
    expect(state.trades).toHaveLength(1);
    expect(state.trades[0]).toMatchObject({ tradeId: 11, instrumentId: "NSE:123", price: 200 });
  });

  it("coalesces multiple quote frames for one instrument and skips no-op batches", () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, marketWatch: [marketRow], lastEventSeq: 10 });
    const listener = vi.fn();
    const unsubscribe = useWorkstation.subscribe(listener);
    try {
      useWorkstation.getState().applyStreamFrames([
        {
          schema_version: 1,
          type: "quote",
          event_seq: 11,
          instrument_id: "NSE:123",
          payload: { last_price_micro: 100, bid_micro: 99, ask_micro: 101 },
        },
        {
          schema_version: 1,
          type: "quote",
          event_seq: 12,
          instrument_id: "NSE:123",
          payload: { last_price_micro: 105 },
        },
      ]);
      expect(listener).toHaveBeenCalledTimes(1);
      expect(useWorkstation.getState().marketWatch[0]).toMatchObject({
        lastPrice: 105,
        bidPrice: 99,
        askPrice: 101,
      });

      listener.mockClear();
      useWorkstation.getState().applyStreamFrames([
        { schema_version: 1, type: "quote", event_seq: 12, instrument_id: "NSE:123", payload: { last_price_micro: 999 } },
        { schema_version: 1, type: "quote", event_seq: 5, instrument_id: "NSE:123", payload: { last_price_micro: 888 } },
      ]);
      expect(listener).not.toHaveBeenCalled();
    } finally {
      unsubscribe();
    }
  });

  it("keeps the newer risk state when a slow poll finishes after a forced refresh", async () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, mode: "v1", optionalStatus: {} });
    let release!: (response: Response) => void;
    const older = new Promise<Response>(resolve => { release = resolve; });
    let reads = 0;
    vi.stubGlobal("fetch", async (input: RequestInfo | URL) => {
      if (!String(input).endsWith("/risk/1")) return Response.json({}, { status: 404 });
      if (++reads === 1) return older;
      return Response.json({ killSwitch: true, limits: [], rejections: [] });
    });
    try {
      const poll = useWorkstation.getState().refreshOptional();
      await useWorkstation.getState().refreshOptional(true);
      expect(useWorkstation.getState().risk?.killSwitch).toBe(true);
      release(Response.json({ killSwitch: false, limits: [], rejections: [] }));
      await poll;
      expect(useWorkstation.getState().risk?.killSwitch).toBe(true);
    } finally {
      vi.unstubAllGlobals();
    }
  });

  it("carries a forced retry into an overlapping poll until a result is published", async () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, mode: "v1", optionalStatus: { risk: "unavailable" } });
    let release!: (response: Response) => void;
    const pending = new Promise<Response>(resolve => { release = resolve; });
    let reads = 0;
    vi.stubGlobal("fetch", async (input: RequestInfo | URL) => {
      if (!String(input).endsWith("/risk/1")) return Response.json({}, { status: 404 });
      if (++reads === 1) return pending;
      return Response.json({ killSwitch: false, limits: [], rejections: [] });
    });
    try {
      const retry = useWorkstation.getState().refreshOptional(true);
      await useWorkstation.getState().refreshOptional();
      release(Response.json({}, { status: 503 }));
      await retry;
      expect(reads).toBe(2);
      expect(useWorkstation.getState().optionalStatus.risk).toBe("ready");
      expect(useWorkstation.getState().risk?.killSwitch).toBe(false);
    } finally {
      vi.unstubAllGlobals();
    }
  });

  it.each(["strategies", "datasets"] as const)("rejects ambiguous or malformed %s before offering actions", async key => {
    const item = key === "strategies"
      ? { id: "s/1", name: "Demo", version: "1", state: "RUNNING" }
      : { id: "d/1", label: "Tape", source: "REPLAYED", license: "Local", range: "1 day", hash: "abc" };
    useWorkstation.setState({ ...EMPTY_DASHBOARD, mode: "v1", optionalStatus: {} });
    for (const rows of [[item, item], [{ ...item, id: " " }], [{ ...item, id: ".." }],
      [{ ...item, name: {}, source: {} }], [{ ...item, state: false, label: [] }]]) {
      vi.stubGlobal("fetch", () => Promise.resolve(Response.json({ [key]: rows })));
      await useWorkstation.getState().refreshOptional(true);
      expect.soft(useWorkstation.getState()[key]).toEqual([]);
      expect.soft(useWorkstation.getState().optionalStatus[key]).toBe("unavailable");
    }
  });

  it("batches refreshOptional into one store update and ignores responses after leaving v1", async () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, mode: "v1", optionalStatus: {} });
    vi.stubGlobal("fetch", async (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.endsWith("/strategies")) return Response.json({ strategies: [{ id: "s1", name: "S1", version: "1", state: "STOPPED", lastSignal: null, error: null }] });
      if (url.endsWith("/datasets")) return Response.json({ datasets: [{ id: "d1", label: "D1", source: "SYNTHETIC", license: "MIT", range: "", hash: "" }] });
      if (url.endsWith("/portfolio/1")) return Response.json({ accountId: "1", cashMicro: 10, equityMicro: 10, realizedPnlMicro: 0, unrealizedPnlMicro: 0, feesMicro: 0, positions: [] });
      if (url.endsWith("/risk/1")) return Response.json({ killSwitch: false, limits: [], rejections: [] });
      return Response.json({ stages: [], eventRate: 0, queueDepth: 0, replacements: 0, dropped: 0, duplicates: 0, outOfOrder: 0 });
    });

    const listener = vi.fn();
    const unsubscribe = useWorkstation.subscribe(listener);
    try {
      await useWorkstation.getState().refreshOptional(true);
      expect(listener).toHaveBeenCalledTimes(1);
      expect(useWorkstation.getState().strategies).toHaveLength(1);
      expect(useWorkstation.getState().datasets).toHaveLength(1);
    } finally {
      unsubscribe();
    }

    const releases: Array<() => void> = [];
    vi.stubGlobal("fetch", () => new Promise<Response>((resolve) => {
      releases.push(() => resolve(Response.json({ strategies: [
        { id: "stale", name: "Stale", version: "1", state: "STOPPED" },
      ] })));
    }));
    const pending = useWorkstation.getState().refreshOptional(true);
    useWorkstation.setState({ mode: "disconnected", strategies: [], optionalStatus: {} });
    for (const release of releases) release();
    await pending;
    expect(useWorkstation.getState().mode).toBe("disconnected");
    expect(useWorkstation.getState().strategies).toEqual([]);
    expect(useWorkstation.getState().optionalStatus).toEqual({});
  });

  it("ignores a failed refresh for a superseded instrument selection", async () => {
    useWorkstation.setState({
      ...EMPTY_DASHBOARD,
      mode: "v1",
      connected: true,
      selectedInstrumentId: "NSE:OLD",
      marketWatch: [{ ...marketRow, instrumentId: "NSE:OLD", quality: "OK" }],
    });
    let rejectOld!: (error: Error) => void;
    vi.stubGlobal("fetch", (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.endsWith("/api/v1/health")) {
        return new Promise<Response>((_resolve, reject) => { rejectOld = reject; });
      }
      return Promise.resolve(Response.json({}));
    });

    const pending = useWorkstation.getState().refresh();
    useWorkstation.setState({ selectedInstrumentId: "NSE:NEW" });
    rejectOld(new Error("stale failure"));
    await pending;

    expect(useWorkstation.getState().mode).toBe("v1");
    expect(useWorkstation.getState().connected).toBe(true);
    expect(useWorkstation.getState().marketWatch[0].quality).toBe("OK");
  });

  it("ignores stale refreshOptional responses after disconnect and reconnect to v1", async () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, mode: "v1", connected: true, optionalStatus: {} });
    let releaseStale!: () => void;
    let callCount = 0;
    vi.stubGlobal("fetch", (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.endsWith("/strategies")) {
        if (++callCount === 1) {
          return new Promise<Response>((resolve) => {
            releaseStale = () => resolve(Response.json({ strategies: [{ id: "stale", name: "Stale", version: "1", state: "STOPPED", lastSignal: null, error: null }] }));
          });
        }
        return Promise.resolve(Response.json({ strategies: [{ id: "fresh", name: "Fresh", version: "1", state: "RUNNING", lastSignal: null, error: null }] }));
      }
      if (url.endsWith("/api/v1/health")) return Promise.resolve(Response.json({ schema_version: 1, state: "OK" }));
      if (url.endsWith("/api/v1/market/watch")) return Promise.resolve(Response.json({ instruments: [] }));
      return Promise.resolve(Response.json({}, { status: 404 }));
    });

    const stale = useWorkstation.getState().refreshOptional(true);
    // Simulate leaving v1 (via failed refresh) and reconnecting back into v1.
    vi.stubGlobal("fetch", vi.fn()
      .mockRejectedValueOnce(new Error("offline"))
      .mockRejectedValueOnce(new Error("offline")));
    await useWorkstation.getState().refresh();
    expect(useWorkstation.getState().mode).toBe("disconnected");

    vi.stubGlobal("fetch", (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.endsWith("/api/v1/health")) return Promise.resolve(Response.json({ schema_version: 1, state: "OK" }));
      if (url.endsWith("/api/v1/market/watch")) return Promise.resolve(Response.json({ instruments: [] }));
      if (url.endsWith("/strategies")) return Promise.resolve(Response.json({ strategies: [{ id: "fresh", name: "Fresh", version: "1", state: "RUNNING", lastSignal: null, error: null }] }));
      return Promise.resolve(Response.json({}, { status: 404 }));
    });
    await useWorkstation.getState().refresh({ forceV1Probe: true });
    expect(useWorkstation.getState().strategies.map(s => s.id)).toEqual(["fresh"]);

    releaseStale();
    await stale;
    expect(useWorkstation.getState().strategies.map(s => s.id)).toEqual(["fresh"]);
  });

  it("merges large quote batches flatly and formats stringified >2^53 order IDs in activity", () => {
    useWorkstation.setState({ ...EMPTY_DASHBOARD, marketWatch: [marketRow], lastEventSeq: 0 });
    const frames: Record<string, unknown>[] = Array.from({ length: 100 }, (_, i) => ({
      schema_version: 1,
      type: "quote",
      event_seq: i + 1,
      instrument_id: "NSE:123",
      payload: i % 2 === 0 ? { last_price_micro: 1000 + i } : { bid_micro: 900 + i },
    }));
    frames.push({
      schema_version: 1,
      type: "order",
      event_seq: 101,
      payload: { status: "NEW", order_id: "9007199254740993" },
    });
    useWorkstation.getState().applyStreamFrames(frames);
    const state = useWorkstation.getState();
    expect(state.marketWatch[0]).toMatchObject({ lastPrice: 1098, bidPrice: 999 });
    expect(state.activity.at(-1)?.message).toContain("#9007199254740993");
  });
});
