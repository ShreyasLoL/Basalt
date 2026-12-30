import { useState } from "react";
import { Diagnostics } from "./AxiomDiagnostics";
import { PageHeader } from "./WorkspaceUI";
import { fmt, design, reportLimit, snapshot, type Snapshot } from "./axiom";
import "./axiom.css";

function save(name: string, text: string) {
  const link = document.createElement("a");
  const url = URL.createObjectURL(new Blob([text], { type: "application/json" }));
  link.href = url;
  link.download = name;
  document.body.appendChild(link);
  try { link.click(); } finally {
    link.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
  }
}

function PlanEditor() {
  const [scenario, choose] = useState("equilibrium");
  const [seeds, setSeeds] = useState("42, 101, 307");
  const [sizes, setSizes] = useState("24, 96");
  const [steps, setSteps] = useState("600");
  const [bonus, setBonus] = useState("2500");
  const [error, warn] = useState("");
  return <form onSubmit={e => {
    e.preventDefault();
    try { save("study.json", design(scenario, seeds, sizes, steps, bonus)); warn(""); }
    catch (e) { warn(String(e)); }
  }}>
    <h2>Design a paired study</h2>
    <p>Compare the selected economy with a version that pays a wage bonus from positive surplus. Samples are taken every 60 steps.</p>
    <div className="ax-controls">
      <label>Scenario<select value={scenario} onChange={e => choose(e.target.value)}>
        <option value="equilibrium">Equilibrium · shocks</option><option value="steady">Steady</option>
      </select></label>
      <label>Seeds<input value={seeds} onChange={e => setSeeds(e.target.value)} maxLength={2688} /></label>
      <label>Population sweep<input value={sizes} onChange={e => setSizes(e.target.value)} maxLength={384} /></label>
      <label>Steps<input value={steps} onChange={e => setSteps(e.target.value)} inputMode="numeric" /></label>
      <label>Bonus (basis points)<input value={bonus} onChange={e => setBonus(e.target.value)} inputMode="numeric" /></label>
      <button className="primary-button">Save plan</button>
    </div>
    {error && <p role="alert">{error}</p>}
  </form>;
}

const fields = new Map([
  ["failures", "Failed companies"], ["consumption", "Household spending"], ["labour", "Labour income"],
  ["inputs", "Input payments"], ["dividends", "Dividends"], ["paired", "Two-sided samples (%)"],
  ["idle", "Idle intervals (%)"], ["fills", "Fills"], ["maker_share", "Maker unit share (%)"],
  ["maker_passive", "Maker passive share (%)"], ["max_deviation", "Worst anchor gap (%)"],
  ["top", "Largest wealth share (%)"], ["drawdown", "Worst drawdown (%)"],
  ["mean_sales_hhi", "Sales concentration (HHI)"],
]);



function Comparison({ data }: { data: Snapshot }) {
  const [field, select] = useState("failures");
  const scale = fields.get(field)?.includes("%") ? 100 : 1;
  const show = (n?: number | null) => fmt(n, scale);
  return <section className="panel">
    <div className="ax-row"><h2>Across seeds</h2>
      <select aria-label="Comparison metric" value={field} onChange={e => select(e.target.value)}>
        {[...fields].map(([key, title]) => <option key={key} value={key}>{title}</option>)}
      </select>
    </div>
    <p>Money in {data.currency} minor units. Δ is the mean paired change from control at the same grid point. Percentage changes in points. The 95% bootstrap interval is exploratory. A dash marks unavailable estimates.</p>
    <div className="table-scroll" tabIndex={0}><table aria-label="Seed distributions">
      <thead><tr>{["Case", "Point", "Traders", "Used / planned", "Q1", "Median", "Q3", "Pairs", "Mean Δ", "95% interval"].map(h => <th key={h}>{h}</th>)}</tr></thead>
      <tbody>{data.groups.map((g, i) => {
        const m = g.metrics.get(field);
        return <tr key={i}><td>{g.name}</td><td>{g.point}</td><td>{g.traders}</td>
          <td>{m?.n ?? 0} / {g.n}</td><td>{show(m?.q1)}</td><td>{show(m?.median)}</td>
          <td>{show(m?.q3)}</td><td>{m?.pairs ?? 0}</td><td>{show(m?.delta)}</td>
          <td>{m?.ci?.map(show).join(" to ") ?? "—"}</td></tr>;
      })}</tbody>
    </table></div>
    <details><summary>Run ledger · {data.runs.length} planned</summary>
      <p>Use the row number with --select to regenerate detailed observations for a different run.</p>
      <div className="table-scroll" tabIndex={0}><table aria-label="Run ledger">
        <thead><tr>{["#", "Case", "Point", "Scenario", "Seed", "Steps", "Status", fields.get(field), "State prefix / issue"].map(h => <th key={h}>{h}</th>)}</tr></thead>
        <tbody>{data.runs.map((r, i) => {
          const n = r.metrics[field];
          return <tr key={i}><td>{i}</td><td>{r.name}</td><td>{r.point}</td><td>{r.scenario}</td>
            <td>{r.seed}</td><td>{r.steps}</td><td>{r.status}</td>
            <td>{typeof n === "number" && Number.isFinite(n) ? show(n) : "—"}</td>
            <td>{r.state.slice(0, 12) || r.error || "—"}</td></tr>;
        })}</tbody>
      </table></div>
    </details>
  </section>;
}

function Study({ data }: { data: Snapshot }) {
  const r = data.runs[data.selected];
  const done = data.runs.filter(run => run.status === "complete").length;
  return <>
    <section className="panel">
      <div className="ax-row">
        <h2>{done} / {data.runs.length} completed</h2>
        <progress aria-label="Completed runs" value={done} max={data.runs.length} />
        <button className="subtle-button" onClick={() => save("study.json", data.plan)}>Save original plan</button>
        <button className="subtle-button" onClick={() => save("report.json", data.text)}>Export snapshot</button>
      </div>
      <p>{done < data.runs.length ? "Partial result. Check the run ledger before drawing conclusions. " : ""}
        Imported metadata is unauthenticated. Regenerate from the collection to verify artifacts.</p>
      <details><summary>Reproduction details</summary>
        <p>Collection {data.collection}<br />Worker {data.worker}<br />Run #{data.selected} · {r.build || r.status} · {r.source} {r.dirty && "(local changes)"}<br />Terminal state {r.state || "unavailable"}</p>
        <pre>{data.plan}</pre>
      </details>
    </section>
    <Comparison data={data} />
    <Diagnostics key={data.collection + data.selected} data={data} />
  </>;
}

export function AxiomLab() {
  const [history, store] = useState<Snapshot[]>([]);
  const [current, select] = useState(0);
  const [busy, setBusy] = useState(false);
  const [error, warn] = useState("");
  const report = history[current];
  async function open(file: File) {
    setBusy(true);
    warn("");
    try {
      if (file.size > reportLimit) throw new Error("Snapshot exceeds 16 MiB.");
      const next = snapshot(await file.text());
      store(previous => [next, ...previous].slice(0, 4));
      select(0);
    } catch {
      warn("Could not read this snapshot. Choose a schema 1 Axiom report up to 16 MiB.");
    } finally { setBusy(false); }
  }
  return <div className="axiom">
    <PageHeader title="Economic Research" subtitle="Compare two scenarios across the same seeds. Reports stay in this browser session." />
    <section className="panel">
      <div className="ax-row">
        <label>Open report<input type="file" accept=".json" disabled={busy} onChange={e => {
          const file = e.target.files?.[0];
          e.target.value = "";
          if (file) void open(file);
        }} /></label>
        {report && <label>Recent snapshots<select value={current} onChange={e => select(+e.target.value)}>
          {history.map((s, i) => <option key={i} value={i}>{i + 1} · {s.collection.slice(0, 10)} · run {s.selected}</option>)}
        </select></label>}
      </div>
      {busy && <p role="status">Reading local snapshot…</p>}
      {error && <p role="alert">{error}</p>}
      {!report && <p>No study open. Load a local analysis report or prepare a new experiment below.</p>}
      <details open={!report}><summary>Plan and run locally</summary>
        <PlanEditor />
        <details><summary>Run the saved plan from the command line</summary>
        <p>Place study.json in the repository root and use a fresh output folder. Run the second command during or after execution. Choose a new report filename for each snapshot.</p>
        <pre>python -B -m scripts.axiom.run study.json out/study --worker build-genesis-verify/basalt_axiom.exe --jobs 2{"\n"}python -B -m scripts.axiom.analyze out/study out/report.json --select 0</pre>
        <p>Repeat the first command to resume. Use --retry for recorded failures after investigating the cause. The browser cannot launch processes.</p>
        </details>
      </details>
    </section>
    {report && <Study data={report} />}
  </div>;
}
