import { execute, type Lookup } from "./model";
import type { Session } from "./useSession";

export function validId(id:string) {
  return /^[1-9]\d{0,19}$/.test(id) && BigInt(id) <= 18446744073709551615n;
}

export async function lookupEvents(session:Session, query:Lookup, signal:AbortSignal) {
  const cp = session.result.checkpoint;
  if (!validId(query.id) || !Number.isInteger(query.after) || query.after < 0 || query.after > cp.events)
    throw new Error("Choose a positive ID and a recorded start position.");
  const result = await execute({ schema:1, config:cp.config, until_ns:session.until,
    max_events:cp.events, trace_limit:0, lookup:query },signal);
  const page = result.inspection.lookup;
  if (result.checkpoint.sha256 !== cp.sha256 || !page || page.by !== query.by || page.id !== query.id ||
      page.after !== query.after || !Number.isInteger(page.count) || page.count < 0 || page.count > cp.events-query.after ||
      !Array.isArray(page.hits) || page.hits.length !== Math.min(page.count,128))
    throw new Error("Unable to verify event search. Check the local server version.");
  let previous = page.after;
  for (const row of page.hits) {
    if (!Number.isInteger(row.revision) || row.revision <= previous || row.revision > cp.events ||
        !Number.isSafeInteger(row.event) || row.event <= 0 ||
        (query.by !== "order" && String(row[query.by]) !== query.id))
      throw new Error("Inconsistent event search result.");
    previous = row.revision;
  }
  return page;
}
