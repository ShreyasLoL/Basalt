import { ProductionEditor } from "./ProductionEditor";
import { WindowEditor, halt } from "./WindowEditor";
import type { Intervention } from "./model";
import type { EditorProps } from "./WorldEditor";

export function Shocks({ draft, change }: EditorProps) {
  const w = draft.world;
  const rows = w.windows ?? [];
  const replace = (windows: Intervention[]) => change({world:{...w,windows:windows.length ? windows : undefined}});
  return <div className="ch-stack">
    <ProductionEditor value={w.production} set={production => change({world:{...w,production}})} />
    <h3>Market shocks · {rows.length} / 16</h3>
    <p>Trading restrictions allow cancels. Withdrawal and liquidation act at autonomous decisions after existing orders clear. Delays add together when windows overlap.</p>
    {rows.map((v,i) => <div key={i} className="ch-stack">
      <WindowEditor value={v} set={next => replace(rows.map((r,j) => i === j ? next : r))} />
      <button className="text-button" onClick={() => replace(rows.filter((_,j) => i !== j))}>Remove window {i+1}</button>
    </div>)}
    <button className="subtle-button" disabled={rows.length >= 16} onClick={() => replace([...rows,halt])}>Add event window</button>
  </div>;
}
