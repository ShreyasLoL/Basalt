import { create } from "zustand";
import { fetchOptional, getDashboardSnapshot, isGatewayId, V1_REPROBE_INTERVAL_MS } from "./api";
import {
  EMPTY_DASHBOARD,
  isFeedQuality,
  type ActivityRecord,
  type DashboardState,
  type DataSourceType,
  type FeedQualityState,
  type MarketRow,
  type RiskSummary,
  type StreamEvent,
  type SystemMetrics,
  type TradeRecord,
} from "./types";

export const STREAM_EVENT_CAPACITY = 512;
const TRADE_CAPACITY = 200;
const ACTIVITY_CAPACITY = 200;
const SOURCE_TYPES = new Set<DataSourceType>([
  "LIVE_PROVIDER", "DELAYED_PROVIDER", "HISTORICAL", "CACHED", "SYNTHETIC", "REPLAYED", "DERIVED",
]);

function objectValue(value: unknown): Record<string, unknown> | null {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as Record<string, unknown>
    : null;
}

function numberValue(value: unknown): number | null {
  return typeof value === "number" && Number.isFinite(value) ? value : null;
}

function isRiskSummary(input: unknown): input is RiskSummary {
  const value = objectValue(input);
  const measurement = (item: unknown) => item === null || Number.isFinite(item);
  return typeof value?.killSwitch === "boolean" &&
    Array.isArray(value.limits) && value.limits.every(row =>
      typeof row?.name === "string" && typeof row.unit === "string" &&
      measurement(row.used) && measurement(row.limit)) &&
    Array.isArray(value.rejections) && value.rejections.every(row =>
      typeof row?.code === "string" && typeof row.message === "string" &&
      Number.isSafeInteger(row.eventSeq) && row.eventSeq >= 0);
}

function idValue(value: unknown): string | null {
  if (typeof value === "string" && value.length > 0) return value;
  return typeof value === "number" && Number.isSafeInteger(value) ? String(value) : null;
}

function sourceValue(value: unknown): DataSourceType | null {
  return typeof value === "string" && SOURCE_TYPES.has(value as DataSourceType)
    ? value as DataSourceType
    : null;
}

function catalog<T>(rows: unknown, read: (row: Record<string, unknown>, id: string) => T): T[] {
  if (!Array.isArray(rows)) throw new Error("Missing catalog rows");
  const ids = new Set<string>();
  return rows.map(value => {
    const row = objectValue(value);
    if (!row || !isGatewayId(row.id) || ids.has(row.id)) throw new Error("Ambiguous catalog ID");
    ids.add(row.id);
    return read(row, row.id);
  });
}

function strategyRow(row: Record<string, unknown>, id: string): DashboardState["strategies"][number] {
  const { name, version, state, lastSignal, error } = row;
  if (typeof name !== "string" || !name.trim() || typeof version !== "string" || !version.trim() ||
      typeof state !== "string" || !state.trim() || (lastSignal != null && typeof lastSignal !== "string") ||
      (error != null && typeof error !== "string")) throw new Error("Invalid strategy metadata");
  return { id, name, version, state, lastSignal: lastSignal ?? null, error: error ?? null };
}

function datasetRow(row: Record<string, unknown>, id: string): DashboardState["datasets"][number] {
  const { label, license, range, hash } = row;
  const source = sourceValue(row.source);
  if (!source || typeof label !== "string" || !label.trim() || typeof license !== "string" ||
      typeof range !== "string" || typeof hash !== "string") throw new Error("Invalid dataset metadata");
  return { id, label, source, license, range, hash };
}

function qualityValue(value: unknown): FeedQualityState | null {
  return isFeedQuality(value) ? value : null;
}

function streamEvent(frame: Record<string, unknown>): StreamEvent | null {
  if (typeof frame.type !== "string") return null;
  const payload = objectValue(frame.payload) ?? {};
  return {
    eventSeq: numberValue(frame.event_seq),
    type: frame.type,
    instrumentId: idValue(frame.instrument_id),
    source: sourceValue(frame.source),
    quality: qualityValue(frame.quality),
    eventTimeNs: numberValue(frame.event_time_ns),
    payload,
  };
}

function parseSystemMetrics(payload: Record<string, unknown>): SystemMetrics | null {
  const rawStages = Array.isArray(payload.stages) ? payload.stages : null;
  if (!rawStages && !("event_rate" in payload) && !("eventRate" in payload)) return null;
  const stages = (rawStages ?? []).flatMap((raw) => {
    const stage = objectValue(raw);
    if (!stage || typeof stage.name !== "string") return [];
    return [{
      name: stage.name,
      p50Ns: numberValue(stage.p50_ns ?? stage.p50Ns),
      p95Ns: numberValue(stage.p95_ns ?? stage.p95Ns),
      p99Ns: numberValue(stage.p99_ns ?? stage.p99Ns),
    }];
  });
  return {
    stages,
    eventRate: numberValue(payload.event_rate ?? payload.eventRate),
    queueDepth: numberValue(payload.queue_depth ?? payload.queueDepth),
    replacements: numberValue(payload.replacements ?? payload.queue_replacements),
    dropped: numberValue(payload.dropped ?? payload.dropped_events),
    duplicates: numberValue(payload.duplicates ?? payload.duplicate_events),
    outOfOrder: numberValue(payload.out_of_order ?? payload.out_of_order_events ?? payload.outOfOrder),
  };
}

function mergeMarketWatch(
  currentRows: MarketRow[],
  snapshotRows: MarketRow[],
  streamHasNewerSeq: boolean,
): MarketRow[] {
  if (snapshotRows.length === 0) return currentRows;
  const currentById = new Map(currentRows.map((row) => [row.instrumentId, row]));
  return snapshotRows.map((snapshotRow) => {
    const currentRow = currentById.get(snapshotRow.instrumentId);
    if (!currentRow) return snapshotRow;
    const currentIsNewerByTime =
      currentRow.eventTimeNs !== null &&
      (snapshotRow.eventTimeNs === null || currentRow.eventTimeNs >= snapshotRow.eventTimeNs);
    if (currentIsNewerByTime || (streamHasNewerSeq && snapshotRow.eventTimeNs === null)) {
      return {
        ...snapshotRow,
        priceUnit: currentRow.priceUnit,
        lastPrice: currentRow.lastPrice,
        bidPrice: currentRow.bidPrice,
        askPrice: currentRow.askPrice,
        spread: currentRow.spread,
        volume: currentRow.volume,
        source: currentRow.source ?? snapshotRow.source,
        quality: currentRow.quality,
        eventTimeNs: currentRow.eventTimeNs ?? snapshotRow.eventTimeNs,
        receiveTimeNs: currentRow.receiveTimeNs ?? snapshotRow.receiveTimeNs,
      };
    }
    return snapshotRow;
  });
}

function mergeTradesBySequence(
  currentTrades: TradeRecord[],
  snapshotTrades: TradeRecord[],
): TradeRecord[] {
  const byId = new Map<number, TradeRecord>();
  for (const trade of snapshotTrades) {
    byId.set(trade.tradeId, trade);
  }
  for (const trade of currentTrades) {
    byId.set(trade.tradeId, trade);
  }
  return Array.from(byId.values())
    .sort((left, right) => left.tradeId - right.tradeId)
    .slice(-TRADE_CAPACITY);
}

function mergeActivityBySequence(
  currentActivity: ActivityRecord[],
  snapshotActivity: ActivityRecord[],
): ActivityRecord[] {
  const bySeq = new Map<number, ActivityRecord>();
  for (const record of snapshotActivity) {
    bySeq.set(record.eventSeq, record);
  }
  for (const record of currentActivity) {
    bySeq.set(record.eventSeq, record);
  }
  return Array.from(bySeq.values())
    .sort((left, right) => left.eventSeq - right.eventSeq)
    .slice(-ACTIVITY_CAPACITY);
}

interface RefreshOptions {
  forceV1Probe?: boolean;
  reconcile?: boolean;
}

interface WorkstationStore extends DashboardState {
  optionalStatus: Record<string, "ready" | "unavailable">;
  refresh: (options?: RefreshOptions) => Promise<void>;
  refreshOptional: (force?: boolean) => Promise<void>;
  setStreamConnected: (connected: boolean) => void;
  applyStreamFrames: (frames: Record<string, unknown>[]) => void;
  markReplayGap: () => void;
  setSelectedInstrument: (instrumentId: string) => void;
}

const emptyOptional = { strategies: [], datasets: [], portfolio: null, risk: null, systemMetrics: null };
let refreshing = false;
let followUp: RefreshOptions | undefined;
let gapGeneration = 0;
let optionalGeneration = 0;
let lastOptionalProbe = Number.NEGATIVE_INFINITY;

export const useWorkstation = create<WorkstationStore>((set, get) => ({
  ...EMPTY_DASHBOARD,
  optionalStatus: {},
  refresh: async (options) => {
    if (refreshing) {
      if (options?.forceV1Probe || options?.reconcile) {
        followUp = { reconcile: true, forceV1Probe: Boolean(followUp?.forceV1Probe || options.forceV1Probe) };
      }
      return;
    }
    const startingGap = gapGeneration;
    refreshing = true;
    const initialState = get();
    const now = Date.now();
    const skipV1Probe =
      initialState.mode === "legacy" &&
      !options?.forceV1Probe &&
      initialState.lastV1ProbeAt !== null &&
      now - initialState.lastV1ProbeAt < V1_REPROBE_INTERVAL_MS;

    try {
      const probeTimestamp = Date.now();
      const snapshot = await getDashboardSnapshot({ skipV1Probe, instrumentId: initialState.selectedInstrumentId });
      const current = get();
      if (current.selectedInstrumentId !== initialState.selectedInstrumentId) return;
      let snapshotMaxSeq = 0;
      for (const item of snapshot.data.activity) {
        if (item.eventSeq > snapshotMaxSeq) snapshotMaxSeq = item.eventSeq;
      }
      const nextLastEventSeq = Math.max(current.lastEventSeq, snapshotMaxSeq);
      const preserveStreamState =
        snapshot.mode === "v1" &&
        current.mode === "v1" &&
        current.streamConnected &&
        !current.replayGapDetected;
      const streamHasNewerSeq = current.lastEventSeq > snapshotMaxSeq;
      const validSelection =
        current.selectedInstrumentId !== null &&
        snapshot.data.marketWatch.some((row) => row.instrumentId === current.selectedInstrumentId);
      if (snapshot.mode !== current.mode) optionalGeneration++;

      set({
        marketWatch: preserveStreamState
          ? mergeMarketWatch(current.marketWatch, snapshot.data.marketWatch, streamHasNewerSeq)
          : snapshot.data.marketWatch,
        selectedInstrumentId: validSelection
          ? current.selectedInstrumentId
          : snapshot.data.selectedInstrumentId,
        book: snapshot.data.book,
        trades: preserveStreamState
          ? mergeTradesBySequence(current.trades.filter(trade => trade.instrumentId === snapshot.data.selectedInstrumentId), snapshot.data.trades)
          : snapshot.data.trades,
        activity: preserveStreamState
          ? mergeActivityBySequence(current.activity, snapshot.data.activity)
          : snapshot.data.activity,
        lastEventSeq: snapshot.mode === "v1" ? nextLastEventSeq : current.lastEventSeq,
        ...(snapshot.mode === "legacy" ? { ...emptyOptional, optionalStatus: {} } : {}),
        mode: snapshot.mode,
        connected: true,
        streamConnected: snapshot.mode === "v1" ? current.streamConnected : false,
        health: snapshot.health,
        lastUpdated: Date.now(),
        lastV1ProbeAt: snapshot.probedV1 ? probeTimestamp : current.lastV1ProbeAt,
        replayGapDetected: startingGap !== gapGeneration,
        error: null,
      });
      if (snapshot.mode === "v1") await get().refreshOptional(Boolean(options?.forceV1Probe || initialState.mode !== "v1"));
    } catch (error) {
      if (get().selectedInstrumentId !== initialState.selectedInstrumentId) return;
      optionalGeneration++;
      set({
        ...emptyOptional, optionalStatus: {},
        marketWatch: get().marketWatch.map(row => ({ ...row, quality: "DISCONNECTED" })),
        mode: "disconnected",
        connected: false,
        streamConnected: false,
        error: error instanceof Error ? error.message : "Could not load BASALT state",
        health: { state: "ERROR", version: null, storage: null, message: "API unavailable" },
      });
    } finally {
      refreshing = false;
      const next = followUp;
      followUp = undefined;
      if (next) await get().refresh(next);
    }
  },
  refreshOptional: async (force = false) => {
    if (get().mode !== "v1") return;
    // A command-triggered refresh can overtake a poll in the same session.
    const generation = ++optionalGeneration;
    const endpoints = [
      ["strategies", "/api/v1/strategies"],
      ["portfolio", "/api/v1/portfolio/1"],
      ["risk", "/api/v1/risk/1"],
      ["datasets", "/api/v1/datasets"],
      ["systemMetrics", "/api/v1/system/metrics"],
    ] as const;
    const statuses = { ...get().optionalStatus };
    const patch: Partial<WorkstationStore> = {};
    // A superseding poll must inherit a requested retry until one batch commits.
    if (force) lastOptionalProbe = Number.NEGATIVE_INFINITY;
    const probeMissing = Date.now() - lastOptionalProbe >= V1_REPROBE_INTERVAL_MS;
    await Promise.all(endpoints.map(async ([key, path]) => {
      if (key === "datasets" && get().health?.backtestsAvailable === false) {
        patch.datasets = [];
        // Probe immediately if a later health check advertises backtests.
        delete statuses.datasets;
        return;
      }
      if (statuses[key] === "unavailable" && !probeMissing) return;
      try {
        const value = objectValue(await fetchOptional(path));
        if (!value) throw new Error("Missing response object");
        if (key === "strategies") {
          patch.strategies = catalog(value.strategies, strategyRow);
        } else if (key === "datasets") {
          patch.datasets = catalog(value.datasets, datasetRow);
        } else if (key === "portfolio") {
          if (!Array.isArray(value.positions) || !value.positions.every(row => typeof row?.instrumentId === "string")) {
            throw new Error("Missing portfolio positions");
          }
          patch.portfolio = value as unknown as WorkstationStore["portfolio"];
        } else if (key === "risk") {
          if (!isRiskSummary(value)) throw new Error("Invalid risk snapshot");
          patch.risk = value;
        } else {
          const systemMetrics = parseSystemMetrics(value);
          if (!systemMetrics) throw new Error("Missing telemetry");
          patch.systemMetrics = systemMetrics;
        }
        statuses[key] = "ready";
      } catch {
        if (key === "strategies") patch.strategies = emptyOptional.strategies;
        else if (key === "datasets") patch.datasets = emptyOptional.datasets;
        else if (key === "portfolio") patch.portfolio = emptyOptional.portfolio;
        else if (key === "risk") patch.risk = emptyOptional.risk;
        else patch.systemMetrics = emptyOptional.systemMetrics;
        statuses[key] = "unavailable";
      }
    }));
    if (get().mode !== "v1" || optionalGeneration !== generation) return;
    if (probeMissing) lastOptionalProbe = Date.now();
    set({ ...patch, optionalStatus: statuses });
  },
  setStreamConnected: (streamConnected) => set({ streamConnected }),
  applyStreamFrames: (frames) => set((state) => {
    let trades = state.trades;
    let activity = state.activity;
    let systemMetrics = state.systemMetrics;
    let health = state.health;
    let lastEventSeq = state.lastEventSeq;
    let replayGapDetected = state.replayGapDetected;
    let streamEvents: StreamEvent[] | null = null;
    let quotePatches: Map<string, Partial<MarketRow>> | null = null;
    let seenTradeIds: Set<number> | null = null;
    let applied = false;

    for (const frame of frames) {
      const event = streamEvent(frame);
      if (!event) continue;
      const payload = event.payload;
      if (event.eventSeq !== null) {
        if (event.eventSeq <= lastEventSeq && event.type !== "replay_gap") continue;
        lastEventSeq = Math.max(lastEventSeq, event.eventSeq);
      }
      applied = true;
      if (!streamEvents) streamEvents = [...state.streamEvents];
      streamEvents.push(event);

      if (event.type === "replay_gap") {
        replayGapDetected = true;
        activity = [...activity, {
          eventSeq: event.eventSeq ?? lastEventSeq,
          action: "STREAM_GAP",
          status: "SNAPSHOT_REQUIRED",
          message: "The stream reported a sequence gap; a REST snapshot is being requested.",
          eventTimeNs: event.eventTimeNs,
        }].slice(-ACTIVITY_CAPACITY);
      } else if (event.type === "quote" && event.instrumentId !== null) {
        if (!quotePatches) quotePatches = new Map();
        const patch = quotePatches.get(event.instrumentId) ?? {};
        const receiveTimeNs = numberValue(frame.receive_time_ns);
        if (payload.price_unit === "TICKS" || payload.price_unit === "MICRO_INR") patch.priceUnit = payload.price_unit;
        if ("last_price_micro" in payload) patch.lastPrice = numberValue(payload.last_price_micro);
        if ("bid_micro" in payload) patch.bidPrice = numberValue(payload.bid_micro);
        if ("ask_micro" in payload) patch.askPrice = numberValue(payload.ask_micro);
        if ("spread_micro" in payload) patch.spread = numberValue(payload.spread_micro);
        if ("volume" in payload) patch.volume = numberValue(payload.volume);
        if (event.source !== null) patch.source = event.source;
        if (event.quality !== null) patch.quality = event.quality;
        if (event.eventTimeNs !== null) patch.eventTimeNs = event.eventTimeNs;
        if (receiveTimeNs !== null) patch.receiveTimeNs = receiveTimeNs;
        quotePatches.set(event.instrumentId, patch);
      } else if (event.type === "execution" && event.instrumentId !== null) {
        if (state.selectedInstrumentId !== null && event.instrumentId !== state.selectedInstrumentId) continue;
        const tradeId = numberValue(payload.execution_id ?? payload.trade_id);
        const price = numberValue(payload.price_micro ?? payload.price);
        const quantity = numberValue(payload.quantity);
        const aggressorSide = payload.aggressor_side;
        if (tradeId !== null && price !== null && quantity !== null &&
            (aggressorSide === "BUY" || aggressorSide === "SELL")) {
          if (!seenTradeIds) seenTradeIds = new Set(trades.map((item) => item.tradeId));
          if (seenTradeIds.has(tradeId)) continue;
          seenTradeIds.add(tradeId);
          const trade: TradeRecord = {
            tradeId,
            instrumentId: event.instrumentId,
            price,
            priceUnit: payload.price_unit === "TICKS" ? "TICKS" : "MICRO_INR",
            quantity,
            buyOrderId: numberValue(payload.buy_order_id) ?? 0,
            sellOrderId: numberValue(payload.sell_order_id) ?? 0,
            aggressorSide,
            eventTimeNs: event.eventTimeNs,
            model: typeof payload.execution_model === "string" ? payload.execution_model : "PAPER",
          };
          trades = [...trades, trade].slice(-TRADE_CAPACITY);
        }
      } else if (event.type === "order" || event.type === "feed_status" || event.type === "error") {
        const status = typeof payload.status === "string" ? payload.status : event.type.toUpperCase();
        const orderId = idValue(payload.order_id);
        const message = typeof payload.message === "string"
          ? payload.message
          : `${event.type.replaceAll("_", " ")} ${orderId !== null ? `#${orderId}` : "event"}`;
        const record: ActivityRecord = {
          eventSeq: event.eventSeq ?? lastEventSeq,
          action: event.type.toUpperCase(),
          status,
          message,
          eventTimeNs: event.eventTimeNs,
        };
        activity = [...activity, record].slice(-ACTIVITY_CAPACITY);
        if (event.type === "feed_status" && (status === "OK" || status === "DEGRADED")) {
          health = { ...(health ?? { version: null, storage: null }), state: status, message };
        }
      } else if (event.type === "system_metrics") {
        systemMetrics = parseSystemMetrics(payload) ?? systemMetrics;
      }
    }

    if (!applied) return state;
    const marketWatch = quotePatches
      ? state.marketWatch.map((row) => {
          const patch = quotePatches!.get(row.instrumentId);
          return patch ? { ...row, ...patch } : row;
        })
      : state.marketWatch;

    return {
      marketWatch,
      trades,
      activity,
      systemMetrics,
      health,
      lastEventSeq,
      replayGapDetected,
      streamEvents: (streamEvents ?? state.streamEvents).slice(-STREAM_EVENT_CAPACITY),
      lastUpdated: Date.now(),
    };
  }),
  markReplayGap: () => {
    gapGeneration++;
    set((state) => ({
    replayGapDetected: true,
    activity: [...state.activity, {
      eventSeq: state.lastEventSeq,
      action: "STREAM_GAP",
      status: "SNAPSHOT_REQUIRED",
      message: "The stream buffer overflowed or contained an invalid frame; a REST snapshot is being requested.",
      eventTimeNs: null,
    }].slice(-ACTIVITY_CAPACITY),
    }));
  },
  setSelectedInstrument: (selectedInstrumentId) => {
    if (selectedInstrumentId !== get().selectedInstrumentId) {
      set({ selectedInstrumentId, book: null, trades: [] });
      void get().refresh({ reconcile: true });
    }
  },
}));
