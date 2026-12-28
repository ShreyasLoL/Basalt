import { isFeedQuality } from "./types";
import type {
  ActivityRecord,
  ApiMode,
  BookSnapshot,
  DataSourceType,
  DashboardState,
  HistoryInterval,
  MarketRow,
  PriceUnit,
  RestingOrder,
  TradeRecord,
} from "./types";

export const DEFAULT_PAPER_ACCOUNT = "1";

export class ApiError extends Error {
  readonly status: number;
  readonly code?: string;

  constructor(message: string, status: number, code?: string) {
    super(message);
    this.name = "ApiError";
    this.status = status;
    this.code = code;
  }
}

async function request<T>(path: string, init: RequestInit = {}): Promise<T> {
  const headers = new Headers(init.headers);
  headers.set("Content-Type", "application/json");
  if (path.startsWith("/api/v1/") && init.method && !["GET", "HEAD"].includes(init.method.toUpperCase())) {
    const requestId = headers.get("X-Request-ID") ?? crypto.randomUUID();
    headers.set("X-Request-ID", requestId);
    if (!headers.has("Idempotency-Key")) headers.set("Idempotency-Key", requestId);
  }
  const response = await fetch(path, {
    ...init,
    headers,
  });
  if (response.status === 204) return undefined as T;
  const body: unknown = await response.json().catch(() => null);
  if (!body || typeof body !== "object") {
    throw new ApiError("The gateway returned an unreadable response (" + response.status + ").", response.status);
  }
  const isMutation = Boolean(init.method && !["GET", "HEAD"].includes(init.method.toUpperCase()));
  const rejected = isMutation && "accepted" in body && body.accepted === false;
  if (!response.ok || rejected) {
    const message = "message" in body && typeof body.message === "string" ? body.message
      : "error" in body && typeof body.error === "string" ? body.error : "BASALT API request failed";
    throw new ApiError(message, response.status, "code" in body && typeof body.code === "string" ? body.code : undefined);
  }
  return body as T;
}

interface LegacyPriceLevel {
  price: number;
  total_volume: number;
  order_count: number;
}

interface LegacyOrder {
  id: number;
  side: "BUY" | "SELL";
  type: string;
  price: number;
  remaining_quantity: number;
  sequence: number;
  status?: string;
}

interface LegacyTrade {
  trade_id: number;
  price: number;
  quantity: number;
  buy_order_id: number;
  sell_order_id: number;
  aggressor_side: "BUY" | "SELL";
  timestamp_ns?: number;
}

interface LegacyActivity {
  sequence: number;
  action: string;
  status: string;
  message: string;
}

interface LegacyApiState {
  market: {
    best_bid: number;
    has_best_bid: boolean;
    best_ask: number;
    has_best_ask: boolean;
    spread: number;
    has_spread: boolean;
    last_trade_price: number;
    has_last_trade_price: boolean;
    last_trade_quantity: number;
    total_volume_traded: number;
    active_order_count: number;
  };
  book: {
    bids: LegacyPriceLevel[];
    asks: LegacyPriceLevel[];
    resting_orders: LegacyOrder[];
  };
  trades: LegacyTrade[];
  activity: LegacyActivity[];
}

interface V1HealthResponse {
  schema_version: number;
  state: string;
  version?: string;
  storage?: string;
  message?: string;
  websocket_available?: boolean;
  paper_trading_writable?: boolean;
  strategy_commands_available?: boolean;
  backtests_available?: boolean;
  market_replay_available?: boolean;
  historical_bars_available?: boolean;
  historical_bar_intervals?: unknown;
}

function historyIntervals(health: V1HealthResponse): HistoryInterval[] {
  if (capability(health.historical_bars_available) === false) return [];
  const offered = health.historical_bar_intervals;
  if (offered === undefined) return ["1m"];
  if (!Array.isArray(offered)) return [];
  return (["1s", "1m"] as const).filter(interval => offered.includes(interval));
}

// Older v1 gateways omit capability flags. Only a boolean true can enable
// a feature when the gateway explicitly supplies a value.
function capability(value: unknown) {
  return value === undefined ? null : value === true;
}

export interface OrderCommand {
  side: "BUY" | "SELL";
  type: "LIMIT" | "MARKET" | "POST_ONLY" | "STOP_MARKET" | "STOP_LIMIT";
  timeInForce?: "GTC" | "IOC" | "FOK";
  price?: number;
  stopPrice?: number;
  quantity: number;
  accountId?: string;
  instrumentId?: string;
  executionModel?: "INTERNAL_CLOB_MODEL" | "CONSERVATIVE_QUOTE_MODEL" | "BAR_APPROXIMATION_MODEL" | "DEPTH_REPLAY_MODEL";
}

async function fetchV1Health(): Promise<V1HealthResponse> {
  return request<V1HealthResponse>("/api/v1/health");
}

async function fetchLegacyState(): Promise<LegacyApiState> {
  return request<LegacyApiState>("/api/state?depth=20");
}

function mapLegacyState(payload: LegacyApiState): Pick<
  DashboardState,
  "marketWatch" | "book" | "trades" | "activity" | "selectedInstrumentId"
> {
  if (!payload || typeof payload !== "object" || !payload.market || !payload.book ||
      !Array.isArray(payload.book.bids) || !Array.isArray(payload.book.asks) ||
      !Array.isArray(payload.book.resting_orders) || !Array.isArray(payload.trades) ||
      !Array.isArray(payload.activity)) {
    throw new ApiError("The legacy gateway returned an unexpected state payload.", 502);
  }
  const instrumentId = "SIM:LEGACY";
  const row: MarketRow = {
    instrumentId,
    symbol: "BASALT-SIM",
    exchange: "SIM",
    priceUnit: "TICKS" satisfies PriceUnit,
    lastPrice: payload.market.has_last_trade_price ? payload.market.last_trade_price : null,
    bidPrice: payload.market.has_best_bid ? payload.market.best_bid : null,
    askPrice: payload.market.has_best_ask ? payload.market.best_ask : null,
    spread: payload.market.has_spread ? payload.market.spread : null,
    volume: payload.market.total_volume_traded,
    source: "DERIVED" satisfies DataSourceType,
    quality: "DEGRADED",
    eventTimeNs: null,
    receiveTimeNs: null,
  };
  const mapLevels = (levels: LegacyPriceLevel[], side: "BUY" | "SELL") =>
    levels.map((level) => ({
      price: level.price,
      totalVolume: level.total_volume,
      orderCount: level.order_count,
      side,
    }));
  const orders: RestingOrder[] = payload.book.resting_orders.map((order) => ({
    id: order.id,
    side: order.side,
    type: order.type,
    price: order.price,
    remainingQuantity: order.remaining_quantity,
    sequence: order.sequence,
    status: order.status ?? "WORKING",
  }));
  const book: BookSnapshot = {
    instrumentId,
    priceUnit: "TICKS" satisfies PriceUnit,
    bids: mapLevels(payload.book.bids, "BUY"),
    asks: mapLevels(payload.book.asks, "SELL"),
    restingOrders: orders,
    bestBid: payload.market.has_best_bid ? payload.market.best_bid : null,
    bestAsk: payload.market.has_best_ask ? payload.market.best_ask : null,
    spread: payload.market.has_spread ? payload.market.spread : null,
  };
  const trades: TradeRecord[] = payload.trades.map((trade) => ({
    tradeId: trade.trade_id,
    instrumentId,
    price: trade.price,
    priceUnit: "TICKS",
    quantity: trade.quantity,
    buyOrderId: trade.buy_order_id,
    sellOrderId: trade.sell_order_id,
    aggressorSide: trade.aggressor_side,
    eventTimeNs: trade.timestamp_ns ?? null,
    model: "Internal CLOB (legacy)",
  }));
  const activity: ActivityRecord[] = payload.activity.map((record) => ({
    eventSeq: record.sequence,
    action: record.action,
    status: record.status,
    message: record.message,
    eventTimeNs: null,
  }));
  return {
    marketWatch: [row],
    selectedInstrumentId: instrumentId,
    book,
    trades,
    activity,
  };
}

export const V1_REPROBE_INTERVAL_MS = 30_000;

interface SnapshotOptions {
  skipV1Probe?: boolean;
  instrumentId?: string | null;
}

interface DashboardSnapshot {
  mode: "legacy" | "v1";
  health: NonNullable<DashboardState["health"]>;
  probedV1: boolean;
  data: ReturnType<typeof mapLegacyState>;
}

async function legacySnapshot(probedV1: boolean): Promise<DashboardSnapshot> {
  const data = mapLegacyState(await fetchLegacyState());
  return {
    mode: "legacy",
    health: {
      state: "DEGRADED",
      version: null,
      storage: null,
      message: "Legacy CLOB API; canonical feed metadata is unavailable",
      websocketAvailable: false,
    },
    probedV1,
    data,
  };
}

// These IDs are used as one encoded URL segment. Dot segments are still
// interpreted by URL resolution even after encodeURIComponent.
export function isGatewayId(value: unknown): value is string {
  if (typeof value !== "string" || !value.trim() || value !== value.trim() || value === "." || value === "..") return false;
  try {
    encodeURIComponent(value);
    return true;
  } catch { return false; }
}

function validateMarketWatch(rows: MarketRow[]) {
  const ids = new Set<string>();
  if (!Array.isArray(rows) || rows.some(row => {
    if (!isGatewayId(row?.instrumentId) || ids.has(row.instrumentId)) return true;
    ids.add(row.instrumentId);
    return typeof row.symbol !== "string" || typeof row.exchange !== "string" || !isFeedQuality(row.quality) ||
      (row.source != null && typeof row.source !== "string") ||
      (row.priceUnit !== "MICRO_INR" && row.priceUnit !== "TICKS");
  })) {
    throw new ApiError("The gateway returned an unexpected market watch payload.", 502);
  }
}

type InstrumentSnapshot = { book: BookSnapshot; trades: TradeRecord[]; activity: ActivityRecord[] };

async function fetchInstrumentSnapshot(row: MarketRow) {
  const path = "/api/v1/instruments/" + encodeURIComponent(row.instrumentId) + "/snapshot?depth=20";
  const snapshot = await request<InstrumentSnapshot>(path);
  const book = snapshot?.book;
  if (!book || book.instrumentId !== row.instrumentId || book.priceUnit !== row.priceUnit ||
      !Array.isArray(book.bids) || !book.bids.every(level => level?.side === "BUY") ||
      !Array.isArray(book.asks) || !book.asks.every(level => level?.side === "SELL") ||
      !Array.isArray(book.restingOrders) || !book.restingOrders.every(order =>
        (order?.side === "BUY" || order?.side === "SELL") && Number.isSafeInteger(order.id) && order.id > 0) ||
      !Array.isArray(snapshot.trades) || !snapshot.trades.every(trade =>
        trade?.instrumentId === row.instrumentId && trade.priceUnit === row.priceUnit &&
        (trade.aggressorSide === "BUY" || trade.aggressorSide === "SELL")) ||
      !Array.isArray(snapshot.activity) || !snapshot.activity.every(event => Number.isSafeInteger(event?.eventSeq))) {
    throw new ApiError("The gateway returned an inconsistent instrument snapshot.", 502);
  }
  return snapshot;
}

export async function getDashboardSnapshot(options: SnapshotOptions = {}): Promise<DashboardSnapshot> {
  if (options.skipV1Probe) return legacySnapshot(false);

  let health: V1HealthResponse;
  try {
    health = await fetchV1Health();
  } catch (error) {
    // Only an absent v1 API identifies a legacy server. A market-data failure
    // must never switch the operator to a different order book.
    if (error instanceof ApiError && (error.status === 404 || error.status === 501)) {
      return legacySnapshot(true);
    }
    throw error;
  }
  const watch = await request<{ instruments: MarketRow[] }>("/api/v1/market/watch");
  validateMarketWatch(watch?.instruments);
  const selected = watch.instruments.find(row => row.instrumentId === options.instrumentId) ?? watch.instruments[0];
  const snapshot = selected ? await fetchInstrumentSnapshot(selected) : null;
  return {
    mode: "v1",
    health: {
      state: health.state === "OK" ? "OK" : health.state === "DEGRADED" || health.state === "ERROR" ? health.state : "UNKNOWN",
      version: health.version ?? null,
      storage: health.storage ?? null,
      message: health.message ?? "REST v1 connected",
      websocketAvailable: health.websocket_available ?? null,
      paperTradingWritable: capability(health.paper_trading_writable),
      strategyCommandsAvailable: capability(health.strategy_commands_available),
      backtestsAvailable: capability(health.backtests_available),
      marketReplayAvailable: capability(health.market_replay_available),
      historicalBarsAvailable: capability(health.historical_bars_available),
      historicalBarIntervals: historyIntervals(health),
    },
    probedV1: true,
    data: {
      marketWatch: watch.instruments,
      selectedInstrumentId: selected?.instrumentId ?? null,
      book: snapshot?.book ?? null,
      trades: snapshot?.trades ?? [],
      activity: snapshot?.activity ?? [],
    },
  };
}

export async function submitOrder(command: OrderCommand, mode: ApiMode): Promise<{ message: string }> {
  if (mode === "v1") {
    if (!command.instrumentId) throw new Error("Select an instrument before submitting a paper order.");
    const requestId = crypto.randomUUID();
    const result = await request<{ order_id: number; status: string; message?: string }>("/api/v1/orders", {
      method: "POST",
      headers: { "X-Request-ID": requestId },
      body: JSON.stringify({
        request_id: requestId,
        side: command.side,
        type: command.type,
        limit_price_micro: command.price,
        stop_price_micro: command.stopPrice,
        quantity: command.quantity,
        account_id: command.accountId ?? DEFAULT_PAPER_ACCOUNT,
        instrument_id: command.instrumentId,
        time_in_force: command.timeInForce ?? "GTC",
        execution_model: command.executionModel ?? "INTERNAL_CLOB_MODEL",
      }),
    });
    return { message: result.message ?? ("Order " + result.order_id + ": " + result.status) };
  }
  if (mode !== "legacy") throw new Error("Connect to the paper gateway before submitting an order.");
  if (command.type !== "LIMIT" && command.type !== "MARKET") {
    throw new Error("Advanced order types require the BASALT REST v1 gateway.");
  }
  if (command.timeInForce && command.timeInForce !== "GTC") {
    throw new Error("IOC and FOK require the BASALT REST v1 gateway.");
  }
  const result = await request<{ order_id: number; status: string; message: string }>("/api/orders", {
    method: "POST",
    body: JSON.stringify({
      id: 0,
      side: command.side,
      type: command.type,
      price: command.price ?? 0,
      quantity: command.quantity,
    }),
  });
  return { message: "Order " + result.order_id + ": " + result.status };
}

export async function cancelOrder(orderId: number, mode: ApiMode): Promise<void> {
  if (mode !== "legacy" && mode !== "v1") throw new Error("Connect to the paper gateway before cancelling an order.");
  const path = mode === "v1" ? "/api/v1/orders/" + orderId : "/api/orders/" + orderId;
  await request(path, { method: "DELETE" });
}

export async function resetSimulation(seedDemo: boolean): Promise<void> {
  await request("/api/reset", { method: "POST", body: JSON.stringify({ seed_demo: seedDemo }) });
}

export async function fetchOptional<T>(path: string, init: RequestInit = {}): Promise<T> {
  return request<T>(path, init);
}

const STREAM_TYPES = new Set([
  "tick", "quote", "ohlc", "depth", "execution", "order", "position", "signal",
  "feed_status", "system_metrics", "replay_gap", "heartbeat", "subscribed", "error",
]);
const QUOTE_BUFFER_LIMIT = 256;
const DURABLE_BUFFER_LIMIT = 1024;
const STREAM_FLUSH_MS = 50;

function validateStreamFrame(value: unknown): Record<string, unknown> | null {
  if (value === null || typeof value !== "object" || Array.isArray(value)) return null;
  const frame = value as Record<string, unknown>;
  if (frame.schema_version !== 1 || typeof frame.type !== "string" || !STREAM_TYPES.has(frame.type)) return null;
  if ("event_seq" in frame && (!Number.isSafeInteger(frame.event_seq) || Number(frame.event_seq) < 0)) return null;
  if (typeof frame.instrument_id === "number" && !Number.isSafeInteger(frame.instrument_id)) return null;
  if ("payload" in frame && frame.payload !== null &&
      (typeof frame.payload !== "object" || Array.isArray(frame.payload))) return null;
  return frame;
}

export function connectWebSocket(
  onFrames: (frames: Record<string, unknown>[]) => void,
  onStatus: (connected: boolean) => void,
  lastEventSequence: () => number,
  onGap: () => void,
): () => void {
  const protocol = window.location.protocol === "https:" ? "wss:" : "ws:";
  const address = protocol + "//" + window.location.host + "/api/v1/stream";
  let closedByClient = false;
  let activeSocket: WebSocket | null = null;
  let retryTimer: number | null = null;
  let flushTimer: number | null = null;
  let retryCount = 0;
  let overflowed = false;
  let previouslyConnected = false;
  const pendingDurable: Record<string, unknown>[] = [];
  const pendingQuotes = new Map<string, Record<string, unknown>>();

  function flush() {
    flushTimer = null;
    const frames = [...pendingDurable, ...pendingQuotes.values()];
    pendingDurable.length = 0;
    pendingQuotes.clear();
    const overflow = overflowed;
    overflowed = false;
    frames.sort((left, right) => {
      const a = typeof left.event_seq === "number" && Number.isFinite(left.event_seq) ? left.event_seq : null;
      const b = typeof right.event_seq === "number" && Number.isFinite(right.event_seq) ? right.event_seq : null;
      if (a === null && b === null) return 0;
      if (a === null) return 1;
      if (b === null) return -1;
      return a - b;
    });
    if (frames.length > 0) onFrames(frames);
    if (overflow || frames.some((frame) => frame.type === "replay_gap")) onGap();
  }

  function scheduleFlush() {
    if (flushTimer === null) flushTimer = window.setTimeout(flush, STREAM_FLUSH_MS);
  }

  function scheduleReconnect() {
    if (closedByClient || retryTimer !== null) return;
    const delay = Math.min(250 * (2 ** Math.min(retryCount, 6)), 15_000);
    retryCount += 1;
    retryTimer = window.setTimeout(() => {
      retryTimer = null;
      openSocket();
    }, delay);
  }

  function openSocket() {
    if (closedByClient) return;
    let socket: WebSocket;
    try {
      socket = new WebSocket(address);
    } catch {
      onStatus(false);
      scheduleReconnect();
      return;
    }
    activeSocket = socket;
    socket.addEventListener("open", () => {
      if (closedByClient || activeSocket !== socket) return;
      onStatus(true);
      if (previouslyConnected) onGap();
      previouslyConnected = true;
      const sequence = lastEventSequence();
      try {
        socket.send(JSON.stringify({
          schema_version: 1,
          type: "subscribe",
          request_id: crypto.randomUUID(),
          channels: ["quote", "depth", "execution", "order", "feed_status", "system_metrics"],
          instrument_ids: [],
          ...(sequence > 0 ? { last_event_seq: sequence } : {}),
        }));
      } catch {
        onStatus(false);
        socket.close();
      }
    });
    socket.addEventListener("message", (event: MessageEvent<string>) => {
      if (closedByClient || activeSocket !== socket) return;
      let frame: Record<string, unknown> | null = null;
      try {
        frame = validateStreamFrame(JSON.parse(event.data) as unknown);
      } catch {
        overflowed = true;
        scheduleFlush();
        return;
      }
      if (!frame) {
        overflowed = true;
        scheduleFlush();
        return;
      }
      retryCount = 0;
      if (frame.type === "quote") {
        const key = String(frame.instrument_id ?? "unknown");
        if (!pendingQuotes.has(key) && pendingQuotes.size >= QUOTE_BUFFER_LIMIT) {
          overflowed = true;
        } else {
          const previous = pendingQuotes.get(key);
          const incomingSeq = typeof frame.event_seq === "number" && Number.isFinite(frame.event_seq) ? frame.event_seq : null;
          const previousSeq = previous && typeof previous.event_seq === "number" && Number.isFinite(previous.event_seq) ? previous.event_seq : null;
          if (!previous || incomingSeq === null || previousSeq === null || incomingSeq >= previousSeq) {
            pendingQuotes.set(key, frame);
          }
        }
      } else {
        if (pendingDurable.length >= DURABLE_BUFFER_LIMIT) {
          pendingDurable.shift();
          overflowed = true;
        }
        pendingDurable.push(frame);
      }
      scheduleFlush();
    });
    socket.addEventListener("close", () => {
      if (activeSocket !== socket) return;
      activeSocket = null;
      onStatus(false);
      scheduleReconnect();
    });
    socket.addEventListener("error", () => {
      if (activeSocket === socket) onStatus(false);
    });
  }

  openSocket();
  return () => {
    closedByClient = true;
    if (retryTimer !== null) window.clearTimeout(retryTimer);
    if (flushTimer !== null) window.clearTimeout(flushTimer);
    retryTimer = null;
    flushTimer = null;
    pendingDurable.length = 0;
    pendingQuotes.clear();
    const socket = activeSocket;
    activeSocket = null;
    socket?.close();
  };
}

