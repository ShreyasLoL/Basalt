import { sameCheckpoint } from "./checkpoint";
import { execute } from "./runApi";
import type { Trace } from "./model";
import type { Session } from "./useSession";

export type Difference = { revision:number; left?: Trace; right?: Trace; common:number };
export async function locateDifference(left: Session, right: Session, signal: AbortSignal,
  progress: (lower: number, upper: number) => void): Promise<Difference> {
  async function prefix(session: Session, revision:number, trace = false) {
    signal.throwIfAborted();
    const cp = session.result.checkpoint;
    if (!trace && revision === cp.events && cp.history_sha256) return session.result;
    const response = await execute({ schema:1, config:cp.config, until_ns:session.until, max_events:revision,
      trace_skip:revision-1, trace_limit:trace ? 1 : 0 },signal);
    if (response.checkpoint.events !== revision || !response.checkpoint.history_sha256 ||
        (revision === cp.events && !sameCheckpoint(cp, response.checkpoint)) ||
        (trace && response.trace.length !== 1)) throw new Error("Could not reproduce a comparison prefix.");
    return response;
  }
  // Cumulative history digests stay different after the first different event.
  // Queue and configuration can already differ before any event is committed.
  let common = 0;
  const a = left.result.checkpoint.events, b = right.result.checkpoint.events;
  let hi = Math.min(a,b)+1;
  while (hi-common > 1) {
    progress(common,hi-1);
    const mid = Math.floor((common+hi)/2);
    const x = await prefix(left,mid);
    const y = await prefix(right,mid);
    if (x.checkpoint.history_sha256 === y.checkpoint.history_sha256) common=mid;
    else hi=mid;
  }
  const revision = common+1;
  const event = async (s:Session) => (await prefix(s,revision,true)).trace[0];
  return { common, revision, left:revision <= a ? await event(left) : undefined,
    right:revision <= b ? await event(right) : undefined };
}
