import { DEFAULT_PAPER_ACCOUNT, isGatewayId } from "./api";
import type { DashboardState, RiskSummary } from "./types";

export const portfolioPath = "/api/v1/portfolio/" + DEFAULT_PAPER_ACCOUNT;
export const riskPath = "/api/v1/risk/" + DEFAULT_PAPER_ACCOUNT;

function money(value: unknown): number | null {
  if (value == null) return null;
  if (typeof value !== "number" || !Number.isSafeInteger(value)) throw new Error("Invalid portfolio amount");
  return value;
}

export function portfolioSnapshot(value: Record<string, unknown>): NonNullable<DashboardState["portfolio"]> {
  if (value.accountId !== DEFAULT_PAPER_ACCOUNT || !Array.isArray(value.positions)) {
    throw new Error("Missing or mismatched portfolio");
  }
  const ids = new Set<string>();
  const positions = value.positions.map(row => {
    const { instrumentId, quantity, averageCostMicro, markMicro, markSource } = row ?? {};
    if (!isGatewayId(instrumentId) || ids.has(instrumentId) ||
        !Number.isSafeInteger(quantity) || !Number.isSafeInteger(averageCostMicro) ||
        (markSource != null && typeof markSource !== "string")) throw new Error("Invalid portfolio position");
    ids.add(instrumentId);
    return { instrumentId, quantity, averageCostMicro, markMicro: money(markMicro), markSource: markSource ?? null };
  });
  return {
    accountId: value.accountId, positions,
    cashMicro: money(value.cashMicro), equityMicro: money(value.equityMicro),
    realizedPnlMicro: money(value.realizedPnlMicro), unrealizedPnlMicro: money(value.unrealizedPnlMicro),
    feesMicro: money(value.feesMicro),
  };
}

export function isRiskSummary(value: Record<string, unknown>): value is Record<string, unknown> & RiskSummary {
  const measurement = (item: unknown) => item === null || Number.isFinite(item);
  return (value.accountId === undefined || value.accountId === DEFAULT_PAPER_ACCOUNT) &&
    typeof value.killSwitch === "boolean" &&
    Array.isArray(value.limits) && value.limits.every(row =>
      typeof row?.name === "string" && typeof row.unit === "string" &&
      measurement(row.used) && measurement(row.limit)) &&
    Array.isArray(value.rejections) && value.rejections.every(row =>
      typeof row?.code === "string" && typeof row.message === "string" &&
      Number.isSafeInteger(row.eventSeq) && row.eventSeq >= 0);
}
