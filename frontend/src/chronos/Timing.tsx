import { pathLabels, type Result } from "./model";
import { paths } from "./plan";
import type { OutputProps } from "./Execution";

const labels = { ...pathLabels, waiting: "Queue wait", sent_to_completion: "Send to completion",
  quote_age: "Quote age", news_age: "News age" };

export function mean(values?: Result["observed"]["waiting"]) {
  if (!values || !values.count || values.sum_ns == null || !/^-?\d+$/.test(values.sum_ns)) return "—";
  const count = BigInt(values.count);
  if (count <= 0n) return "—";
  const sum = BigInt(values.sum_ns);
  const negative = sum < 0n;
  const abs = negative ? -sum : sum;
  const tenths = (abs * 10n + count / 2n) / count;
  return (negative && tenths > 0n ? "-" : "") + String(tenths / 10n) + "." + String(tenths % 10n);
}

export function Timing({ result }: OutputProps) {
  const { observed, summary } = result;
  return <div className="ch-stack">
    <h2>Observed latency</h2>
    <p>Completed intervals in virtual nanoseconds. Means include zero-delay events. Information age runs from publication to observation.</p>
    <div className="table-scroll" tabIndex={0}><table aria-label="Measured latency">
      <thead><tr>{["Path", "Count", "Min", "Mean", "Max"].map(x => <th key={x}>{x}</th>)}</tr></thead>
      <tbody>{([...paths, "waiting", "sent_to_completion", "quote_age", "news_age"] as const).map(k => {
        const v = observed[k];
        return <tr key={k}><td>{labels[k]}</td><td>{v?.count ?? "—"}</td><td>{v?.min_ns ?? "—"}</td>
          <td>{mean(v)}</td><td>{v?.max_ns ?? "—"}</td></tr>;
      })}</tbody>
    </table></div>
    <h3>Strategy and delivery load</h3>
    <div className="ch-grid">{[["Decisions", summary.decisions], ["Skipped wakes", summary.skipped],
      ["Quotes", summary.quotes], ["Market deliveries", summary.deliveries], ["Peak queue", summary.peak_pending],
      ["Operating periods", summary.periods]].map(([label, value]) =>
      <div key={label} className="ch-stat"><span>{label}</span><strong>{typeof value === "number" ? value.toLocaleString() : "—"}</strong></div>)}</div>
  </div>;
}
