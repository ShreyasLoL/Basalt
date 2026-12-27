import { draftKey, namedPrefix, parseEntry, prefix, recentPrefix, type Entry, type Row } from "./archive";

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
    try { row.entry = parseEntry(raw); } catch { /* Leave damaged data available for removal. */ }
    rows.push(row);
  }
  return rows.sort((a,b) => (b.entry?.saved ?? 0) - (a.entry?.saved ?? 0));
}

export function saveEntry(store: Storage, key: string, entry: Entry, previous: Row[] = []) {
  const raw = JSON.stringify(entry);
  parseEntry(raw);
  if (key === draftKey || key.startsWith(namedPrefix)) {
    store.setItem(key, raw);
    return;
  }
  if (!entry.checkpoint || key !== recentPrefix + entry.checkpoint.sha256) throw new Error("Invalid run key.");
  const prior = store.getItem(key);
  if (prior === raw) return;
  // A revisit can update the recency, display name or parent without changing
  // the checkpoint. Leave unreadable records for explicit removal.
  if (prior !== null) parseEntry(prior);
  store.setItem(key, raw);
  // Evict only successful automatic captures. Never trade a named save for free space.
  const older = listEntries(store, previous).filter(r => r.entry && r.key !== key && r.key.startsWith(recentPrefix));
  for (const row of older.slice(11)) store.removeItem(row.key);
}

export function removeEntry(store: Storage, row: Row) {
  if (!row.key.startsWith(prefix)) throw new Error("Unknown storage key.");
  const raw = store.getItem(row.key);
  if (raw !== null && raw !== row.raw) throw new Error("Entry changed in another tab.");
  store.removeItem(row.key);
}
