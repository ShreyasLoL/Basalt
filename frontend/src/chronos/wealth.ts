import type { Actor, Result } from "./model";

export const styles = ["Noise","Value","Market maker","Momentum","Mean reversion","Liquidity taker","Institutional","Retail"];
export function mark(actor: Actor, markets: Result["inspection"]["markets"]) {
  let value = BigInt(actor.cash), opening = BigInt(actor.opening), passive = opening;
  for (const [instrument, initial, now] of actor.positions) {
    const market = markets.find(m => m.id === instrument);
    if (!market) throw new Error("Unknown portfolio instrument");
    const price = BigInt(market.last ?? market.reference);
    value += BigInt(now) * price;
    passive += BigInt(initial) * price;
    opening += BigInt(initial) * BigInt(market.reference);
  }
  return { actor, value, opening, pnl: value-opening, excess: value-passive };
}

export function ranking(data: Result["inspection"], sort: "value" | "pnl" | "excess") {
  return data.actors.map(a => mark(a,data.markets)).sort((a,b) =>
    a[sort] === b[sort] ? a.actor.id-b.actor.id : a[sort] > b[sort] ? -1 : 1);
}
