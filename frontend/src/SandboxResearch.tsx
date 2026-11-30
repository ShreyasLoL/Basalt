import { useState } from "react";
import { fetchOptional } from "./api";

type ResearchResult = { environment: string; world_id: string; world_revision: number; instrument_id: number; currency: string;
  source: string; strategy: string; fast_period: number; slow_period: number; bar_count: number; test_bar_count: number; history_truncated: boolean;
  dataset_sha256: string; output_sha256: string; valid: boolean; invalid_reason: string; execution_count: number;
  final_equity_research_units: string | null; initial_cash_research_units: string; warnings: string[] };

const numberFormat = new Intl.NumberFormat();
function safeNumbers(value: unknown): boolean {
  if (typeof value === "number") return Number.isSafeInteger(value);
  if (Array.isArray(value)) return value.every(safeNumbers);
  if (value && typeof value === "object") return Object.values(value).every(safeNumbers);
  return true;
}

export function SandboxResearch({ worldId, instrumentId, symbol, currency }: { worldId: string; instrumentId?: number; symbol: string; currency: string }) {
  const [researchResult, setResearchResult] = useState<ResearchResult | null>(null);
  const [researchError, setResearchError] = useState("");
  const [researchBusy, setResearchBusy] = useState(false);
  async function runResearch(instrument: number) {
    setResearchBusy(true); setResearchError(""); setResearchResult(null);
    try {
      const result = await fetchOptional<ResearchResult>(`/api/v1/sandbox/worlds/${encodeURIComponent(worldId)}/markets/${instrument}/research/baseline`, { method: "POST", body: "{}" });
      if (!safeNumbers(result) || result.environment !== "SANDBOX" || result.world_id !== worldId || result.instrument_id !== instrument ||
          ![result.world_revision, result.bar_count, result.test_bar_count, result.execution_count].every(value => Number.isSafeInteger(value) && value >= 0) ||
          typeof result.valid !== "boolean" || typeof result.history_truncated !== "boolean" || typeof result.dataset_sha256 !== "string" ||
          typeof result.output_sha256 !== "string" || typeof result.currency !== "string" || typeof result.invalid_reason !== "string" ||
          (result.final_equity_research_units !== null && typeof result.final_equity_research_units !== "string") ||
          !Array.isArray(result.warnings) || !result.warnings.every(warning => typeof warning === "string"))
        throw new Error("Research result cannot be displayed safely.");
      setResearchResult(result);
    } catch (cause) { setResearchError(cause instanceof Error ? cause.message : "Research run unavailable."); }
    finally { setResearchBusy(false); }
  }
  return (
      <section className="panel sandbox-research" aria-labelledby="sandbox-research-title">
        <h2 id="sandbox-research-title">Sandbox research baseline</h2>
        <p>Run a separate SMA(1,2) backtest on finalized one-minute synthetic candles for {symbol}. Only the final portion is used as the test split; the strategy is not trained. It starts with 1,000 {currency}, uses one-unit orders and next-bar-open fills, and assumes zero fees and slippage. This is an illustrative simulation, not a forecast.</p>
        <button className="subtle-button" disabled={researchBusy || !instrumentId} onClick={() => void runResearch(instrumentId!)}>{researchBusy ? "Running baseline…" : "Run Sandbox baseline"}</button>
        {researchError && <p role="alert">{researchError}</p>}
        {researchResult && <div role="status"><p>Instrument {researchResult.instrument_id} · world revision {numberFormat.format(researchResult.world_revision)} · {researchResult.bar_count} finalized bars · {researchResult.test_bar_count} test bars · {researchResult.history_truncated ? "Earlier history omitted" : "Retained history complete"}</p>
          <p>{researchResult.valid ? "Run valid" : `Run invalid: ${researchResult.invalid_reason}`} · Test executions {numberFormat.format(researchResult.execution_count)} · Final test equity {researchResult.final_equity_research_units ?? "unavailable"} research units (10,000 per {researchResult.currency}).</p>
          <p>Dataset SHA-256: {researchResult.dataset_sha256} · Output SHA-256: {researchResult.output_sha256 || "unavailable"}</p>
          {researchResult.warnings.length > 0 && <p>Warnings: {researchResult.warnings.join("; ")}</p>}
        </div>}
      </section>
  );
}
