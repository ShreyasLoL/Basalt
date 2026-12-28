import { sameCheckpoint } from "./checkpoint";
import { download, readFile } from "./files";
import { ComparisonFiles } from "./ComparisonFiles";
import { execute } from "./runApi";
import { buildPlan, edit } from "./plan";
import type { Controller } from "./useSession";

interface FileProps { control: Controller }

export function RunFiles({ control }: FileProps) {
  const { draft, change, session, openCheckpoint, pending, work, warn, inform } = control;
  function savePlan() {
    try {
      download("plan", buildPlan(draft));
      warn("");
    } catch (e) { warn(String(e)); }
  }

  function open(file: File) {
    return work("Validating local file…", async signal => {
      if (file.size > 65536) throw new Error("The desktop file limit is 64 KiB.");
      const parsed = readFile(await file.text());
      if ("plan" in parsed) {
        const plan = parsed.plan;
        if (plan.max_events !== undefined && (!Number.isInteger(plan.max_events) || plan.max_events < 1 || plan.max_events > 100000))
          throw new Error("Choose a plan with an event budget between 1 and 100,000.");
        await execute({ ...plan, max_events: 0 }, signal);
        const next = edit(plan);
        buildPlan(next);
        return () => {
          change(next);
          inform("Plan loaded. Run from start to apply it.");
        };
      }
      const cp = parsed.checkpoint;
      const result = await execute({ schema: 1, resume: cp, until_ns: cp.time_ns, max_events: 0 }, signal);
      if (!sameCheckpoint(cp, result.checkpoint)) throw new Error("Checkpoint verification failed.");
      const next = edit({ schema: 1, config: result.checkpoint.config, until_ns: result.inspection.next_ns ?? cp.time_ns });
      return () => {
        openCheckpoint(next, { result, offset: 0, until: cp.time_ns });
        inform("Checkpoint verified. Set the horizon and resume, or open Events to load its trace.");
      };
    });
  }

  const suffix = session?.result.checkpoint.sha256.slice(0, 12);
  return <details className="ch-files">
    <summary>Plans, checkpoints and exports</summary>
    <div className="ch-row">
      <button className="subtle-button" disabled={!!pending} onClick={savePlan}>Save plan</button>
      {session && <>
        <button className="subtle-button" onClick={() => download("checkpoint-" + suffix, session.result.checkpoint)}>Save checkpoint</button>
        <button className="subtle-button" onClick={() => download("result-" + suffix, session.result)}>Export result</button>
      </>}
      <label>Open plan or checkpoint<input type="file" accept=".json,application/json" disabled={!!pending}
        onChange={e => {
          const file = e.target.files?.[0];
          e.target.value = "";
          if (file) void open(file);
        }} /></label>
    </div>
    <ComparisonFiles control={control}/>
    <p>Export a checkpoint for a portable backup or a comparison for both runs. Results include private simulated accounts and the current trace window. Result and study reports are read-only.</p>
  </details>;
}
