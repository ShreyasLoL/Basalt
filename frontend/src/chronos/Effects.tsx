import type { Study } from "./study";
const fmt = (x: number | null) => x == null ? "—" : x.toFixed(2);
export function Effects({ analysis }: Pick<Study,"analysis">) {
  return <details open>
    <summary>Paired differences · Current minus baseline</summary>
    <div className="table-scroll" tabIndex={0}><table aria-label="Paired effects">
      <thead><tr>{["Metric","Mean","Median","95% median interval","Range","Mean / SD","Signs + / − / 0","Sign p","Holm p"].map(s => <th key={s}>{s}</th>)}</tr></thead>
      <tbody>{analysis.map(r => <tr key={r.name}>
        <td>{r.name}</td><td>{fmt(r.mean)}</td><td>{r.median}</td><td>{r.interval?.join(" to ") ?? "Too few pairs"}</td>
        <td>{r.min} to {r.max}</td><td>{fmt(r.standardized)}</td><td>{r.positive} / {r.negative} / {r.tied}</td><td>{r.p?.toPrecision(3) ?? "—"}</td>
        <td>{r.holm?.toPrecision(3) ?? "—"}</td>
      </tr>)}</tbody>
    </table></div>
    <p>Sign tests exclude ties and assume independent pairs. Holm p adjusts for all displayed metrics in this study. Median intervals use order statistics and apply to one metric at a time.</p>
    <details><summary>Correlations between changes</summary>
      <div className="table-scroll" tabIndex={0}><table aria-label="Pearson correlations"><thead><tr><th>Metric</th>
        {analysis.map(r => <th key={r.name}>{r.name}</th>)}</tr></thead>
        <tbody>{analysis.map(r => <tr key={r.name}><td>{r.name}</td>{r.correlations.map((v,i) => <td key={i}>{fmt(v)}</td>)}</tr>)}</tbody>
      </table></div>
      <p>Missing coefficients indicate too few pairs or no variation.</p>
    </details>
  </details>;
}
