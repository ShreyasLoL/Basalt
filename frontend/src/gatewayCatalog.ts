import { isGatewayId } from "./api";
import { isDataSource, isFeedQuality, type DashboardState, type FeedQualityState } from "./types";

export interface Provider {
  id: string;
  name: string;
  state: string;
  source: string;
  quality: FeedQualityState;
  subscriptions?: number;
}

function catalog<T>(rows: unknown, read: (row: Record<string, unknown>, id: string) => T): T[] {
  if (!Array.isArray(rows)) throw new Error("Missing catalog rows");
  const ids = new Set<string>();
  return rows.map(value => {
    if (!value || typeof value !== "object" || Array.isArray(value)) throw new Error("Invalid catalog entry");
    const row: Record<string, unknown> = value;
    if (!isGatewayId(row.id) || ids.has(row.id)) throw new Error("Ambiguous catalog ID");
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
  const { label, license, range, hash, source } = row;
  if (!isDataSource(source) || typeof label !== "string" || !label.trim() || typeof license !== "string" ||
      typeof range !== "string" || typeof hash !== "string") throw new Error("Invalid dataset metadata");
  return { id, label, source, license, range, hash };
}

export function strategyInventory(rows: unknown) {
  return catalog(rows, strategyRow);
}

export function datasetInventory(rows: unknown) {
  return catalog(rows, datasetRow);
}

export function providerInventory(rows: unknown): Provider[] {
  return catalog(rows, ({ name, state, source, quality, subscriptions }, id) => {
    if (typeof name !== "string" || typeof state !== "string" || typeof source !== "string" ||
        !isFeedQuality(quality) || (subscriptions != null && (typeof subscriptions !== "number" ||
        !Number.isSafeInteger(subscriptions) || subscriptions < 0))) {
      throw new Error("Invalid provider inventory");
    }
    // Project only public display fields, even when a gateway returns extra data.
    return { id, name, state, source, quality, subscriptions: subscriptions ?? undefined };
  });
}
