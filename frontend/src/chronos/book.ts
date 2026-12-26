import type { Result } from "./model";

type Inspection = Result["inspection"];
export function depth(orders: Inspection["orders"], market: number, side: string) {
  const levels = new Map<number,number>();
  for (const o of orders) if (o.market === market && o.side === side)
    levels.set(o.price, (levels.get(o.price) ?? 0) + o.remaining);
  let total = 0;
  return [...levels].sort(([a],[b]) => side === "Buy" ? b-a : a-b)
    .map(([price,size]) => ({ price, size, total: total += size }));
}

export function transfers(fills: Inspection["fills"], market: number) {
  const pairs = new Map<string, { buyer: number; seller: number; units: number; gross: bigint }>();
  for (const f of fills) {
    if (f.market !== market) continue;
    const key = f.buyer + "/" + f.seller;
    const row = pairs.get(key) ?? { buyer: f.buyer, seller: f.seller, units: 0, gross: 0n };
    row.units += f.quantity;
    row.gross += BigInt(f.quantity)*BigInt(f.price);
    pairs.set(key, row);
  }
  return [...pairs.values()].sort((a,b) => a.gross === b.gross ? 0 : a.gross > b.gross ? -1 : 1);
}
