import { parseEntry, type Entry } from "./archive";
import { recover } from "./recover";
import { checkedJson } from "./files";
import type { Session } from "./useSession";

function arm(session: Session, name: string): Entry {
  return { version:1, name, saved:Date.now(), until:session.until, checkpoint:session.result.checkpoint };
}
export function pack(baseline: Session, current: Session) {
  return { format:"basalt-comparison-1", baseline:arm(baseline,"Baseline"), current:arm(current,"Current") };
}

export async function unpack(text: string, signal: AbortSignal) {
  if (text.length > 144000) throw new Error("Comparison exceeds 144,000 bytes.");
  const data = checkedJson(text,144000);
  if (data?.format !== "basalt-comparison-1") throw new Error("Choose an exported comparison.");
  const entries = [data.baseline,data.current].map(value => {
    if (!value || typeof value !== "object" || Array.isArray(value))
      throw new Error("The comparison requires both baseline and current checkpoints.");
    return parseEntry(JSON.stringify(value));
  });
  if (!entries.every(entry => entry.checkpoint && !entry.parent)) throw new Error("Expected two standalone checkpoints.");
  const baseline = await recover(entries[0],signal);
  signal.throwIfAborted();
  const current = await recover(entries[1],signal);
  if (!baseline.session || !current.session) throw new Error("Missing comparison run.");
  return { baseline:baseline.session, current:current.session, draft:current.draft };
}
