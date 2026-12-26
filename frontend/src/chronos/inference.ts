// Binomial lower tail under independent fair signs. Campaigns use at most 24 pairs.
function tail(n: number, k: number) {
  let sum = 0, ways = 1;
  for (let i = 0; i <= k; i++) {
    sum += ways;
    ways *= (n-i)/(i+1);
  }
  return sum / 2**n;
}

export function describePairs(deltas: number[]) {
  const n = deltas.length;
  if (!n || n > 24 || !deltas.every(Number.isFinite)) throw new Error("Expected 1–24 finite paired differences.");
  const sorted = [...deltas].sort((a,b) => a-b);
  const positive = sorted.filter(d => d>0).length;
  const negative = sorted.filter(d => d<0).length;
  const mean = sorted.reduce((a,b) => a+b)/n;
  const median = (sorted[Math.floor((n-1)/2)] + sorted[Math.floor(n/2)])/2;
  const sd = n > 1 ? Math.sqrt(sorted.reduce((sum,d) => sum+(d-mean)**2,0)/(n-1)) : null;
  // Sign test conditions on nonzero pairs. The order-statistic interval uses all pairs.
  const p = positive + negative ? Math.min(1, 2*tail(positive+negative, Math.min(positive,negative))) : null;
  let rank = -1;
  while (rank+1 < n/2 && 2*tail(n,rank+1) <= .05) ++rank;
  const interval = rank < 0 ? null : [sorted[rank],sorted[n-1-rank]];
  return { n, mean, median, sd, positive, negative, tied:n-positive-negative, p, interval,
    standardized: sd ? mean/sd : null, min:sorted[0], max:sorted[n-1] };
}

export function correlation(x: number[], y: number[]) {
  if (x.length !== y.length || x.length < 2) return null;
  const a = x.reduce((s,n) => s+n,0)/x.length, b = y.reduce((s,n) => s+n,0)/y.length;
  let xx = 0, yy = 0, xy = 0;
  x.forEach((xi,i) => { xx += (xi-a)**2; yy += (y[i]-b)**2; xy += (xi-a)*(y[i]-b); });
  return xx && yy ? xy/Math.sqrt(xx*yy) : null;
}

// Keep all preselected metrics in the family. An all-ties metric consumes one
// test slot, like p = 1, but remains undefined in the report.
export function adjustHolm(values: (number | null)[]) {
  const sorted = values.map((p,i) => ({ p, i })).sort((a,b) => (a.p ?? 1) - (b.p ?? 1));
  let bound = 0;
  const adjusted = [...values];
  sorted.forEach(({ p,i }, rank) => {
    if (p === null) return;
    bound = Math.max(bound, Math.min(1, p * (values.length - rank)));
    adjusted[i] = bound;
  });
  return adjusted;
}
