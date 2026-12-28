import { draftKey, namedPrefix, parseEntry, prefix, recentPrefix, type Entry, type Row } from "./archive";
import { sameCheckpoint } from "./checkpoint";

const recentLimit = 12;

export class CheckpointConflict extends Error {
  constructor() {
    super("A different checkpoint already uses this ID. The previous local run was preserved.");
  }
}

// Damaged or misplaced records remain visible for explicit removal. An
// automatic save must never replace one or count it toward run rotation.
function storedEntry(key: string, raw: string): Entry {
  const entry = parseEntry(raw);
  if (key === draftKey && entry.plan) return entry;
  if (key.startsWith(namedPrefix) && key.length > namedPrefix.length) return entry;
  if (entry.checkpoint && key === recentPrefix + entry.checkpoint.sha256) return entry;
  throw new Error("Saved experiment does not match its storage key.");
}

export function listEntries(store: Storage, previous: Row[] = []): Row[] {
  const cache = new Map(previous.map(row => [row.key, row]));
  const rows: Row[] = [];
  for (let i = 0; i < store.length; i++) {
    const key = store.key(i);
    if (!key?.startsWith(prefix)) continue;
    const raw = store.getItem(key);
    if (raw == null) continue;
    const saved = cache.get(key);
    if (saved?.raw === raw) {
      rows.push(saved);
      continue;
    }
    const row: Row = { key, raw, bytes: (key.length + raw.length) * 2 };
    try { row.entry = storedEntry(key, raw); } catch { /* Keep the original bytes for removal. */ }
    rows.push(row);
  }
  return rows.sort((a,b) => (b.entry?.saved ?? 0) - (a.entry?.saved ?? 0));
}

export function saveEntry(store: Storage, key: string, entry: Entry, previous: Row[] = []) {
  const raw = JSON.stringify(entry);
  storedEntry(key, raw);
  const prior = store.getItem(key);
  if (prior === raw) return;
  if (prior !== null) {
    if (key.startsWith(namedPrefix)) throw new Error("A named save already uses this key.");
    const existing = storedEntry(key, prior);
    // An extended horizon can leave the simulation unchanged. Only refresh
    // metadata for the same state, even when both IDs match the storage key.
    if (existing.checkpoint && entry.checkpoint && !sameCheckpoint(existing.checkpoint, entry.checkpoint))
      throw new CheckpointConflict();
  }
  store.setItem(key, raw);
  if (!key.startsWith(recentPrefix)) return;
  // Evict only successful automatic captures. Never trade a named save for free space.
  const older = listEntries(store, previous).filter(r => r.entry && r.key !== key && r.key.startsWith(recentPrefix));
  for (const row of older.slice(recentLimit - 1)) {
    if (store.getItem(row.key) === row.raw) store.removeItem(row.key);
  }
}

export function removeEntry(store: Storage, row: Row) {
  if (!row.key.startsWith(prefix)) throw new Error("Unknown storage key.");
  const raw = store.getItem(row.key);
  if (raw !== null && raw !== row.raw) throw new Error("Entry changed in another tab.");
  store.removeItem(row.key);
}
