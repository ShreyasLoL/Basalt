import { memo, useEffect, useRef, useState } from "react";
import type { IChartApi, UTCTimestamp } from "lightweight-charts";
import { formatEventTime, formatMoney } from "./format";
import { ApiError, fetchOptional } from "./api";
import { useWorkstation } from "./store";
import type { ApiMode } from "./types";

interface BarResponse {
  bars?: Array<{
    open_time_ns: number;
    open_micro: number;
    high_micro: number;
    low_micro: number;
    close_micro: number;
  }>;
}

interface ChartPanelProps {
  instrumentId: string | null;
  mode?: ApiMode;
  expanded?: boolean;
}

const LEGACY_NO_HISTORY_MESSAGE =
  "Historical bars are unavailable — no history in legacy mode.";

export const ChartPanel = memo(function ChartPanel({ instrumentId, mode, expanded = false }: ChartPanelProps) {
  const storeMode = useWorkstation((state) => state.mode);
  const supportsHistory = useWorkstation(state => state.health?.historicalBarsAvailable !== false);
  const effectiveMode = mode ?? storeMode;
  const containerRef = useRef<HTMLDivElement | null>(null);
  const chartRef = useRef<IChartApi | null>(null);
  const [attempt, setAttempt] = useState(0);
  const [history, setHistory] = useState<NonNullable<BarResponse["bars"]>>([]);
  const [plottedCount, setPlottedCount] = useState(0);
  const count = history.length;
  const [feedback, setFeedback] = useState("");
  const [failed, setFailed] = useState(false);
  const available = effectiveMode === "v1" && supportsHistory && !!instrumentId && instrumentId !== "SIM:LEGACY";
  const message = effectiveMode === "legacy" || instrumentId === "SIM:LEGACY" ? LEGACY_NO_HISTORY_MESSAGE
    : !instrumentId ? "Select an instrument to load its history."
    : effectiveMode !== "v1" ? "Historical bars require a REST v1 connection."
    : !supportsHistory ? "This gateway does not provide one-minute bars. Market Watch shows the latest quotes." : feedback;

  useEffect(() => {
    const controller = new AbortController();
    const container = containerRef.current;
    let chart: IChartApi | undefined;
    setHistory([]);
    setPlottedCount(0);
    setFailed(false);
    if (!available || !container) {
      setFeedback("");
      return;
    }
    setFeedback("Loading historical bars…");

    async function loadChart(element: HTMLDivElement) {
      const response = await fetchOptional<BarResponse>(
        "/api/v1/instruments/" + encodeURIComponent(instrumentId!) + "/bars?interval=1m&limit=300",
        { signal: controller.signal },
      );
      if (controller.signal.aborted) return;
      const rawBars = Array.isArray(response?.bars) ? response.bars : [];
      const history = rawBars.filter((bar) =>
        bar !== null && typeof bar === "object" &&
        Number.isFinite(bar.open_time_ns) &&
        Number.isFinite(bar.open_micro) &&
        Number.isFinite(bar.high_micro) &&
        Number.isFinite(bar.low_micro) &&
        Number.isFinite(bar.close_micro),
      );
      setHistory(history);
      const barsByTime = new Map<UTCTimestamp, { time: UTCTimestamp; open: number; high: number; low: number; close: number }>();
      for (const bar of history) {
        const time = Math.floor(bar.open_time_ns / 1_000_000_000) as UTCTimestamp;
        barsByTime.set(time, {
          time,
          open: bar.open_micro / 10_000, high: bar.high_micro / 10_000,
          low: bar.low_micro / 10_000, close: bar.close_micro / 10_000,
        });
      }
      const bars = Array.from(barsByTime.values()).sort((left, right) => left.time - right.time);
      setPlottedCount(bars.length);
      if (!bars.length) {
        setFeedback("No bars are available for this instrument and interval.");
        return;
      }
      const { createChart, CandlestickSeries, ColorType } = await import("lightweight-charts");
      if (controller.signal.aborted) return;
      const theme = getComputedStyle(element);
      const color = (name: string) => theme.getPropertyValue(name).trim();
      const grid = color("--chart-grid");
      chart = createChart(element, {
        autoSize: true,
        layout: { background: { type: ColorType.Solid, color: color("--chart-canvas") }, textColor: color("--muted"), fontFamily: theme.fontFamily },
        grid: { vertLines: { color: grid }, horzLines: { color: grid } },
        rightPriceScale: { borderColor: grid },
        timeScale: { borderColor: grid, timeVisible: true },
        crosshair: { vertLine: { color: color("--accent") }, horzLine: { color: color("--accent") } },
      });
      const up = color("--green"), down = color("--red");
      chart.addSeries(CandlestickSeries, {
        upColor: up, downColor: down, borderUpColor: up, borderDownColor: down,
        wickUpColor: up, wickDownColor: down, priceFormat: { type: "price", precision: 4, minMove: 0.0001 },
      }).setData(bars);
      chart.timeScale().fitContent();
      chartRef.current = chart;
      setFeedback("");
    }
    void loadChart(container).catch((error: unknown) => {
      if (controller.signal.aborted) return;
      chart?.remove();
      chart = undefined;
      setFailed(true);
      setFeedback(error instanceof ApiError ? error.message : "Could not display historical bars.");
    });
    return () => { controller.abort(); chartRef.current = null; chart?.remove(); };
  }, [instrumentId, available, attempt]);

  return (
    <section className="panel chart-panel" data-expanded={expanded} data-populated={available && count > 0 && !failed}>
      <div className="section-heading">
        <div>
          <div className="eyebrow">Price history</div>
          <h2>Candlestick price history</h2>
        </div>
        <span className="quiet-label">1 minute · {count > 0 ? count + " bars" : "no bars"}</span>
      </div>
      <div className="chart-wrap">
        <div className="chart-canvas" ref={containerRef} role="img" aria-label={"Candlestick price chart for " + (instrumentId ?? "no selected instrument")} />
        {(count === 0 || failed) && <div className="chart-empty"><div role="status">{message}</div>{available && failed && <button className="subtle-button" onClick={() => setAttempt(value => value + 1)}>Retry history</button>}</div>}
      </div>
      {available && count > 0 && !feedback && <div className="chart-actions">
        <button className="subtle-button" onClick={() => chartRef.current?.timeScale().fitContent()}>Fit history</button>
        {plottedCount > 30 && <button className="subtle-button" onClick={() => chartRef.current?.timeScale().setVisibleLogicalRange({ from: plottedCount - 30, to: plottedCount - 1 })}>Last 30 bars</button>}
      </div>}
      {count > 0 && <details className="metric-reference">
        <summary>Historical bars ({count})</summary>
        <div className="table-scroll candle-history" role="region" aria-label="Historical candle values" tabIndex={0}>
          <table><thead><tr><th>Open time (ms)</th><th>Open</th><th>High</th><th>Low</th><th>Close</th></tr></thead>
            <tbody>{history.map((bar, index) => <tr key={`${bar.open_time_ns}-${index}`}><th scope="row">{formatEventTime(bar.open_time_ns)}</th>
              <td>{formatMoney(bar.open_micro)}</td><td>{formatMoney(bar.high_micro)}</td>
              <td>{formatMoney(bar.low_micro)}</td><td>{formatMoney(bar.close_micro)}</td>
            </tr>)}</tbody>
          </table>
        </div>
      </details>}
    </section>
  );
});
