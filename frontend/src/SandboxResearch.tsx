import { useState } from "react";
import { fetchOptional } from "./api";

type EquityPoint = { time_ns: string; equity_research_units: string };
type Fill = { execution_id: string; order_id: string; time_ns: string; side: "BUY" | "SELL"; price_research_units: string; quantity: string; fee_research_units: string };
type ResearchResult = { environment: string; world_id: string; world_revision: number; instrument_id: number; currency: string;
  seed: string; source: string; strategy: string; fast_period: number; slow_period: number; order_quantity: number; price_scale: number; cost_model: string; execution_model: string; test_start_ns: string; test_end_ns: string; bar_count: number; test_bar_count: number; history_truncated: boolean;
  dataset_sha256: string; output_sha256: string; valid: boolean; invalid_reason: string; execution_count: number;
  final_equity_research_units: string | null; initial_cash_research_units: string; equity_curve: EquityPoint[]; fills: Fill[]; warnings: string[] };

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
  const [equityPage, setEquityPage] = useState(0);
  const [fillPage, setFillPage] = useState(0);
  async function runResearch(instrument: number) {
    setResearchBusy(true); setResearchError(""); setResearchResult(null); setEquityPage(0); setFillPage(0);
    try {
      const result = await fetchOptional<ResearchResult>(`/api/v1/sandbox/worlds/${encodeURIComponent(worldId)}/markets/${instrument}/research/baseline`, { method: "POST", body: "{}" });
      if (!safeNumbers(result) || result.environment !== "SANDBOX" || result.world_id !== worldId || result.instrument_id !== instrument ||
          ![result.world_revision, result.bar_count, result.test_bar_count, result.execution_count].every(value => Number.isSafeInteger(value) && value >= 0) ||
          typeof result.valid !== "boolean" || typeof result.history_truncated !== "boolean" || typeof result.dataset_sha256 !== "string" ||
          typeof result.output_sha256 !== "string" || result.currency !== currency || typeof result.invalid_reason !== "string" ||
          result.source !== "SYNTHETIC_VIRTUAL_TIME" || result.strategy !== "SMA_CROSSOVER" || result.cost_model !== "ZERO_FEES_ZERO_SLIPPAGE" || result.execution_model !== "NEXT_BAR_OPEN" ||
          ![result.fast_period, result.slow_period, result.order_quantity, result.price_scale].every(value => Number.isSafeInteger(value) && value > 0) ||
          ![result.seed, result.test_start_ns, result.test_end_ns, result.initial_cash_research_units].every(value => typeof value === "string" && /^\d+$/.test(value)) ||
          (result.final_equity_research_units !== null && typeof result.final_equity_research_units !== "string") ||
          !Array.isArray(result.equity_curve) || !result.equity_curve.every(point => point && typeof point.time_ns === "string" && /^\d+$/.test(point.time_ns) && typeof point.equity_research_units === "string" && /^-?\d+$/.test(point.equity_research_units)) ||
          !Array.isArray(result.fills) || result.fills.length !== result.execution_count || !result.fills.every(fill => fill && ["BUY", "SELL"].includes(fill.side) && [fill.execution_id, fill.order_id, fill.time_ns, fill.price_research_units, fill.quantity, fill.fee_research_units].every(value => typeof value === "string" && /^\d+$/.test(value))) ||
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
          <p>{researchResult.valid ? "Run valid" : `Run invalid: ${researchResult.invalid_reason}`} · Test executions {numberFormat.format(researchResult.execution_count)} · Final test equity {researchResult.final_equity_research_units ?? "unavailable"} research units ({numberFormat.format(researchResult.price_scale)} per {researchResult.currency}).</p>
          <p>Seed {researchResult.seed} · SMA periods {researchResult.fast_period}, {researchResult.slow_period} · Order quantity {researchResult.order_quantity} · Initial test cash {researchResult.initial_cash_research_units} research units · Test virtual time [{researchResult.test_start_ns}, {researchResult.test_end_ns}) ns.</p>
          <p>Dataset SHA-256: {researchResult.dataset_sha256} · Output SHA-256: {researchResult.output_sha256 || "unavailable"}</p>
          {researchResult.warnings.length > 0 && <p>Warnings: {researchResult.warnings.join("; ")}</p>}
          <details><summary>Test equity path ({researchResult.equity_curve.length} points)</summary>
            <p>Virtual time in nanoseconds; equity uses research units ({numberFormat.format(researchResult.price_scale)} per {researchResult.currency}).</p>
            {researchResult.equity_curve.length === 0 ? <p>No equity points are available.</p> : <>
              <div className="table-scroll" role="region" aria-label="Test equity path" tabIndex={0}><table><thead><tr><th scope="col">Virtual time (ns)</th><th scope="col">Equity (research units)</th></tr></thead><tbody>{researchResult.equity_curve.slice(equityPage * 10, equityPage * 10 + 10).map((point, index) => <tr key={equityPage * 10 + index}><td>{point.time_ns}</td><td>{point.equity_research_units}</td></tr>)}</tbody></table></div>
              <p><button disabled={equityPage === 0} onClick={() => setEquityPage(page => page - 1)}>Previous equity points</button> Page {equityPage + 1} of {Math.ceil(researchResult.equity_curve.length / 10)} <button disabled={(equityPage + 1) * 10 >= researchResult.equity_curve.length} onClick={() => setEquityPage(page => page + 1)}>Next equity points</button></p>
            </>}
          </details>
          <details><summary>Simulated test executions ({researchResult.fills.length})</summary>
            {researchResult.fills.length === 0 ? <p>No simulated executions in the test split.</p> : <>
              <p>These are backtest fills, not Sandbox exchange trades. Prices and fees use research units.</p>
              <div className="table-scroll" role="region" aria-label="Simulated test executions" tabIndex={0}><table><thead><tr><th scope="col">Execution</th><th scope="col">Order</th><th scope="col">Virtual time (ns)</th><th scope="col">Side</th><th scope="col">Price</th><th scope="col">Quantity</th><th scope="col">Fee</th></tr></thead><tbody>{researchResult.fills.slice(fillPage * 10, fillPage * 10 + 10).map(fill => <tr key={fill.execution_id}><td>{fill.execution_id}</td><td>{fill.order_id}</td><td>{fill.time_ns}</td><td>{fill.side}</td><td>{fill.price_research_units}</td><td>{fill.quantity}</td><td>{fill.fee_research_units}</td></tr>)}</tbody></table></div>
              <p><button disabled={fillPage === 0} onClick={() => setFillPage(page => page - 1)}>Previous executions</button> Page {fillPage + 1} of {Math.ceil(researchResult.fills.length / 10)} <button disabled={(fillPage + 1) * 10 >= researchResult.fills.length} onClick={() => setFillPage(page => page + 1)}>Next executions</button></p>
            </>}
          </details>
        </div>}
      </section>
  );
}
