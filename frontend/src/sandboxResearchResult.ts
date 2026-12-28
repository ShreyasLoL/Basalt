import { validSandboxId, type SandboxAmount } from "./sandboxAmount";
import type { EquityPoint } from "./SandboxEquityChart";

type Fill = { execution_id: string; order_id: string; time_ns: string; side: "BUY" | "SELL"; price_research_units: string; quantity: string; fee_research_units: string };
type Signal = { event_sequence: string; time_ns: string; signal_id: string; reason: string; side: "BUY" | "SELL"; quantity: string; reference_price_research_units: string; approved: boolean; risk_code: string };
type Metric = { name: string; value: string | null; status: string; units: string; amount_research_units: string | null };
export type ImportedHistoryResult = { history_source: string; history_file_sha256: string; world_id: string; world_revision: string; instrument_id: string; currency: string; world_durable: boolean; storage_uncertain: boolean; bar_count: number; valid: boolean; invalid_reason: string; execution_count: number; final_equity_research_units: string | null; dataset_sha256: string; output_sha256: string; fast_period: number; slow_period: number; order_quantity: number; slippage_ticks: number; fee_basis_points: number; initial_cash_research_units: string; [key: string]: unknown };
export type ResearchResult = { environment: string; world_id: string; world_revision: number; world_durable?: boolean; storage_uncertain?: boolean; instrument_id: SandboxAmount; currency: string; saved_run_id?: string; archive_view_normalized?: boolean; imported?: boolean; imported_file_sha256?: string; import_check?: { input_events_match: boolean; output_match: boolean; assumptions_match: boolean; displayed_results_match: boolean };
  seed: string; source: string; strategy: string; fast_period: number; slow_period: number; order_quantity: number; slippage_ticks: number; fee_basis_points: number; price_scale: number; cost_model: string; execution_model: string; test_start_ns: string; test_end_ns: string; bar_count: number; test_bar_count: number; empty_intervals_between_bars: number; history_truncated: boolean;
  dataset_sha256: string; dataset_csv: string; output_sha256: string; manifest_json: string; manifest_sha256: string; valid: boolean; invalid_reason: string; execution_count: number;
  final_equity_research_units: string | null; total_fees_research_units: string; slippage_cost_research_units: string; initial_cash_research_units: string; equity_curve: EquityPoint[]; fills: Fill[]; signals: Signal[]; metrics: Metric[]; warnings: string[] };

function safeNumbers(value: unknown): boolean {
  if (typeof value === "number") return Number.isSafeInteger(value);
  if (Array.isArray(value)) return value.every(safeNumbers);
  if (value && typeof value === "object") return Object.values(value).every(safeNumbers);
  return true;
}

function validFinalEquity(value: unknown) {
  return value === null || (typeof value === "string" && /^-?\d+$/.test(value));
}

export function validateImportedHistoryResult(result: ImportedHistoryResult) {
  if (!result || !safeNumbers(result) || result.history_source !== "IMPORTED_UNAUTHENTICATED_BUNDLE" ||
      typeof result.history_file_sha256 !== "string" || !/^[0-9a-f]{64}$/.test(result.history_file_sha256) ||
      typeof result.world_id !== "string" || !result.world_id || typeof result.currency !== "string" || !result.currency ||
      ![result.world_revision, result.instrument_id].every(value => typeof value === "string" && /^(0|[1-9]\d{0,19})$/.test(value) && BigInt(value) <= 18446744073709551615n) || result.instrument_id === "0" ||
      ![result.dataset_sha256, result.output_sha256].every(value => typeof value === "string" && /^[0-9a-f]{64}$/.test(value)) ||
      typeof result.world_durable !== "boolean" || typeof result.storage_uncertain !== "boolean" || (result.storage_uncertain && !result.world_durable) ||
      !Number.isSafeInteger(result.bar_count) || result.bar_count < 5 || result.bar_count > 1000 || !Number.isSafeInteger(result.execution_count) || result.execution_count < 0 ||
      typeof result.valid !== "boolean" || typeof result.invalid_reason !== "string" || !validFinalEquity(result.final_equity_research_units) ||
      ![result.fast_period, result.slow_period, result.order_quantity, result.slippage_ticks, result.fee_basis_points].every(Number.isSafeInteger) ||
      result.fast_period < 1 || result.fast_period >= result.slow_period || result.slow_period > 1000 || result.order_quantity < 1 || result.order_quantity > 100 || result.slippage_ticks < 0 || result.slippage_ticks > 10 || result.fee_basis_points < 0 || result.fee_basis_points > 1000 ||
      typeof result.initial_cash_research_units !== "string" || !/^[1-9]\d{0,10}$/.test(result.initial_cash_research_units) || BigInt(result.initial_cash_research_units) > 10_000_000_000n || BigInt(result.initial_cash_research_units) % 10000n !== 0n)
    throw new Error("The imported history result cannot be displayed safely.");
}

export function validateResearchResult(result: ResearchResult, worldId: string, instrument: SandboxAmount, currency: string) {
  if ((result?.world_durable !== undefined && typeof result.world_durable !== "boolean") ||
      (result?.storage_uncertain !== undefined && typeof result.storage_uncertain !== "boolean") ||
      (result?.archive_view_normalized !== undefined && result.archive_view_normalized !== true) ||
      (result?.storage_uncertain === true && result.world_durable === false)) throw new Error("Research result cannot be displayed safely.");
  if (!result || !safeNumbers(result) || result.environment !== "SANDBOX" || result.world_id !== worldId || !validSandboxId(result.instrument_id) || String(result.instrument_id) !== String(instrument) ||
          (result.imported !== undefined && (result.imported !== true || typeof result.imported_file_sha256 !== "string" || !/^[0-9a-f]{64}$/.test(result.imported_file_sha256))) ||
          (result.import_check !== undefined && (!result.imported || !result.import_check || ![result.import_check.input_events_match, result.import_check.output_match, result.import_check.assumptions_match, result.import_check.displayed_results_match].every(value => typeof value === "boolean"))) ||
          ![result.world_revision, result.bar_count, result.test_bar_count, result.empty_intervals_between_bars, result.execution_count].every(value => Number.isSafeInteger(value) && value >= 0) ||
          typeof result.valid !== "boolean" || typeof result.history_truncated !== "boolean" || typeof result.dataset_sha256 !== "string" ||
          typeof result.dataset_csv !== "string" || !result.dataset_csv.startsWith("open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n") || typeof result.output_sha256 !== "string" || typeof result.manifest_json !== "string" || typeof result.manifest_sha256 !== "string" || result.currency !== currency || typeof result.invalid_reason !== "string" ||
          result.source !== "SYNTHETIC_VIRTUAL_TIME" || result.strategy !== "SMA_CROSSOVER" || result.cost_model !== (result.fee_basis_points > 0 ? "SYNTHETIC_BPS_FEES_FIXED_TICK_SLIPPAGE" : result.slippage_ticks === 0 ? "ZERO_FEES_ZERO_SLIPPAGE" : "ZERO_FEES_FIXED_TICK_SLIPPAGE") || result.execution_model !== "NEXT_BAR_OPEN" ||
          ![result.fast_period, result.slow_period, result.order_quantity, result.price_scale].every(value => Number.isSafeInteger(value) && value > 0) || result.fast_period >= result.slow_period || result.slow_period > 1000 || result.order_quantity > 100 || result.price_scale !== 10000 || !Number.isSafeInteger(result.fee_basis_points) || result.fee_basis_points < 0 || result.fee_basis_points > 1000 || !Number.isSafeInteger(result.slippage_ticks) || result.slippage_ticks < 0 || result.slippage_ticks > 10 ||
          ![result.seed, result.test_start_ns, result.test_end_ns, result.initial_cash_research_units, result.total_fees_research_units, result.slippage_cost_research_units].every(value => typeof value === "string" && /^\d+$/.test(value)) ||
          !validFinalEquity(result.final_equity_research_units) ||
          (result.saved_run_id !== undefined && (typeof result.saved_run_id !== "string" || !/^[0-9a-f]{64}$/.test(result.saved_run_id))) ||
          !Array.isArray(result.equity_curve) || !result.equity_curve.every(point => point && typeof point.time_ns === "string" && /^\d+$/.test(point.time_ns) && typeof point.equity_research_units === "string" && /^-?\d+$/.test(point.equity_research_units)) ||
          !Array.isArray(result.fills) || result.fills.length !== result.execution_count || !result.fills.every(fill => fill && ["BUY", "SELL"].includes(fill.side) && [fill.execution_id, fill.order_id, fill.time_ns, fill.price_research_units, fill.quantity, fill.fee_research_units].every(value => typeof value === "string" && /^\d+$/.test(value))) ||
          !Array.isArray(result.signals) || !result.signals.every(signal => signal && ["BUY", "SELL"].includes(signal.side) && typeof signal.approved === "boolean" && [signal.signal_id, signal.reason, signal.risk_code].every(value => typeof value === "string") && [signal.event_sequence, signal.time_ns, signal.quantity, signal.reference_price_research_units].every(value => typeof value === "string" && /^\d+$/.test(value))) ||
          !Array.isArray(result.metrics) || !result.metrics.every(metric => metric && typeof metric.name === "string" && typeof metric.status === "string" && typeof metric.units === "string" && (metric.value === null || (typeof metric.value === "string" && /^-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?$/.test(metric.value))) && (metric.amount_research_units === null || (typeof metric.amount_research_units === "string" && /^-?\d+$/.test(metric.amount_research_units)))) ||
          !Array.isArray(result.warnings) || !result.warnings.every(warning => typeof warning === "string"))
    throw new Error("Research result cannot be displayed safely.");
  const cash = BigInt(result.initial_cash_research_units);
  if (cash <= 0n || cash > 10_000_000_000n || cash % 10000n !== 0n) throw new Error("Research result cannot be displayed safely.");
}

export function testReturn(initial: string, final: string | null): { change: string; percent: string } | null {
  if (!/^\d+$/.test(initial) || !final || !/^-?\d+$/.test(final)) return null;
  const start = BigInt(initial);
  if (start === 0n) return null;
  const change = BigInt(final) - start;
  const absolute = change < 0n ? -change : change;
  const hundredths = (absolute * 10000n + start / 2n) / start;
  const sign = change < 0n ? "-" : change > 0n ? "+" : "";
  return { change: `${sign}${absolute}`, percent: `${sign}${hundredths / 100n}.${String(hundredths % 100n).padStart(2, "0")}%` };
}
