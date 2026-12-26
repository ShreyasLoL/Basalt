import type { Controller } from "./useSession";
import { download } from "./files";
import { pack, unpack } from "./bundle";

export function ComparisonFiles({ control }: { control:Controller }) {
  const { baseline, session } = control;
  function open(file:File) {
    void control.work("Verifying comparison…",async signal => {
      if (file.size > 144000) throw new Error("Comparison exceeds 144,000 bytes.");
      const pair = await unpack(await file.text(),signal);
      return () => {
        control.pin(pair.baseline);
        control.openCheckpoint(pair.draft,pair.current);
        control.inform("Verified both runs. Open Compare to inspect outcomes.");
      };
    });
  }
  return <div className="ch-row">
    {baseline && session && <button className="subtle-button" onClick={() => download("comparison",pack(baseline,session))}>Save comparison</button>}
    <label>Open comparison<input type="file" accept=".json,application/json" disabled={!!control.pending}
      onChange={e => {
        const file = e.target.files?.[0];
        e.target.value="";
        if (file) open(file);
      }}/></label>
  </div>;
}
