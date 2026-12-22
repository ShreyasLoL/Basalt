import { useEffect, useRef, useState } from "react";
import { fetchSandbox } from "./sandboxApi";
import { validSandboxId, type SandboxAmount } from "./sandboxAmount";
import { SandboxEquityChart, type EquityPoint } from "./SandboxEquityChart";
import { verifyResearchIntegrity } from "./researchIntegrity";

type Fill = { execution_id: string; order_id: string; time_ns: string; side: "BUY" | "SELL"; price_research_units: string; quantity: string; fee_research_units: string };
type Signal = { event_sequence: string; time_ns: string; signal_id: string; reason: string; side: "BUY" | "SELL"; quantity: string; reference_price_research_units: string; approved: boolean; risk_code: string };
type Metric = { name: string; value: string | null; status: string; units: string; amount_research_units: string | null };
type ImportedHistoryResult = { history_source: string; history_file_sha256: string; world_id: string; world_revision: string; instrument_id: string; currency: string; world_durable: boolean; storage_uncertain: boolean; bar_count: number; valid: boolean; invalid_reason: string; execution_count: number; final_equity_research_units: string | null; dataset_sha256: string; output_sha256: string; fast_period: number; slow_period: number; order_quantity: number; slippage_ticks: number; fee_basis_points: number; initial_cash_research_units: string; [key: string]: unknown };
type ResearchResult = { environment: string; world_id: string; world_revision: number; world_durable?: boolean; storage_uncertain?: boolean; instrument_id: SandboxAmount; currency: string; saved_run_id?: string; archive_view_normalized?: boolean; imported?: boolean; imported_file_sha256?: string; import_check?: { input_events_match: boolean; output_match: boolean; assumptions_match: boolean; displayed_results_match: boolean };
  seed: string; source: string; strategy: string; fast_period: number; slow_period: number; order_quantity: number; slippage_ticks: number; fee_basis_points: number; price_scale: number; cost_model: string; execution_model: string; test_start_ns: string; test_end_ns: string; bar_count: number; test_bar_count: number; empty_intervals_between_bars: number; history_truncated: boolean;
  dataset_sha256: string; dataset_csv: string; output_sha256: string; manifest_json: string; manifest_sha256: string; valid: boolean; invalid_reason: string; execution_count: number;
  final_equity_research_units: string | null; total_fees_research_units: string; slippage_cost_research_units: string; initial_cash_research_units: string; equity_curve: EquityPoint[]; fills: Fill[]; signals: Signal[]; metrics: Metric[]; warnings: string[] };

const numberFormat = new Intl.NumberFormat();
function safeNumbers(value: unknown): boolean {
  if (typeof value === "number") return Number.isSafeInteger(value);
  if (Array.isArray(value)) return value.every(safeNumbers);
  if (value && typeof value === "object") return Object.values(value).every(safeNumbers);
  return true;
}

function validateImportedHistoryResult(result: ImportedHistoryResult) {
  if (!result || !safeNumbers(result) || result.history_source !== "IMPORTED_UNAUTHENTICATED_BUNDLE" ||
      typeof result.history_file_sha256 !== "string" || !/^[0-9a-f]{64}$/.test(result.history_file_sha256) ||
      typeof result.world_id !== "string" || !result.world_id || typeof result.currency !== "string" || !result.currency ||
      ![result.world_revision, result.instrument_id].every(value => typeof value === "string" && /^(0|[1-9]\d{0,19})$/.test(value) && BigInt(value) <= 18446744073709551615n) || result.instrument_id === "0" ||
      ![result.dataset_sha256, result.output_sha256].every(value => typeof value === "string" && /^[0-9a-f]{64}$/.test(value)) ||
      typeof result.world_durable !== "boolean" || typeof result.storage_uncertain !== "boolean" || (result.storage_uncertain && !result.world_durable) ||
      !Number.isSafeInteger(result.bar_count) || result.bar_count < 5 || result.bar_count > 1000 || !Number.isSafeInteger(result.execution_count) || result.execution_count < 0 ||
      typeof result.valid !== "boolean" || typeof result.invalid_reason !== "string" || (result.final_equity_research_units !== null && (typeof result.final_equity_research_units !== "string" || !/^-?\d+$/.test(result.final_equity_research_units))) ||
      ![result.fast_period, result.slow_period, result.order_quantity, result.slippage_ticks, result.fee_basis_points].every(Number.isSafeInteger) ||
      result.fast_period < 1 || result.fast_period >= result.slow_period || result.slow_period > 1000 || result.order_quantity < 1 || result.order_quantity > 100 || result.slippage_ticks < 0 || result.slippage_ticks > 10 || result.fee_basis_points < 0 || result.fee_basis_points > 1000 ||
      typeof result.initial_cash_research_units !== "string" || !/^[1-9]\d{0,10}$/.test(result.initial_cash_research_units) || BigInt(result.initial_cash_research_units) > 10_000_000_000n || BigInt(result.initial_cash_research_units) % 10000n !== 0n)
    throw new Error("The imported history result cannot be displayed safely.");
}

function validateResearchResult(result: ResearchResult, worldId: string, instrument: SandboxAmount, currency: string) {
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
          (result.final_equity_research_units !== null && typeof result.final_equity_research_units !== "string") ||
          !Array.isArray(result.equity_curve) || !result.equity_curve.every(point => point && typeof point.time_ns === "string" && /^\d+$/.test(point.time_ns) && typeof point.equity_research_units === "string" && /^-?\d+$/.test(point.equity_research_units)) ||
          !Array.isArray(result.fills) || result.fills.length !== result.execution_count || !result.fills.every(fill => fill && ["BUY", "SELL"].includes(fill.side) && [fill.execution_id, fill.order_id, fill.time_ns, fill.price_research_units, fill.quantity, fill.fee_research_units].every(value => typeof value === "string" && /^\d+$/.test(value))) ||
          !Array.isArray(result.signals) || !result.signals.every(signal => signal && ["BUY", "SELL"].includes(signal.side) && typeof signal.approved === "boolean" && [signal.signal_id, signal.reason, signal.risk_code].every(value => typeof value === "string") && [signal.event_sequence, signal.time_ns, signal.quantity, signal.reference_price_research_units].every(value => typeof value === "string" && /^\d+$/.test(value))) ||
          !Array.isArray(result.metrics) || !result.metrics.every(metric => metric && typeof metric.name === "string" && typeof metric.status === "string" && typeof metric.units === "string" && (metric.value === null || (typeof metric.value === "string" && /^-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?$/.test(metric.value))) && (metric.amount_research_units === null || (typeof metric.amount_research_units === "string" && /^-?\d+$/.test(metric.amount_research_units)))) ||
          !Array.isArray(result.warnings) || !result.warnings.every(warning => typeof warning === "string"))
    throw new Error("Research result cannot be displayed safely.");
  const cash = BigInt(result.initial_cash_research_units);
  if (cash <= 0n || cash > 10_000_000_000n || cash % 10000n !== 0n) throw new Error("Research result cannot be displayed safely.");
}

function testReturn(initial: string, final: string | null): { change: string; percent: string } | null {
  if (!/^\d+$/.test(initial) || !final || !/^-?\d+$/.test(final)) return null;
  const start = BigInt(initial);
  if (start === 0n) return null;
  const change = BigInt(final) - start;
  const absolute = change < 0n ? -change : change;
  const hundredths = (absolute * 10000n + start / 2n) / start;
  const sign = change < 0n ? "-" : change > 0n ? "+" : "";
  return { change: `${sign}${absolute}`, percent: `${sign}${hundredths / 100n}.${String(hundredths % 100n).padStart(2, "0")}%` };
}

export function SandboxResearch({ worldId, routeId, instanceId, instrumentId, symbol, currency }: { worldId: string; routeId?: string; instanceId?: string; instrumentId?: SandboxAmount; symbol: string; currency: string }) {
  const scopedFetch = <T,>(path: string, init: RequestInit = {}) => fetchSandbox<T>(path, instanceId, init);
  const mountedRef = useRef(true);
  const busyRef = useRef(false);
  const uploadControllerRef = useRef<AbortController | null>(null);
  useEffect(() => {
    mountedRef.current = true;
    return () => {
      mountedRef.current = false;
      busyRef.current = false;
      uploadControllerRef.current?.abort();
      uploadControllerRef.current = null;
    };
  }, []);
  const [researchResult, setResearchResult] = useState<ResearchResult | null>(null);
  const [researchError, setResearchError] = useState("");
  const [downloadError, setDownloadError] = useState("");
  const [integrityMessage, setIntegrityMessage] = useState("");
  const [verifying, setVerifying] = useState(false);
  const [researchBusy, setResearchBusy] = useState(false);
  const [saveRun, setSaveRun] = useState(false);
  const [savedRunId, setSavedRunId] = useState("");
  const [savedRuns, setSavedRuns] = useState<{ id: string; instrument_id: SandboxAmount; world_revision: number }[] | null>(null);
  const [archiveError, setArchiveError] = useState("");
  const [archiveBusy, setArchiveBusy] = useState(false);
  const [archivePage, setArchivePage] = useState(0);
  const [pendingRemoval, setPendingRemoval] = useState("");
  const [replayMessage, setReplayMessage] = useState("");
  const [importFile, setImportFile] = useState<File | null>(null);
  const [importMessage, setImportMessage] = useState("");
  const [historyFile, setHistoryFile] = useState<File | null>(null);
  const [historyResult, setHistoryResult] = useState<ImportedHistoryResult | null>(null);
  const [historyError, setHistoryError] = useState("");
  const [historyMessage, setHistoryMessage] = useState("");
  const [historyComparison, setHistoryComparison] = useState("");
  const [historyResultFile, setHistoryResultFile] = useState<File | null>(null);
  const archivePath = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/research/runs`;
  const importPath = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/research/import`;
  const historyPath = `/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/research/history`;
  const [fast, setFast] = useState("1");
  const [slow, setSlow] = useState("2");
  const [orderQuantity, setOrderQuantity] = useState("1");
  const [slippage, setSlippage] = useState("0");
  const [fee, setFee] = useState("0");
  const [initialCash, setInitialCash] = useState("1000");
  const initialCashValid = /^[1-9]\d*$/.test(initialCash) && Number(initialCash) <= 1_000_000;
  const feeValid = /^(0|[1-9]\d*)$/.test(fee) && Number(fee) <= 1000;
  const slippageValid = /^(0|[1-9]\d*)$/.test(slippage) && Number(slippage) <= 10;
  const quantityValid = /^[1-9]\d*$/.test(orderQuantity) && Number(orderQuantity) <= 100;
  const periodsValid = /^[1-9]\d*$/.test(fast) && /^[1-9]\d*$/.test(slow) && Number(fast) < Number(slow) && Number(slow) <= 1000;
  const [equityPage, setEquityPage] = useState(0);
  const [fillPage, setFillPage] = useState(0);
  const [signalPage, setSignalPage] = useState(0);
  async function runResearch(instrument: SandboxAmount) {
    if (busyRef.current) return;
    busyRef.current = true;
    setResearchBusy(true); setResearchError(""); setDownloadError(""); setIntegrityMessage(""); setReplayMessage(""); setSavedRunId(""); setResearchResult(null); setEquityPage(0); setFillPage(0); setSignalPage(0);
    try {
      const result = await scopedFetch<ResearchResult>(`/api/v1/sandbox/worlds/${encodeURIComponent(routeId ?? worldId)}/markets/${instrument}/research/baseline`, { method: "POST", body: JSON.stringify({ fast_period: Number(fast), slow_period: Number(slow), order_quantity: Number(orderQuantity), slippage_ticks: Number(slippage), fee_basis_points: Number(fee), initial_cash_units: Number(initialCash), ...(saveRun ? { save: true } : {}) }) });
      if (!mountedRef.current) return;
      validateResearchResult(result, worldId, instrument, currency);
      if (result.fast_period !== Number(fast) || result.slow_period !== Number(slow) || result.order_quantity !== Number(orderQuantity) || result.slippage_ticks !== Number(slippage) || result.fee_basis_points !== Number(fee) || result.initial_cash_research_units !== (BigInt(initialCash) * 10000n).toString()) throw new Error("Research result does not match the requested inputs.");
      if (saveRun && (typeof result.saved_run_id !== "string" || !/^[0-9a-f]{64}$/.test(result.saved_run_id))) throw new Error("The saved run ID is invalid.");
      setSavedRunId(result.saved_run_id ?? "");
      if (saveRun) setSavedRuns(null);
      setResearchResult(result);
    } catch (cause) { if (mountedRef.current) setResearchError(cause instanceof Error ? cause.message : "Research run unavailable."); }
    finally { busyRef.current = false; if (mountedRef.current) setResearchBusy(false); }
  }
  async function listSavedRuns() {
    if (busyRef.current) return;
    busyRef.current = true;
    setArchiveBusy(true); setArchiveError("");
    try {
      const response = await scopedFetch<{ world_id: string; runs: { id: string; instrument_id: SandboxAmount; world_revision: number }[] }>(archivePath);
      if (!mountedRef.current) return;
      if (!response || response.world_id !== worldId || !Array.isArray(response.runs) || !response.runs.every(run => run && typeof run.id === "string" && /^[0-9a-f]{64}$/.test(run.id) && validSandboxId(run.instrument_id) && Number.isSafeInteger(run.world_revision) && run.world_revision >= 0)) throw new Error("Saved runs cannot be displayed safely.");
      setSavedRuns(response.runs.filter(run => String(run.instrument_id) === String(instrumentId))); setArchivePage(0);
    } catch (cause) { if (mountedRef.current) { setArchiveError(cause instanceof Error ? cause.message : "Saved runs unavailable."); setSavedRuns(null); } }
    finally { busyRef.current = false; if (mountedRef.current) setArchiveBusy(false); }
  }
  async function openSavedRun(id: string) {
    if (!instrumentId || busyRef.current) return;
    busyRef.current = true;
    setArchiveBusy(true); setArchiveError("");
    try {
      const result = await scopedFetch<ResearchResult>(`${archivePath}/${id}?view=exact`);
      if (!mountedRef.current) return;
      validateResearchResult(result, worldId, instrumentId, currency);
      setFast(String(result.fast_period)); setSlow(String(result.slow_period)); setOrderQuantity(String(result.order_quantity));
      setSlippage(String(result.slippage_ticks)); setFee(String(result.fee_basis_points)); setInitialCash(String(BigInt(result.initial_cash_research_units) / 10000n));
      setResearchResult(result); setSavedRunId(id); setResearchError(""); setDownloadError(""); setIntegrityMessage(""); setReplayMessage(""); setEquityPage(0); setFillPage(0); setSignalPage(0);
    } catch (cause) { if (mountedRef.current) setArchiveError(cause instanceof Error ? cause.message : "Saved run unavailable."); }
    finally { busyRef.current = false; if (mountedRef.current) setArchiveBusy(false); }
  }
  async function replaySavedRun() {
    if (!savedRunId || !researchResult || busyRef.current) return;
    busyRef.current = true;
    setArchiveBusy(true); setReplayMessage("");
    try {
      const replay = await scopedFetch<{ saved_run_id: string; world_id: string; instrument_id: SandboxAmount; input_events_match: boolean; output_match: boolean; assumptions_match: boolean; displayed_results_match: boolean; manifest_match: boolean; valid: boolean; invalid_reason: string; original_output_sha256: string }>(`${archivePath}/${savedRunId}/replay`, { method: "POST", body: "{}" });
      if (!mountedRef.current) return;
      if (!replay || replay.saved_run_id !== savedRunId || replay.world_id !== worldId || !validSandboxId(replay.instrument_id) || String(replay.instrument_id) !== String(instrumentId) || replay.original_output_sha256 !== researchResult.output_sha256 || ![replay.input_events_match, replay.output_match, replay.assumptions_match, replay.displayed_results_match, replay.manifest_match, replay.valid].every(value => typeof value === "boolean") || typeof replay.invalid_reason !== "string") throw new Error("Replay result cannot be displayed safely.");
      setReplayMessage(`Replay ${replay.valid ? "valid" : `invalid: ${replay.invalid_reason}`}. Input events ${replay.input_events_match ? "match" : "differ"}; output ${replay.output_match ? "matches" : "differs"}; assumptions ${replay.assumptions_match ? "match" : "differ"}; displayed figures ${replay.displayed_results_match ? "match" : "differ"}; complete manifest ${replay.manifest_match ? "matches" : "differs"}.`);
    } catch (cause) { if (mountedRef.current) setReplayMessage(cause instanceof Error ? cause.message : "Replay unavailable."); }
    finally { busyRef.current = false; if (mountedRef.current) setArchiveBusy(false); }
  }
  async function removeSavedRun(id: string) {
    if (busyRef.current) return;
    busyRef.current = true;
    setArchiveBusy(true); setArchiveError("");
    try {
      const response = await scopedFetch<{ deleted_run_id: string }>(`${archivePath}/${id}`, { method: "DELETE", body: "{}" });
      if (!mountedRef.current) return;
      if (!response || response.deleted_run_id !== id) throw new Error("The archive did not confirm which run was removed.");
      setSavedRuns(runs => runs?.filter(run => run.id !== id) ?? null);
      setArchivePage(0); setPendingRemoval("");
      if (savedRunId === id) { setSavedRunId(""); setReplayMessage(""); }
    } catch (cause) { if (mountedRef.current) setArchiveError(cause instanceof Error ? cause.message : "Could not remove saved run."); }
    finally { busyRef.current = false; if (mountedRef.current) setArchiveBusy(false); }
  }
  async function importRun() {
    if (!importFile || busyRef.current) return;
    busyRef.current = true;
    setArchiveBusy(true); setArchiveError(""); setImportMessage("");
    let hash = "";
    let committed = false;
    const controller = new AbortController();
    uploadControllerRef.current = controller;
    try {
      if (importFile.size === 0 || importFile.size > 4 * 1024 * 1024) throw new Error("Choose a nonempty JSON file no larger than 4 MiB.");
      if (!globalThis.crypto?.subtle) throw new Error("SHA-256 is unavailable in this browser.");
      const bytes = new Uint8Array(await importFile.arrayBuffer());
      if (controller.signal.aborted) return;
      const digest = await crypto.subtle.digest("SHA-256", bytes);
      if (controller.signal.aborted) return;
      hash = Array.from(new Uint8Array(digest), byte => byte.toString(16).padStart(2, "0")).join("");
      for (let offset = 0; offset < bytes.length; offset += 16384) {
        if (controller.signal.aborted) return;
        const chunk = bytes.subarray(offset, Math.min(offset + 16384, bytes.length));
        const hex = Array.from(chunk, byte => byte.toString(16).padStart(2, "0")).join("");
        const result = await scopedFetch<{ received: number; complete: boolean; saved_run_id?: string; instrument_id?: SandboxAmount; input_events_match?: boolean; output_match?: boolean; assumptions_match?: boolean; displayed_results_match?: boolean }>(`${importPath}/chunk`, { method: "POST", signal: controller.signal, body: JSON.stringify({ sha256: hash, total: bytes.length, offset, hex }) });
        if (!result || result.received !== offset + chunk.length || typeof result.complete !== "boolean" || result.complete !== (result.received === bytes.length)) throw new Error("The archive returned an invalid import response.");
        if (result.complete) {
          if (typeof result.saved_run_id !== "string" || !/^[0-9a-f]{64}$/.test(result.saved_run_id) || !validSandboxId(result.instrument_id) || ![result.input_events_match, result.output_match, result.assumptions_match, result.displayed_results_match].every(value => typeof value === "boolean")) throw new Error("The archive did not confirm the imported run.");
          committed = true;
          if (!mountedRef.current) return;
          setSavedRuns(null);
          setImportMessage(`Imported run ${result.saved_run_id} for instrument ${result.instrument_id}. Input events ${result.input_events_match ? "match" : "differ"}; output ${result.output_match ? "matches" : "differs"}; assumptions ${result.assumptions_match ? "match" : "differ"}; displayed figures ${result.displayed_results_match ? "match" : "differ"}. Refresh saved runs to open it.`);
        } else if (mountedRef.current) setImportMessage(`Importing ${result.received} of ${bytes.length} bytes…`);
      }
    } catch (cause) {
      if (controller.signal.aborted || !mountedRef.current) return;
      setArchiveError(cause instanceof Error ? cause.message : "Could not import the research file.");
      setImportMessage("Import did not finish. If the connection was interrupted, refresh saved runs to check whether it was saved.");
    } finally {
      if (uploadControllerRef.current === controller) uploadControllerRef.current = null;
      busyRef.current = false;
      if (hash && !committed) {
        try { await scopedFetch(`${importPath}/cancel`, { method: "POST", body: JSON.stringify({ sha256: hash }) }); } catch { /* The bounded transfer expires automatically. */ }
      }
      if (mountedRef.current) setArchiveBusy(false);
    }
  }
  async function runImportedHistory() {
    if (!historyFile || busyRef.current || !periodsValid || !quantityValid || !slippageValid || !feeValid || !initialCashValid) return;
    busyRef.current = true;
    const previousResult = historyResult;
    setResearchBusy(true); setHistoryError(""); setHistoryMessage(""); setHistoryComparison(""); setHistoryResult(null);
    let hash = "", completed = false;
    const controller = new AbortController();
    uploadControllerRef.current = controller;
    const settings = { fast_period: Number(fast), slow_period: Number(slow), order_quantity: Number(orderQuantity), slippage_ticks: Number(slippage), fee_basis_points: Number(fee), initial_cash_units: Number(initialCash) };
    try {
      if (historyFile.size === 0 || historyFile.size > 4 * 1024 * 1024) throw new Error("Choose a nonempty history JSON file no larger than 4 MiB.");
      if (!globalThis.crypto?.subtle) throw new Error("SHA-256 is unavailable in this browser.");
      const bytes = new Uint8Array(await historyFile.arrayBuffer());
      if (controller.signal.aborted) return;
      const digest = await crypto.subtle.digest("SHA-256", bytes);
      if (controller.signal.aborted) return;
      hash = Array.from(new Uint8Array(digest), byte => byte.toString(16).padStart(2, "0")).join("");
      for (let offset = 0; offset < bytes.length; offset += 16384) {
        if (controller.signal.aborted) return;
        const chunk = bytes.subarray(offset, Math.min(offset + 16384, bytes.length));
        const hex = Array.from(chunk, byte => byte.toString(16).padStart(2, "0")).join("");
        const response = await scopedFetch<{ received: number; complete: boolean; result?: ImportedHistoryResult }>(`${historyPath}/chunk`, { method: "POST", signal: controller.signal, body: JSON.stringify({ sha256: hash, total: bytes.length, offset, hex, ...settings }) });
        if (!response || response.received !== offset + chunk.length || response.complete !== (response.received === bytes.length)) throw new Error("The server returned an invalid history import response.");
        if (response.complete) {
          const result = response.result;
          if (!result) throw new Error("The imported history result cannot be displayed safely.");
          validateImportedHistoryResult(result);
          if (result.history_file_sha256 !== hash || result.fast_period !== settings.fast_period || result.slow_period !== settings.slow_period || result.order_quantity !== settings.order_quantity || result.slippage_ticks !== settings.slippage_ticks || result.fee_basis_points !== settings.fee_basis_points || result.initial_cash_research_units !== (BigInt(settings.initial_cash_units) * 10000n).toString()) throw new Error("The imported history result does not match the requested inputs.");
          completed = true;
          if (!mountedRef.current) return;
          if (previousResult) {
            const settingsMatch = previousResult.fast_period === result.fast_period && previousResult.slow_period === result.slow_period && previousResult.order_quantity === result.order_quantity && previousResult.slippage_ticks === result.slippage_ticks && previousResult.fee_basis_points === result.fee_basis_points && previousResult.initial_cash_research_units === result.initial_cash_research_units;
            const manifestComparison = typeof previousResult.manifest_sha256 === "string" && typeof result.manifest_sha256 === "string" ? (previousResult.manifest_sha256 === result.manifest_sha256 ? "matches" : "differs") : "unavailable";
            setHistoryComparison(`Compared with the previously displayed result: history file ${previousResult.history_file_sha256 === result.history_file_sha256 ? "matches" : "differs"}; dataset ${previousResult.dataset_sha256 === result.dataset_sha256 ? "matches" : "differs"}; settings ${settingsMatch ? "match" : "differ"}; output hash ${previousResult.output_sha256 === result.output_sha256 ? "matches" : "differs"}; manifest ${manifestComparison}. Hash comparison does not authenticate the source or verify the old displayed figures.`);
          }
          setHistoryResult(result); setHistoryMessage("Imported history run complete. The Sandbox world was not changed.");
        } else if (mountedRef.current) setHistoryMessage(`Uploading ${response.received} of ${bytes.length} bytes…`);
      }
    } catch (cause) {
      if (controller.signal.aborted || !mountedRef.current) return;
      setHistoryError(cause instanceof Error ? cause.message : "Could not run imported history.");
    } finally {
      if (uploadControllerRef.current === controller) uploadControllerRef.current = null;
      busyRef.current = false;
      if (hash && !completed) { try { await scopedFetch(`${historyPath}/cancel`, { method: "POST", body: JSON.stringify({ sha256: hash }) }); } catch { /* The bounded transfer expires automatically. */ } }
      if (mountedRef.current) setResearchBusy(false);
    }
  }
  async function openHistoryResult() {
    if (!historyResultFile || busyRef.current) return;
    busyRef.current = true;
    setResearchBusy(true); setHistoryError(""); setHistoryMessage(""); setHistoryComparison(""); setHistoryResult(null);
    try {
      if (historyResultFile.size === 0 || historyResultFile.size > 4 * 1024 * 1024) throw new Error("Choose a nonempty result JSON file no larger than 4 MiB.");
      const result = JSON.parse(await historyResultFile.text()) as ImportedHistoryResult;
      if (!mountedRef.current) return;
      validateImportedHistoryResult(result);
      if (typeof result.dataset_csv !== "string" || typeof result.manifest_json !== "string" || typeof result.manifest_sha256 !== "string") throw new Error("The result is missing its dataset or manifest.");
      const checks = await verifyResearchIntegrity({ dataset_csv: result.dataset_csv, dataset_sha256: result.dataset_sha256, manifest_json: result.manifest_json, manifest_sha256: result.manifest_sha256 });
      if (!mountedRef.current) return;
      if (!checks.dataset || !checks.manifest) throw new Error("The result dataset or manifest hash does not match.");
      setHistoryResult(result);
      setHistoryMessage("Opened local result. Dataset and manifest hashes match; the figures have not been replayed and the source is not authenticated.");
    } catch (cause) { if (mountedRef.current) setHistoryError(cause instanceof Error ? cause.message : "Could not open the result file."); }
    finally { busyRef.current = false; if (mountedRef.current) setResearchBusy(false); }
  }
  function downloadHistoryResult() {
    if (!historyResult) return;
    try {
      const url = URL.createObjectURL(new Blob([JSON.stringify(historyResult, null, 2)], { type: "application/json" }));
      const link = document.createElement("a"); link.href = url; link.download = "basalt-imported-history-result.json";
      document.body.appendChild(link);
      try { link.click(); } finally { link.remove(); window.setTimeout(() => URL.revokeObjectURL(url), 1000); }
    } catch { setHistoryError("Could not prepare the imported result download."); }
  }
  async function verifyResult() {
    if (!researchResult || busyRef.current) return;
    busyRef.current = true;
    setVerifying(true); setIntegrityMessage("");
    try {
      const checks = await verifyResearchIntegrity(researchResult);
      if (!mountedRef.current) return;
      setIntegrityMessage(`Dataset hash ${checks.dataset ? "matches" : "does not match"}; manifest hash ${checks.manifest ? "matches" : "does not match"}.`);
    } catch (cause) { if (mountedRef.current) setIntegrityMessage(cause instanceof Error ? cause.message : "Hash verification failed."); }
    finally { busyRef.current = false; if (mountedRef.current) setVerifying(false); }
  }
  function downloadResult() {
    if (!researchResult) return;
    setDownloadError("");
    try {
      const blob = new Blob([JSON.stringify(researchResult, null, 2)], { type: "application/json" });
      const objectUrl = URL.createObjectURL(blob);
      const revoke = URL.revokeObjectURL.bind(URL);
      const link = document.createElement("a");
      link.href = objectUrl;
      link.download = `basalt-sandbox-research-${researchResult.instrument_id}-revision-${researchResult.world_revision}.json`;
      document.body.appendChild(link);
      try { link.click(); } finally { link.remove(); window.setTimeout(() => revoke(objectUrl), 1000); }
    } catch { setDownloadError("Could not prepare the research result download."); }
  }
  const inputsChanged = researchResult !== null && (fast !== String(researchResult.fast_period) || slow !== String(researchResult.slow_period) || orderQuantity !== String(researchResult.order_quantity) || slippage !== String(researchResult.slippage_ticks) || fee !== String(researchResult.fee_basis_points) || !initialCashValid || BigInt(initialCash) * 10000n !== BigInt(researchResult.initial_cash_research_units));
  const outcome = researchResult?.valid ? testReturn(researchResult.initial_cash_research_units, researchResult.final_equity_research_units) : null;
  const canRunBaseline = !researchBusy && !archiveBusy && !verifying &&
    periodsValid && quantityValid && slippageValid && feeValid && initialCashValid;
  return (
    <div className="sandbox-research-workbench" data-has-result={researchResult !== null}>
      <section className="panel sandbox-research" aria-labelledby="sandbox-research-title">
        <h2 id="sandbox-research-title">Sandbox research baseline</h2>
        <p>Run a separate SMA crossover backtest on finalized one-minute synthetic candles for {symbol}. Minutes without executions are omitted, so the next bar may be later than the next minute. Only the final portion is used as the test split; the strategy is not trained. It starts with the selected cash in {currency}, uses the selected order size and next-bar-open fills, applies the selected synthetic fee rate to each fill and adverse slippage to market orders. This is an illustrative simulation, not a forecast.</p>
        <form className="ticket-form sandbox-research-form" onSubmit={event => {
          event.preventDefault();
          if (instrumentId && canRunBaseline) void runResearch(instrumentId);
        }}>
          <div className="sandbox-research-parameters">
            <label>Fast SMA period <input type="number" min="1" max="999" disabled={researchBusy} value={fast} onChange={event => setFast(event.target.value)} /></label>
            <label>Slow SMA period <input type="number" min="2" max="1000" disabled={researchBusy} value={slow} onChange={event => setSlow(event.target.value)} /></label>
            <label>Order quantity <input type="number" min="1" max="100" disabled={researchBusy} value={orderQuantity} onChange={event => setOrderQuantity(event.target.value)} /></label>
            <label>Adverse slippage (ticks) <input type="number" min="0" max="10" disabled={researchBusy} value={slippage} onChange={event => setSlippage(event.target.value)} /></label>
            <label>Synthetic fee (basis points per fill) <input type="number" min="0" max="1000" disabled={researchBusy} value={fee} onChange={event => setFee(event.target.value)} /></label>
            <label>Initial cash ({currency} units) <input type="number" min="1" max="1000000" disabled={researchBusy} value={initialCash} onChange={event => setInitialCash(event.target.value)} /></label>
          </div>
          <label className="sandbox-research-save"><input type="checkbox" checked={saveRun} disabled={researchBusy || archiveBusy} onChange={event => setSaveRun(event.target.checked)} /> Save this run locally</label>
          {!initialCashValid && <p role="alert">Initial cash must be a whole number from 1 to 1,000,000 currency units.</p>}
          {!feeValid && <p role="alert">Fee must be a whole number from 0 to 1000 basis points.</p>}
          {!slippageValid && <p role="alert">Slippage must be a whole number from 0 to 10 ticks.</p>}
          {!quantityValid && <p role="alert">Order quantity must be a whole number from 1 to 100.</p>}
          {!periodsValid && <p role="alert">Periods must satisfy 1 ≤ fast &lt; slow ≤ 1000.</p>}
          <button type="submit" className="subtle-button" disabled={!canRunBaseline || !instrumentId}>{researchBusy ? "Running baseline…" : "Run Sandbox baseline"}</button>
        </form>
        <details><summary>Run exported Sandbox history</summary>
          <p>Choose a history JSON bundle exported by BASALT. The selected research settings apply; initial cash uses the bundle's currency. This run is separate from the active world and is not saved in the local archive. Its downloaded result cannot be imported as a saved run. Older bundles without instrument metadata must be exported again.</p>
          <label>Sandbox history JSON <input type="file" accept=".json,application/json" disabled={researchBusy || archiveBusy || verifying} onChange={event => { setHistoryFile(event.target.files?.[0] ?? null); setHistoryError(""); }} /></label>
          <button type="button" disabled={!historyFile || researchBusy || archiveBusy || verifying || !periodsValid || !quantityValid || !slippageValid || !feeValid || !initialCashValid} onClick={() => void runImportedHistory()}>Run imported history</button>
          <label>Previously downloaded imported result <input type="file" accept=".json,application/json" disabled={researchBusy || archiveBusy || verifying} onChange={event => setHistoryResultFile(event.target.files?.[0] ?? null)} /></label>
          <button type="button" disabled={!historyResultFile || researchBusy || archiveBusy || verifying} onClick={() => void openHistoryResult()}>Open downloaded result</button>
          {historyMessage && <p role="status">{historyMessage}</p>}{historyError && <p role="alert">{historyError}</p>}
          {historyComparison && <p>{historyComparison}</p>}
          {historyResult && <div><p>Claimed source world {historyResult.world_id} · instrument {historyResult.instrument_id} · revision {historyResult.world_revision} · {historyResult.bar_count} finalized bars. The source is not authenticated.</p>
            <p>Source storage: {historyResult.storage_uncertain ? "checkpoint durability unconfirmed" : historyResult.world_durable ? "checkpoint-backed at capture" : "volatile world"}. File SHA-256 {historyResult.history_file_sha256}; candle SHA-256 {historyResult.dataset_sha256}.</p>
            <p>SMA {historyResult.fast_period}/{historyResult.slow_period} · quantity {historyResult.order_quantity} · slippage {historyResult.slippage_ticks} ticks · fee {historyResult.fee_basis_points} bps · initial cash {historyResult.initial_cash_research_units} research units.</p>
            <p>{historyResult.valid ? "Run valid" : `Run invalid: ${historyResult.invalid_reason}`} · {historyResult.execution_count} simulated executions · final equity {historyResult.final_equity_research_units ?? "unavailable"} research units ({historyResult.currency}).</p>
            <button type="button" onClick={downloadHistoryResult}>Download imported history result</button></div>}
        </details>
        <details><summary>Saved research runs</summary><p>Saved runs include their exact synthetic dataset and results. Saving is separate from the world checkpoint.</p>
          <label>Import research result JSON <input type="file" accept=".json,application/json" disabled={archiveBusy || researchBusy || verifying} onChange={event => { setImportFile(event.target.files?.[0] ?? null); setImportMessage(""); }} /></label>
          <button type="button" disabled={!importFile || archiveBusy || researchBusy || verifying} onClick={() => void importRun()}>Import selected file</button>
          {importMessage && <p role="status">{importMessage}</p>}
          <button type="button" disabled={archiveBusy || researchBusy || verifying} onClick={() => void listSavedRuns()}>{archiveBusy ? "Loading saved runs…" : "Refresh saved runs"}</button>
          {archiveError && <p role="alert">{archiveError}</p>}
          {savedRuns && (savedRuns.length === 0 ? <p>No saved runs for this market. Select “Save this run locally” when starting a baseline.</p> : <><div className="table-scroll" role="region" aria-label="Saved research runs" tabIndex={0}><table><thead><tr><th scope="col">World revision</th><th scope="col">Run ID (SHA-256)</th><th scope="col">Action</th></tr></thead><tbody>{savedRuns.slice(archivePage * 10, archivePage * 10 + 10).map(run => <tr key={run.id}><td>{numberFormat.format(run.world_revision)}</td><td>{run.id}</td><td><button type="button" disabled={archiveBusy || researchBusy || verifying} onClick={() => void openSavedRun(run.id)}>Open run</button> <button type="button" disabled={archiveBusy || researchBusy || verifying} onClick={() => setPendingRemoval(run.id)}>Remove run</button></td></tr>)}</tbody></table></div><p><button type="button" disabled={archivePage === 0 || archiveBusy} onClick={() => setArchivePage(page => page - 1)}>Previous saved runs</button> Page {archivePage + 1} of {Math.ceil(savedRuns.length / 10)} <button type="button" disabled={(archivePage + 1) * 10 >= savedRuns.length || archiveBusy} onClick={() => setArchivePage(page => page + 1)}>Next saved runs</button></p></>)}
          {pendingRemoval && <div role="group" aria-label="Confirm saved run removal"><p>Remove saved run {pendingRemoval}? This cannot be undone. Download it first if you want a copy.</p><button type="button" disabled={archiveBusy} onClick={() => void removeSavedRun(pendingRemoval)}>Confirm removal</button> <button type="button" disabled={archiveBusy} onClick={() => setPendingRemoval("")}>Keep run</button></div>}
        </details>
        {researchError && <p role="alert">{researchError}</p>}
      </section>
        {researchResult && <section className="panel sandbox-research-result" aria-labelledby="sandbox-result-title">
          <h2 id="sandbox-result-title">Baseline result</h2>
          {inputsChanged && <p role="status">Inputs have changed. The displayed and downloadable result uses the previous settings shown below; run again to use the new inputs.</p>}
          <p>Instrument {researchResult.instrument_id} · world revision {numberFormat.format(researchResult.world_revision)} · {researchResult.bar_count} finalized bars · {researchResult.test_bar_count} test bars · {researchResult.history_truncated ? "Earlier history omitted" : "Retained history complete"}</p>
          <p className="sandbox-research-outcome" role="status">{researchResult.valid ? "Run valid" : `Run invalid: ${researchResult.invalid_reason}`} · Test executions {numberFormat.format(researchResult.execution_count)} · Final test equity {researchResult.final_equity_research_units ?? "unavailable"} research units ({numberFormat.format(researchResult.price_scale)} per {researchResult.currency}).</p>
          {outcome && <p>Test-period equity change: {outcome.change} research units · {outcome.percent} (rounded to two decimal places).</p>}
          {researchResult.equity_curve.length > 0 && <SandboxEquityChart points={researchResult.equity_curve} currency={researchResult.currency} scale={researchResult.price_scale} />}
          <p>Source storage: {researchResult.storage_uncertain ? "checkpoint durability unconfirmed" : researchResult.world_durable === false ? "volatile world" : researchResult.world_durable === true && researchResult.storage_uncertain === false ? "checkpoint-backed at capture" : "not recorded"}. This is reported provenance, not proof of origin.</p>
          <p>Empty one-minute intervals between the first and last exported candles: {numberFormat.format(researchResult.empty_intervals_between_bars)}. This does not count time outside the exported range.</p>
          {researchResult.slow_period > researchResult.test_bar_count && <p>The slow period exceeds the test split; the strategy cannot warm up within this run.</p>}
          <p>Test execution costs: fees {researchResult.total_fees_research_units} research units · adverse slippage {researchResult.slippage_cost_research_units} research units. Slippage is included in fill prices; fees are charged separately.</p>
          <p>Seed {researchResult.seed} · SMA periods {researchResult.fast_period}, {researchResult.slow_period} · Order quantity {researchResult.order_quantity} · Slippage {researchResult.slippage_ticks} ticks · Fee {researchResult.fee_basis_points} basis points per fill · Initial test cash {researchResult.initial_cash_research_units} research units · Test virtual time [{researchResult.test_start_ns}, {researchResult.test_end_ns}) ns.</p>
          <p className="sandbox-research-digests">Dataset SHA-256: {researchResult.dataset_sha256} · Output SHA-256: {researchResult.output_sha256 || "unavailable"}</p>
          {researchResult.imported && <p>Imported file SHA-256: {researchResult.imported_file_sha256}. The file's source and displayed results are not authenticated.</p>}
          {researchResult.import_check && <p>At import: input events {researchResult.import_check.input_events_match ? "matched" : "differed"}; output {researchResult.import_check.output_match ? "matched" : "differed"}; assumptions {researchResult.import_check.assumptions_match ? "matched" : "differed"}; displayed figures {researchResult.import_check.displayed_results_match ? "matched" : "differed"}. Replay again to compare with the current software.</p>}
          {savedRunId && <p><button type="button" className="subtle-button" disabled={archiveBusy || researchBusy || verifying} onClick={() => void replaySavedRun()}>Replay saved run</button> Replay uses the retained dataset and assumptions; a manifest may differ after a software rebuild.</p>}
          {replayMessage && <p>{replayMessage}</p>}
          <p><button type="button" className="subtle-button" disabled={verifying || researchBusy} onClick={() => void verifyResult()}>{verifying ? "Verifying hashes…" : "Verify dataset and manifest hashes"}</button> Hashes check content consistency, not the source or the correctness of the results.</p>
          {integrityMessage && <p>{integrityMessage}</p>}
          {researchResult.warnings.length > 0 && <p>Warnings: {researchResult.warnings.join("; ")}</p>}
          <p><button type="button" className="subtle-button" onClick={downloadResult}>Download research result JSON</button> The file contains the exact synthetic candle CSV, results and full manifest. {savedRunId ? `Saved run ID: ${savedRunId}` : "This run is not saved in the local archive."}{researchResult.archive_view_normalized ? " This view converts a legacy numeric instrument ID to an exact string; the saved run ID refers to the original, unchanged archive bytes." : ""}</p>
          {downloadError && <p role="alert">{downloadError}</p>}
          <details><summary>Test analytics</summary><p>Metrics describe only this synthetic test split. Fractions are not percentages; undefined values include their reason. Annualized metrics are omitted because the virtual bars do not establish a real-world annualization basis.</p>
            {researchResult.metrics.length === 0 ? <p>No analytics are available.</p> : <div className="table-scroll" role="region" aria-label="Synthetic test analytics" tabIndex={0}><table><thead><tr><th>Metric</th><th>Value</th><th>Units</th><th>Status</th><th>Amount (research units)</th></tr></thead><tbody>{researchResult.metrics.map(metric => <tr key={metric.name}><td>{metric.name}</td><td>{metric.value ?? "Unavailable"}</td><td>{metric.units}</td><td>{metric.status}</td><td>{metric.amount_research_units ?? "—"}</td></tr>)}</tbody></table></div>}
          </details>
          <details><summary>Reproducibility manifest</summary><p>Manifest SHA-256: {researchResult.manifest_sha256 || "unavailable"}</p><pre className="table-scroll" tabIndex={0}>{researchResult.manifest_json || "Manifest unavailable"}</pre></details>
          <details><summary>Test equity path ({researchResult.equity_curve.length} points)</summary>
            <p>Virtual time in nanoseconds; equity uses research units ({numberFormat.format(researchResult.price_scale)} per {researchResult.currency}).</p>
            {researchResult.equity_curve.length === 0 ? <p>No equity points are available.</p> : <>
              <div className="table-scroll" role="region" aria-label="Test equity path" tabIndex={0}><table><thead><tr><th scope="col">Virtual time (ns)</th><th scope="col">Equity (research units)</th></tr></thead><tbody>{researchResult.equity_curve.slice(equityPage * 10, equityPage * 10 + 10).map((point, index) => <tr key={equityPage * 10 + index}><td>{point.time_ns}</td><td>{point.equity_research_units}</td></tr>)}</tbody></table></div>
              <p><button disabled={equityPage === 0} onClick={() => setEquityPage(page => page - 1)}>Previous equity points</button> Page {equityPage + 1} of {Math.ceil(researchResult.equity_curve.length / 10)} <button disabled={(equityPage + 1) * 10 >= researchResult.equity_curve.length} onClick={() => setEquityPage(page => page + 1)}>Next equity points</button></p>
            </>}
          </details>
          <details><summary>Strategy signals ({researchResult.signals.length})</summary>
            {researchResult.signals.length === 0 ? <p>The strategy produced no signals in the test split.</p> : <>
              <p>Signals are evaluated by the research risk engine before any simulated order; a signal is not an execution.</p>
              <div className="table-scroll" role="region" aria-label="Strategy signals" tabIndex={0}><table><thead><tr><th scope="col">Virtual time (ns)</th><th scope="col">Side</th><th scope="col">Quantity</th><th scope="col">Reference price</th><th scope="col">Decision</th><th scope="col">Reason</th></tr></thead><tbody>{researchResult.signals.slice(signalPage * 10, signalPage * 10 + 10).map((signal, index) => <tr key={signalPage * 10 + index}><td>{signal.time_ns}</td><td>{signal.side}</td><td>{signal.quantity}</td><td>{signal.reference_price_research_units}</td><td>{signal.approved ? "Approved" : "Rejected"} ({signal.risk_code})</td><td>{signal.reason}</td></tr>)}</tbody></table></div>
              <p><button disabled={signalPage === 0} onClick={() => setSignalPage(page => page - 1)}>Previous signals</button> Page {signalPage + 1} of {Math.ceil(researchResult.signals.length / 10)} <button disabled={(signalPage + 1) * 10 >= researchResult.signals.length} onClick={() => setSignalPage(page => page + 1)}>Next signals</button></p>
            </>}
          </details>
          <details><summary>Simulated test executions ({researchResult.fills.length})</summary>
            {researchResult.fills.length === 0 ? <p>No simulated executions in the test split.</p> : <>
              <p>These are backtest fills, not Sandbox exchange trades. Prices and fees use research units.</p>
              <div className="table-scroll" role="region" aria-label="Simulated test executions" tabIndex={0}><table><thead><tr><th scope="col">Execution</th><th scope="col">Order</th><th scope="col">Virtual time (ns)</th><th scope="col">Side</th><th scope="col">Price</th><th scope="col">Quantity</th><th scope="col">Fee</th></tr></thead><tbody>{researchResult.fills.slice(fillPage * 10, fillPage * 10 + 10).map(fill => <tr key={fill.execution_id}><td>{fill.execution_id}</td><td>{fill.order_id}</td><td>{fill.time_ns}</td><td>{fill.side}</td><td>{fill.price_research_units}</td><td>{fill.quantity}</td><td>{fill.fee_research_units}</td></tr>)}</tbody></table></div>
              <p><button disabled={fillPage === 0} onClick={() => setFillPage(page => page - 1)}>Previous executions</button> Page {fillPage + 1} of {Math.ceil(researchResult.fills.length / 10)} <button disabled={(fillPage + 1) * 10 >= researchResult.fills.length} onClick={() => setFillPage(page => page + 1)}>Next executions</button></p>
            </>}
          </details>
        </section>}
    </div>
  );
}
