import { useEffect, useRef, useState } from "react";
import { draftKey, namedPrefix, recentPrefix, type Entry, type Row } from "./archive";
import { CheckpointConflict, listEntries, removeEntry, saveEntry } from "./shelf";
import { buildPlan } from "./plan";
import { recover } from "./recover";
import type { Controller, Session } from "./useSession";

const preference = "basalt.nexus.autosave";
function runEntry(session: Session, name: string): Entry {
  return { version: 1, saved: Date.now(), name, until: session.until,
    checkpoint: session.result.checkpoint, parent: session.parent };
}

export function useLibrary(control: Controller) {
  const { draft, session } = control;
  const [rows, show] = useState<Row[]>([]);
  const cache = useRef<Row[]>([]);
  const [error, fail] = useState("");
  const [auto, enable] = useState(() => {
    try { return localStorage.getItem(preference) !== "off"; } catch { return false; }
  });
  const [draftStatus, mark] = useState<"idle" | "incomplete" | "failed">("idle");
  const initial = useRef(draft);
  function update(mutate?: (store: Storage) => void, operation: "library" | "draft" = "library") {
    try {
      mutate?.(localStorage);
      cache.current = listEntries(localStorage, cache.current);
      show(cache.current);
      fail("");
      return true;
    } catch (error) {
      if (operation === "library") fail(error instanceof CheckpointConflict ? error.message :
        "Browser storage is unavailable, full or changed. Export a file to keep this experiment.");
      return false;
    }
  }
  useEffect(() => {
    const refresh = () => {
      update();
      try { enable(localStorage.getItem(preference) !== "off"); } catch { enable(false); }
    };
    refresh();
    window.addEventListener("storage", refresh);
    return () => window.removeEventListener("storage", refresh);
  }, []);
  function saveDraft() {
    if (!auto || draft === initial.current) return;
    let plan;
    try { plan = buildPlan(draft); } catch { mark("incomplete"); return; }
    const entry: Entry = { version: 1, saved: Date.now(), name: "Latest draft", until: draft.until, plan };
    // A successful run or bookmark says nothing about the last draft write.
    mark(update(store => saveEntry(store, draftKey, entry), "draft") ? "idle" : "failed");
  }
  useEffect(saveDraft, [draft, auto]);
  const cp = session?.result.checkpoint;
  const pinned = control.baseline;
  useEffect(() => {
    if (!auto || !pinned) return;
    update(store => saveEntry(store, recentPrefix + pinned.result.checkpoint.sha256,
      runEntry(pinned, pinned.parent ? "Original future" : "Pinned baseline"), cache.current));
  }, [auto, pinned]);
  useEffect(() => {
    if (!auto || !session || !cp) return;
    update(store => saveEntry(store, recentPrefix + cp.sha256, runEntry(session, "Run · " + cp.events + " events"), cache.current));
  }, [auto, cp]);
  function save(name: string, asPlan: boolean) {
    try {
      const entry: Entry = asPlan
        ? { version: 1, plan: buildPlan(draft), saved: Date.now(), name, until: draft.until }
        : runEntry(session!, name);
      update(store => saveEntry(store, namedPrefix + crypto.randomUUID(), entry));
    } catch (e) { control.warn(String(e)); }
  }
  function open(entry: Entry, pin = false) {
    void control.work("Verifying saved experiment…", async signal => {
      const restored = await recover(entry, signal);
      return () => {
        if (restored.session) {
          if (pin) control.pin(restored.session);
          else control.openCheckpoint(restored.draft, restored.session);
        } else control.change(restored.draft);
        control.inform(pin ? "Verified and pinned baseline." : restored.session ? "Restored verified run." : "Draft restored. Run from start to apply it.");
      };
    });
  }
  function toggle() {
    enable(!auto);
    update(store => store.setItem(preference, auto ? "off" : "on"));
  }
  return { rows, error, auto, draftStatus, saveDraft, toggle, save, open, remove: (row: Row) => update(store => removeEntry(store, row)) };
}
