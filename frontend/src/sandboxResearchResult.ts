import { validSandboxAmount, validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { isSha256 } from "./researchIntegrity";
import type { EquityPoint } from "./SandboxEquityChart";

type ImportCheck = {
  input_events_match: boolean;
  output_match: boolean;
  assumptions_match: boolean;
  displayed_results_match: boolean;
};

type Fill = {
  execution_id: string;
  order_id: string;
  time_ns: string;
  side: "BUY" | "SELL";
  price_research_units: string;
  quantity: string;
  fee_research_units: string;
};

type Signal = {
  event_sequence: string;
  time_ns: string;
  signal_id: string;
  reason: string;
  side: "BUY" | "SELL";
  quantity: string;
  reference_price_research_units: string;
  approved: boolean;
  risk_code: string;
};

type Metric = {
  name: string;
  value: string | null;
  status: string;
  units: string;
  amount_research_units: string | null;
};

type CommonResult = {
  world_id: string;
  currency: string;
  bar_count: number;
  valid: boolean;
  invalid_reason: string;
  execution_count: number;
  final_equity_research_units: string | null;
  dataset_sha256: string;
  output_sha256: string;
  fast_period: number;
  slow_period: number;
  order_quantity: number;
  slippage_ticks: number;
  fee_basis_points: number;
  initial_cash_research_units: string;
};

export type ImportedHistoryResult = CommonResult & {
  history_source: string;
  history_file_sha256: string;
  world_revision: string;
  instrument_id: string;
  world_durable: boolean;
  storage_uncertain: boolean;
  [key: string]: unknown;
};

export type ResearchResult = CommonResult & {
  environment: string;
  world_revision: number;
  world_durable?: boolean;
  storage_uncertain?: boolean;
  instrument_id: SandboxAmount;
  saved_run_id?: string;
  archive_view_normalized?: boolean;
  imported?: boolean;
  imported_file_sha256?: string;
  import_check?: ImportCheck;
  seed: string;
  source: string;
  strategy: string;
  price_scale: number;
  cost_model: string;
  execution_model: string;
  test_start_ns: string;
  test_end_ns: string;
  test_bar_count: number;
  empty_intervals_between_bars: number;
  history_truncated: boolean;
  dataset_csv: string;
  manifest_json: string;
  manifest_sha256: string;
  total_fees_research_units: string;
  slippage_cost_research_units: string;
  equity_curve: EquityPoint[];
  fills: Fill[];
  signals: Signal[];
  metrics: Metric[];
  warnings: string[];
};

function safeNumbers(value: unknown): boolean {
  if (typeof value === "number") return Number.isSafeInteger(value);
  if (Array.isArray(value)) return value.every(safeNumbers);
  if (value && typeof value === "object") return Object.values(value).every(safeNumbers);
  return true;
}

function unsignedText(value: unknown) {
  return typeof value === "string" && /^\d+$/.test(value);
}

function signedText(value: unknown) {
  return typeof value === "string" && /^-?\d+$/.test(value);
}

function validCommonResult(result: CommonResult) {
  const { fast_period, slow_period, order_quantity, slippage_ticks, fee_basis_points } = result;
  const cash = result.initial_cash_research_units;
  return safeNumbers(result) &&
    typeof result.world_id === "string" && result.world_id.length > 0 &&
    typeof result.currency === "string" && result.currency.length > 0 &&
    isSha256(result.dataset_sha256) && isSha256(result.output_sha256) &&
    Number.isSafeInteger(result.bar_count) && result.bar_count >= 0 &&
    Number.isSafeInteger(result.execution_count) && result.execution_count >= 0 &&
    typeof result.valid === "boolean" && typeof result.invalid_reason === "string" &&
    (result.final_equity_research_units === null || signedText(result.final_equity_research_units)) &&
    [fast_period, slow_period, order_quantity, slippage_ticks, fee_basis_points].every(Number.isSafeInteger) &&
    fast_period >= 1 && fast_period < slow_period && slow_period <= 1000 &&
    order_quantity >= 1 && order_quantity <= 100 &&
    slippage_ticks >= 0 && slippage_ticks <= 10 &&
    fee_basis_points >= 0 && fee_basis_points <= 1000 &&
    typeof cash === "string" && /^[1-9]\d{0,10}$/.test(cash) &&
    BigInt(cash) <= 10_000_000_000n && BigInt(cash) % 10000n === 0n;
}

export function validateImportedHistoryResult(result: ImportedHistoryResult) {
  if (!result || !validCommonResult(result) ||
      result.history_source !== "IMPORTED_UNAUTHENTICATED_BUNDLE" || !isSha256(result.history_file_sha256) ||
      typeof result.world_revision !== "string" || !validSandboxAmount(result.world_revision) ||
      typeof result.instrument_id !== "string" || !validSandboxId(result.instrument_id) ||
      typeof result.world_durable !== "boolean" || typeof result.storage_uncertain !== "boolean" ||
      (result.storage_uncertain && !result.world_durable) || result.bar_count < 5 || result.bar_count > 1000) {
    throw new Error("The imported history result cannot be displayed safely.");
  }
}

function validProvenance(result: ResearchResult) {
  const check = result.import_check;
  return (result.world_durable === undefined || typeof result.world_durable === "boolean") &&
    (result.storage_uncertain === undefined || typeof result.storage_uncertain === "boolean") &&
    !(result.storage_uncertain === true && result.world_durable === false) &&
    (result.archive_view_normalized === undefined || result.archive_view_normalized === true) &&
    (result.saved_run_id === undefined || isSha256(result.saved_run_id)) &&
    (result.imported === undefined || (result.imported === true && isSha256(result.imported_file_sha256))) &&
    (check === undefined || (result.imported && check &&
      [check.input_events_match, check.output_match, check.assumptions_match, check.displayed_results_match]
        .every(value => typeof value === "boolean")));
}

function validFill(fill: Fill) {
  return fill && ["BUY", "SELL"].includes(fill.side) &&
    [fill.execution_id, fill.order_id, fill.time_ns, fill.price_research_units, fill.quantity,
      fill.fee_research_units].every(unsignedText);
}

function validSignal(signal: Signal) {
  return signal && ["BUY", "SELL"].includes(signal.side) && typeof signal.approved === "boolean" &&
    [signal.signal_id, signal.reason, signal.risk_code].every(value => typeof value === "string") &&
    [signal.event_sequence, signal.time_ns, signal.quantity, signal.reference_price_research_units].every(unsignedText);
}

function validMetric(metric: Metric) {
  return metric && typeof metric.name === "string" && typeof metric.status === "string" &&
    typeof metric.units === "string" &&
    (metric.value === null || (typeof metric.value === "string" &&
      /^-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?$/.test(metric.value))) &&
    (metric.amount_research_units === null || signedText(metric.amount_research_units));
}

function validSeries(result: ResearchResult) {
  return Array.isArray(result.equity_curve) &&
    result.equity_curve.every(point => point && unsignedText(point.time_ns) && signedText(point.equity_research_units)) &&
    Array.isArray(result.fills) && result.fills.length === result.execution_count && result.fills.every(validFill) &&
    Array.isArray(result.signals) && result.signals.every(validSignal) &&
    Array.isArray(result.metrics) && result.metrics.every(validMetric) &&
    Array.isArray(result.warnings) && result.warnings.every(warning => typeof warning === "string");
}

function expectedCostModel(result: ResearchResult) {
  if (result.fee_basis_points > 0) return "SYNTHETIC_BPS_FEES_FIXED_TICK_SLIPPAGE";
  return result.slippage_ticks === 0 ? "ZERO_FEES_ZERO_SLIPPAGE" : "ZERO_FEES_FIXED_TICK_SLIPPAGE";
}

export function validateResearchResult(
  result: ResearchResult, worldId: string, instrument: SandboxAmount, currency: string,
) {
  if (!result || !validCommonResult(result) || !validProvenance(result) ||
      result.environment !== "SANDBOX" || result.world_id !== worldId || result.currency !== currency ||
      !validSandboxId(result.instrument_id) || String(result.instrument_id) !== String(instrument) ||
      ![result.world_revision, result.test_bar_count, result.empty_intervals_between_bars]
        .every(value => Number.isSafeInteger(value) && value >= 0) ||
      typeof result.history_truncated !== "boolean" ||
      typeof result.dataset_csv !== "string" ||
      !result.dataset_csv.startsWith("open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n") ||
      typeof result.manifest_json !== "string" || !isSha256(result.manifest_sha256) ||
      result.source !== "SYNTHETIC_VIRTUAL_TIME" || result.strategy !== "SMA_CROSSOVER" ||
      result.cost_model !== expectedCostModel(result) || result.execution_model !== "NEXT_BAR_OPEN" ||
      result.price_scale !== 10000 ||
      ![result.seed, result.test_start_ns, result.test_end_ns, result.total_fees_research_units,
        result.slippage_cost_research_units].every(unsignedText) || !validSeries(result)) {
    throw new Error("Research result cannot be displayed safely.");
  }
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
