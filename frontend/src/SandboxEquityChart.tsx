export type EquityPoint = { time_ns: string; equity_research_units: string };
type ChartData = { points: string; minimum: string; maximum: string; first: string; last: string; firstTime: string; lastTime: string };

// Scale with integer arithmetic so large monetary values and timestamps never
// pass through floating point before their relative positions are established.
export function equityChartData(points: EquityPoint[]): ChartData | null {
  if (points.length < 2 || !points.every(point => /^\d+$/.test(point.time_ns) && /^-?\d+$/.test(point.equity_research_units))) return null;
  const times = points.map(point => BigInt(point.time_ns));
  if (times.some((time, index) => index > 0 && time <= times[index - 1])) return null;
  const values = points.map(point => BigInt(point.equity_research_units));
  let minimum = values[0], maximum = values[0];
  for (const value of values) { if (value < minimum) minimum = value; if (value > maximum) maximum = value; }
  const elapsed = times[times.length - 1] - times[0];
  const range = maximum - minimum;
  const coords = values.map((value, index) => {
    const x = Number((times[index] - times[0]) * 10000n / elapsed) / 100;
    const y = range === 0n ? 50 : 100 - Number((value - minimum) * 10000n / range) / 100;
    return `${x},${y}`;
  });
  return { points: coords.join(" "), minimum: minimum.toString(), maximum: maximum.toString(), first: values[0].toString(), last: values[values.length - 1].toString(), firstTime: times[0].toString(), lastTime: times[times.length - 1].toString() };
}

export function SandboxEquityChart({ points, currency, scale }: { points: EquityPoint[]; currency: string; scale: number }) {
  const data = equityChartData(points);
  if (!data) return <p>Chart unavailable: at least two ordered equity points are required. The values remain in the table below.</p>;
  return <figure className="sandbox-equity-chart">
    <svg viewBox="0 0 100 100" preserveAspectRatio="none" role="img" aria-label={`Synthetic test equity from ${data.first} to ${data.last} research units; range ${data.minimum} to ${data.maximum}.`}>
      <polyline points={data.points} fill="none" stroke="var(--amber)" strokeWidth="1.5" vectorEffect="non-scaling-stroke" />
    </svg>
    <figcaption>Virtual time {data.firstTime}–{data.lastTime} ns · Equity range {data.minimum}–{data.maximum} research units ({scale.toLocaleString()} per {currency}). Vertical scale fits this run.</figcaption>
  </figure>;
}
