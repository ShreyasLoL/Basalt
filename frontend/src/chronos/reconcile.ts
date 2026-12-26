import type { Result } from "./model";

export function reconcile(data:Result["inspection"]) {
  const { ledger, actors, working, markets } = data;
  if (!ledger) return;
  const errors:string[] = [];
  const cash = [ledger.investors, ledger.household, ledger.firms];
  const valid = (n:number) => Number.isSafeInteger(n) && n >= 0;
  function check(test:boolean, message:string) {
    if (!test) errors.push(message);
  }
  const issued = ledger.issued;
  const held = cash.reduce((n,c) => n+c.held,0);
  const reserved = cash.reduce((n,c) => n+c.reserved,0);
  const opening = cash.reduce((n,c) => n+c.opening,0);
  check(valid(issued) && opening === issued && held === issued, "Currency supply");
  check(cash.every(c => [c.opening,c.held,c.reserved].every(valid) && c.reserved <= c.held), "Cash reservations");
  check(valid(working) && working === ledger.reservations, "Order and reservation counts");
  const funds = ledger.treasuries;
  const companies = new Set(markets.map(m => m.company));
  check(funds.length === companies.size && new Set(funds.map(f => f.company)).size === companies.size &&
    funds.every(f => companies.has(f.company) && valid(f.opening) && valid(f.held)) &&
    funds.reduce((n,f) => n+f.opening,0) === ledger.firms.opening &&
    funds.reduce((n,f) => n+f.held,0) === ledger.firms.held, "Company treasuries");
  check(new Set(actors.map(a => a.id)).size === actors.length &&
    actors.every(a => [a.opening,a.cash,a.reserved_cash].every(valid) && a.reserved_cash <= a.cash) &&
    actors.reduce((n,a) => n+a.opening,0) === ledger.investors.opening &&
    actors.reduce((n,a) => n+a.cash,0) === ledger.investors.held &&
    actors.reduce((n,a) => n+a.reserved_cash,0) === ledger.investors.reserved, "Participant cash");
  const totals = new Map(markets.map(m => [m.id,{ opening:0, held:0, reserved:0 }]));
  check(ledger.assets.length === markets.length && new Set(ledger.assets.map(a => a.market)).size === markets.length,
    "Instrument roster");
  for (const actor of actors) {
    const seen = new Set<number>();
    for (const [id,start,now] of actor.positions) {
      const entry = totals.get(id);
      if (!entry || seen.has(id) || !valid(start) || !valid(now)) {
        check(false,"Actor " + actor.id + " positions");
        break;
      }
      seen.add(id);
      entry.opening += start;
      entry.held += now;
      if (actor.market === id) {
        entry.reserved += actor.reserved_assets;
        check(valid(actor.reserved_assets) && actor.reserved_assets <= now && actor.assets === now,
          "Actor " + actor.id + " inventory");
      }
    }
    check(seen.size === markets.length && seen.has(actor.market), "Actor " + actor.id + " markets");
  }
  const assets = ledger.assets.map(a => {
    const counted = totals.get(a.market);
    const ok = !!counted && valid(a.issued) && counted.opening === a.issued && counted.held === a.held &&
      a.issued === a.held && counted.reserved === a.reserved && a.reserved <= a.held;
    check(ok,"Market " + a.market + " shares");
    return { ...a, counted:counted?.held, ok };
  });
  return { errors, issued, opening, held, reserved, assets };
}
