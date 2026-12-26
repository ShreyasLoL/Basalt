import { styles } from "./wealth";
import { NumberField } from "./Fields";
import type { EditorProps } from "./WorldEditor";
import type { StrategyRule } from "./model";

export function StrategyEditor({ change, draft }: EditorProps) {
  const w = draft.world;
  const rules = w.rules ?? [];
  const apply = (rows: StrategyRule[]) => change({ world:{ ...w, rules:rows.length ? rows : undefined } });
  const count = w.population ?? 96;
  const free = Array.from({length:count > 256 ? 0 : count},(_,i) => i+1).find(id => rules.every(r => r.actor !== id));
  return <div className="ch-stack">
    <h3>Strategy rules</h3>
    <p>Keep each trader’s starting holdings, instrument and wake schedule. Risk is a fraction of available cash, expressed in basis points.</p>
    {w.autonomous === false && <p className="warning">Enable autonomous strategies under World to activate rules.</p>}
    {rules.map((rule,i) => {
      const update = (field: Partial<StrategyRule>) => apply(rules.map((r,j) => i === j ? { ...r, ...field } : r));
      return <details key={i} open>
        <summary>Actor {rule.actor} · {styles[rule.strategy]}</summary>
        <div className="ch-grid">
          <NumberField label="Strategy actor" value={rule.actor} min={1} max={count} onChange={actor => update({actor})}/>
          <label>Policy<select value={rule.strategy} onChange={e => update({strategy:+e.target.value})}>
            {styles.map((s,j) => <option key={s} value={j}>{s}</option>)}</select></label>
          <NumberField label="Risk (bps)" max={10000} value={rule.risk_bps} onChange={risk_bps => update({risk_bps})}/>
          <NumberField label="Max spread" max={1000000000000} value={rule.max_spread} onChange={max_spread => update({max_spread})}/>
          <NumberField label="Report periods" min={1} max={5} value={rule.horizon} onChange={horizon => update({horizon})}/>
          <NumberField label="Sensitivity" max={10} value={rule.sensitivity} onChange={sensitivity => update({sensitivity})}/>
          <label className="ch-check"><input type="checkbox" checked={rule.reports} onChange={e => update({reports:e.target.checked})}/>Use reports</label>
          <button className="text-button" onClick={() => apply(rules.filter((_,j) => i !== j))}>Remove policy</button>
        </div>
      </details>;
    })}
    <button className="subtle-button" disabled={!free} onClick={() => free && apply([...rules,{
      actor:free, strategy:1, risk_bps:3000, reports:true, sensitivity:1, horizon:2, max_spread:0,
    }])}>Add strategy rule</button>
    <p>Max spread zero disables the filter. A positive value requires both quotes and limits their difference at observation time. Cancels remain available.</p>
  </div>;
}
