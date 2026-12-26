import type { PathPoint } from "./model";

export function checkPath(rows: PathPoint[], events:number) {
  let previous = -1, at = 0n;
  if (!rows.length || rows.length > 162 || rows[0].revision !== 0 || rows.at(-1)?.revision !== events)
    throw new Error("Missing portfolio history endpoint.");
  for (const row of rows) {
    if (!Number.isSafeInteger(row.revision) || row.revision <= previous || !/^\d+$/.test(row.time) ||
        BigInt(row.time) < at || !/^\d+$/.test(row.wealth) ||
        ![row.cash,row.known,row.reserved].every(n => Number.isSafeInteger(n) && n >= 0) || row.reserved > row.cash)
      throw new Error("Invalid portfolio history sample.");
    previous = row.revision;
    at = BigInt(row.time);
  }
}

export function pathRisk(rows: PathPoint[]) {
  let high = 0, peak = 0, trough = 0, worst = 0n, gapAt = 0, gap = 0n;
  const wealth = rows.map(r => BigInt(r.wealth));
  const drawdowns = wealth.map((value,i) => {
    if (value > wealth[high]) high = i;
    const loss = wealth[high] - value;
    if (loss > worst) { worst = loss; peak = high; trough = i; }
    const difference = BigInt(rows[i].known) - BigInt(rows[i].cash);
    const absolute = difference < 0n ? -difference : difference;
    if (absolute > gap) { gap = absolute; gapAt = i; }
    return loss;
  });
  const recovery = worst === 0n ? -1 : wealth.findIndex((v,i) => i > trough && v >= wealth[peak]);
  return { peak, trough, loss:worst.toString(), recovery, gapAt, gap:gap.toString(), drawdowns:drawdowns.map(String) };
}
