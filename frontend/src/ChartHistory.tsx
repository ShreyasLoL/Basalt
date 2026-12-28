import { useEffect, useRef, useState } from "react";
import type { IChartApi, UTCTimestamp } from "lightweight-charts";
import { formatEventTime, formatMoney, formatNumber } from "./format";
import { ApiError } from "./api";
import type { HistoryInterval } from "./types";
import { fetchHistory, type HistoryWindow } from "./quoteHistory";

function utcTime(ns: string | number) {
  return new Date(Number(BigInt(ns) / 1_000_000n)).toISOString().slice(0, 19).replace("T", " ");
}

function QuoteSummary({ bars, quotes }: HistoryWindow) {
  if (!bars.length || !quotes?.asOf) return null;
  const last = bars[bars.length - 1];
  const count = bars.reduce((sum, bar) => sum + (bar.quote_count ?? 0), 0);
  return <>
    <dl className="quote-window">
      <div><dt>Latest quote</dt><dd>{formatMoney(last.close_micro)}</dd></div>
      <div><dt>Window high</dt><dd>{formatMoney(Math.max(...bars.map(bar => bar.high_micro)))}</dd></div>
      <div><dt>Window low</dt><dd>{formatMoney(Math.min(...bars.map(bar => bar.low_micro)))}</dd></div>
      <div><dt>Quotes shown</dt><dd>{formatNumber(count)}</dd></div>
    </dl>
    <p className="quote-cursor">{quotes.provider === "SYNTHETIC" ? "Simulation time" : "As of"} {utcTime(quotes.asOf)} UTC · Last bar open</p>
    {quotes.truncated && <p className="inline-notice">Older bars have left the session history.</p>}
    {quotes.limited && <p className="inline-notice">This view shows only the latest retained bars.</p>}
  </>;
}

function showPoints(result: HistoryWindow, interval: HistoryInterval) {
  return interval === "1s" && !!result.quotes && result.bars.length > 0 &&
    result.bars.every(bar => bar.quote_count === 1 && bar.low_micro === bar.high_micro);
}

function fitHistory(chart: IChartApi | null, count: number) {
  if (!chart) return;
  // One open minute at startup needs space on both sides to read its wick.
  if (count === 1) chart.timeScale().setVisibleLogicalRange({ from: -4, to: 4 });
  else chart.timeScale().fitContent();
}

export default function HistoryView({ instrumentId, interval }: { instrumentId: string; interval: HistoryInterval }) {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const chartRef = useRef<IChartApi | null>(null);
  const [attempt, setAttempt] = useState(0);
  const [result, setResult] = useState<HistoryWindow>({ bars: [] });
  const { bars: history, quotes } = result;
  const count = history.length;
  const [feedback, setFeedback] = useState("Loading historical bars…");
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    const container = containerRef.current;
    if (!container) return;
    const controller = new AbortController();
    let chart: IChartApi | undefined;
    setResult({ bars: [] });
    setFailed(false);
    setFeedback("Loading historical bars…");

    async function loadChart(element: HTMLDivElement) {
      const window = await fetchHistory(instrumentId, interval, controller.signal);
      if (controller.signal.aborted) return;
      setResult(window);
      const bars = window.bars.map(bar => ({
        time: Math.floor(bar.open_time_ns / 1_000_000_000) as UTCTimestamp,
        open: bar.open_micro / 10_000, high: bar.high_micro / 10_000,
        low: bar.low_micro / 10_000, close: bar.close_micro / 10_000,
      }));
      if (!bars.length) {
        setFeedback(window.quotes ? "No quotes recorded for instrument " + instrumentId + " in this session."
          : "No bars are available for this instrument and interval.");
        return;
      }
      const library = await import("lightweight-charts");
      const { createChart, CandlestickSeries, ColorType } = library;
      if (controller.signal.aborted) return;
      const theme = getComputedStyle(element);
      const color = (name: string) => theme.getPropertyValue(name).trim();
      const grid = color("--chart-grid");
      chart = createChart(element, {
        autoSize: true,
        layout: { background: { type: ColorType.Solid, color: color("--chart-canvas") }, textColor: color("--muted"), fontFamily: theme.fontFamily },
        grid: { vertLines: { color: grid }, horzLines: { color: grid } },
        rightPriceScale: { borderColor: grid },
        timeScale: { borderColor: grid, timeVisible: true, secondsVisible: interval === "1s" },
        crosshair: { vertLine: { color: color("--accent") }, horzLine: { color: color("--accent") } },
      });
      const priceFormat = { type: "price", precision: 4, minMove: 0.0001 } as const;
      if (showPoints(window, interval)) {
        // A lone quote has zero candle height. Never draw a line across missing samples.
        const consecutive = bars.every((bar, index) => index === 0 || bar.time === bars[index - 1].time + 1);
        chart.addSeries(library.LineSeries, {
          color: color("--amber"), priceFormat, lineVisible: consecutive, pointMarkersVisible: true,
          pointMarkersRadius: 3, lineWidth: 2,
        }).setData(bars.map(({ time, close }) => ({ time, value: close })));
      } else {
        const up = color("--green"), down = color("--red");
        chart.addSeries(CandlestickSeries, {
          upColor: up, downColor: down, borderUpColor: up, borderDownColor: down,
          wickUpColor: up, wickDownColor: down, priceFormat,
        }).setData(bars);
      }
      fitHistory(chart, bars.length);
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
  }, [instrumentId, interval, attempt]);

  return (
    <div className="history-view" data-populated={count > 0 && !failed}>
      <div className="history-meta">
        {quotes && <span className="eyebrow">{quotes.provider} · Quote prices</span>}
        <span className="quiet-label">{interval === "1s" ? "1 second" : "1 minute"} · {count ? count + (count === 1 ? " bar" : " bars") : "no bars"}</span>
      </div>
      <QuoteSummary {...result} />
      <div className="chart-wrap">
        <div className="chart-canvas" ref={containerRef} role="img"
          aria-label={(showPoints(result, interval) ? "Quote price chart for " : "Candlestick price chart for ") + instrumentId} />
        {(count === 0 || failed) && <div className="chart-empty"><div role="status">{feedback}</div>{failed && <button className="subtle-button" onClick={() => setAttempt(value => value + 1)}>Retry history</button>}</div>}
      </div>
      {count > 0 && !feedback && <div className="chart-actions">
        <button className="subtle-button" onClick={() => fitHistory(chartRef.current, count)}>Fit history</button>
        {count > 30 && <button className="subtle-button" onClick={() => chartRef.current?.timeScale().setVisibleLogicalRange({ from: count - 30, to: count - 1 })}>Last 30 bars</button>}
      </div>}
      {count > 0 && <details className="metric-reference">
        <summary>Historical bars ({count})</summary>
        <div className="table-scroll candle-history" role="region" aria-label="Historical candle values" tabIndex={0}>
          <table>
            {quotes && <caption>Quote prices in INR. A later interval closes the previous bar. Empty intervals are omitted.</caption>}
            <thead><tr><th>{quotes ? "Open time (UTC)" : "Open time (ms)"}</th><th>Open</th><th>High</th><th>Low</th><th>Close</th>
              {quotes && <><th>Quotes</th><th>Status</th></>}</tr></thead>
            <tbody>{history.map(bar => <tr key={bar.open_time_ns}><th scope="row">{quotes ? utcTime(bar.open_time_ns) : formatEventTime(bar.open_time_ns)}</th>
              <td>{formatMoney(bar.open_micro)}</td><td>{formatMoney(bar.high_micro)}</td>
              <td>{formatMoney(bar.low_micro)}</td><td>{formatMoney(bar.close_micro)}</td>
              {quotes && <><td>{formatNumber(bar.quote_count)}</td><td>{bar.finalized ? "Final" : "Open"}</td></>}
            </tr>)}</tbody>
          </table>
        </div>
      </details>}
    </div>
  );
}
