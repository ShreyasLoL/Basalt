import { lazy, memo, Suspense, useState } from "react";
import { useWorkstation } from "./store";
import type { ApiMode, HistoryInterval } from "./types";

const HistoryView = lazy(() => import("./ChartHistory")
  .catch(() => ({ default: () => <p role="alert">Chart files unavailable. Reconnect to the gateway and reload.</p> })));

interface ChartPanelProps {
  instrumentId: string | null;
  mode?: ApiMode;
  expanded?: boolean;
}

const LEGACY_NO_HISTORY_MESSAGE =
  "Historical bars are unavailable — no history in legacy mode.";

export const ChartPanel = memo(function ChartPanel({ instrumentId, mode, expanded = false }: ChartPanelProps) {
  const storeMode = useWorkstation((state) => state.mode);
  const health = useWorkstation(state => state.health);
  const intervals = health?.historicalBarIntervals ?? ["1m"];
  const [preferred, setPreferred] = useState<HistoryInterval>("1s");
  const interval = intervals.includes(preferred) ? preferred : intervals[0] ?? "1m";
  const effectiveMode = mode ?? storeMode;
  const unavailable = effectiveMode === "legacy" || instrumentId === "SIM:LEGACY" ? LEGACY_NO_HISTORY_MESSAGE
    : !instrumentId ? "Select an instrument to load its history."
    : effectiveMode !== "v1" ? "Historical bars require a REST v1 connection."
    : health?.historicalBarsAvailable === false || !intervals.length
      ? "This gateway does not provide one-minute bars. Market Watch shows the latest quotes." : null;

  return <section className="panel chart-panel" data-expanded={expanded}>
    <div className="section-heading history-heading">
      <div>
        <div className="eyebrow">Price history</div>
        <h2>{instrumentId ? "Instrument " + instrumentId : "Market chart"}</h2>
      </div>
      {!unavailable && intervals.length > 1 && <div className="history-intervals" role="group" aria-label="Chart interval">
        {intervals.map(value => <button type="button" key={value} aria-pressed={value === interval}
          onClick={() => setPreferred(value)}>{value === "1s" ? "1 second" : "1 minute"}</button>)}
      </div>}
    </div>
    {unavailable || !instrumentId ? <p role="status">{unavailable}</p> :
      <Suspense fallback={<p role="status">Loading price history…</p>}>
        <HistoryView key={JSON.stringify([instrumentId, interval])} instrumentId={instrumentId} interval={interval} />
      </Suspense>}
  </section>;
});
