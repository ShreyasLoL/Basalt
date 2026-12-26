import type { Result } from "./model";
import { mark } from "./wealth";

export function actorChanges(a: Result, b: Result) {
  const prior = new Map(a.inspection.actors.filter(p => p.positions).map(p => [p.id,p]));
  const rows = [];
  for (const p of b.inspection.actors) {
    const old = prior.get(p.id);
    if (!old || !p.positions || old.market !== p.market) continue;
    const first = mark(old,a.inspection.markets), second = mark(p,b.inspection.markets);
    rows.push({ id:p.id, market:p.market, cash:p.cash-old.cash, inventory:p.assets-old.assets,
      difference:second.pnl-first.pnl, before:first.pnl, after:second.pnl });
  }
  return rows.sort((x,y) => x.difference === y.difference ? x.id-y.id : x.difference > y.difference ? -1 : 1);
}

export function companyChanges(a: Result,b: Result) {
  const reports = a.inspection.reports ?? [];
  const rows = [];
  for (const current of b.inspection.reports ?? []) {
    const old = reports.find(r => r.period === current.period && r.company === current.company);
    if (!old) continue;
    rows.push({ company:current.company, period:current.period, output:current.produced-old.produced,
      cash:current.cash-old.cash, profit:current.profit-old.profit, dividends:current.dividends-old.dividends,
      failure:Number(current.failed)-Number(old.failed) });
  }
  return rows;
}
