import { useEffect, useRef, useState } from "react";
import type { Time, UTCTimestamp } from "lightweight-charts";

export interface SandboxBar { start_ns: number; open: number; high: number; low: number; close: number; volume: number; trade_count?: number; finalized?: boolean }

export function SandboxChart({ bars, truncated, currency }: { bars: SandboxBar[]; truncated: boolean; currency: string }) {
  const container = useRef<HTMLDivElement>(null);
  const [chartError, setChartError] = useState(false);
  useEffect(() => {
    const element = container.current;
    if (!element || bars.length === 0) return;
    let disposed = false;
    let chart: import("lightweight-charts").IChartApi | undefined;
    setChartError(false);
    void import("lightweight-charts").then(({ createChart, CandlestickSeries, ColorType }) => {
      if (disposed) return;
      const theme = getComputedStyle(element);
      const color = (name: string) => theme.getPropertyValue(name).trim();
      const virtualLabel = (seconds: number) => `T+${Math.floor(seconds / 60)}m`;
      chart = createChart(element, {
        autoSize: true,
        layout: { background: { type: ColorType.Solid, color: color("--chart-canvas") }, textColor: color("--muted"), fontFamily: theme.fontFamily },
        grid: { vertLines: { color: color("--chart-grid") }, horzLines: { color: color("--chart-grid") } },
        timeScale: { timeVisible: true, tickMarkFormatter: (time: Time) => typeof time === "number" ? virtualLabel(time) : "" },
        localization: { timeFormatter: (time: Time) => typeof time === "number" ? virtualLabel(time) : "" },
      });
      const up = color("--green"), down = color("--red");
      chart.addSeries(CandlestickSeries, { upColor: up, downColor: down, borderUpColor: up, borderDownColor: down,
        wickUpColor: up, wickDownColor: down, priceFormat: { type: "price", precision: 0, minMove: 1 } })
        .setData(bars.map(bar => ({ time: Math.floor(bar.start_ns / 1_000_000_000) as UTCTimestamp,
          open: bar.open, high: bar.high, low: bar.low, close: bar.close })));
      chart.timeScale().fitContent();
    }).catch(() => { if (!disposed) { chart?.remove(); chart = undefined; setChartError(true); } });
    return () => { disposed = true; chart?.remove(); };
  }, [bars]);
  const format = new Intl.NumberFormat();
  return <section className="panel chart-panel" data-populated={bars.length > 0 && !chartError} aria-labelledby="sandbox-chart-title">
    <div className="section-heading"><div><div className="eyebrow">Committed executions</div><h2 id="sandbox-chart-title">Sandbox price history</h2></div><span className="quiet-label">1 minute · {bars.length} bars</span></div>
    <p>Trade-derived candles in {currency} minor units. Time labels represent virtual minutes from zero. Empty intervals are omitted; the current interval remains active.</p>
    {truncated && <p>Older candles are not shown.</p>}
    {bars.length === 0 ? <p>No candles yet. Executions create price history.</p> : <>
      <div className="chart-wrap"><div className="chart-canvas" ref={container} role="img" aria-label={`Sandbox candle chart, ${bars.length} bars, latest close ${format.format(bars[bars.length - 1].close)} ${currency} minor units`} /></div>
      {chartError && <p role="status">Chart rendering is unavailable; candle values are listed below.</p>}
      <details className="metric-reference"><summary>View candle values</summary><div className="table-scroll candle-history" role="region" tabIndex={0} aria-label="Sandbox candle values"><table><thead><tr><th>Virtual minute</th><th>Open</th><th>High</th><th>Low</th><th>Close</th><th>Volume</th><th>Trades</th><th>Interval</th></tr></thead><tbody>{bars.map(bar => <tr key={bar.start_ns}><th scope="row">{format.format(Math.floor(bar.start_ns / 60_000_000_000))}</th><td>{format.format(bar.open)}</td><td>{format.format(bar.high)}</td><td>{format.format(bar.low)}</td><td>{format.format(bar.close)}</td><td>{format.format(bar.volume)}</td><td>{bar.trade_count === undefined ? "Unavailable" : format.format(bar.trade_count)}</td><td>{bar.finalized === undefined ? "Unavailable" : bar.finalized ? "Finalized" : "Active"}</td></tr>)}</tbody></table></div></details>
    </>}
  </section>;
}
