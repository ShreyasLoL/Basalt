import { useState } from "react";
import { draftKey, findRows, namedPrefix, type Row } from "./archive";
import { download, downloadUnreadable } from "./files";
import { useLibrary } from "./useLibrary";
import type { Controller } from "./useSession";

export function Library({ control }: { control: Controller }) {
  const lib = useLibrary(control);
  const [name, title] = useState("");
  const [query, filter] = useState("");
  const [named, toggle] = useState(false);
  const [confirm, ask] = useState<Row>();
  const matches = findRows(lib.rows, query).filter(r => !named || r.key.startsWith(namedPrefix));
  const size = Math.ceil(lib.rows.reduce((n,r) => n + r.bytes, 0) / 1024);
  return <>
    <details className="ch-files">
      <summary>Project library · {lib.rows.length} local · {size} KiB estimated · Autosave {lib.auto ? "on" : "off"}</summary>
      <div className="ch-stack">
        <p>Stored in this browser on this origin. Recover the last valid draft or one of 12 recent runs. Named saves stay until removed or browser data is cleared. Export important work.</p>
        <fieldset className="ch-row" disabled={!!control.pending}>
          <label>Save as<input value={name} maxLength={80} placeholder="Project or bookmark name" onChange={e => title(e.target.value)} /></label>
          <button className="subtle-button" disabled={!name.trim()} onClick={() => lib.save(name.trim(), true)}>Keep draft</button>
          <button className="subtle-button" disabled={!name.trim() || !control.session} onClick={() => lib.save(name.trim(), false)}>Bookmark run</button>
          <label className="ch-check"><input type="checkbox" checked={lib.auto} onChange={lib.toggle} />Autosave</label>
        </fieldset>
        <div className="ch-row">
          <label>Search projects<input type="search" placeholder="Name, scenario or digest" value={query} onChange={e => filter(e.target.value)} /></label>
          <label className="ch-check"><input type="checkbox" checked={named} onChange={() => toggle(!named)} />Named only</label>
        </div>
        {!matches.length ? <p>No saved experiments match.</p> :
        <div className="table-scroll" tabIndex={0}><table aria-label="Saved experiments">
          <thead><tr><th>Project</th><th>Saved</th><th>State</th><th>Actions</th></tr></thead>
          <tbody>{matches.map(row => {
            const { key, entry } = row;
            const cp = entry?.checkpoint;
            return <tr key={key}><td>{entry?.name ?? (key === draftKey ? "Unreadable draft" : "Unreadable save")}</td>
              <td>{entry && new Date(entry.saved).toLocaleString()}</td>
              <td>{cp ? "#" + cp.events + " · " + cp.sha256.slice(0,10) : entry ? "Draft" : "—"}
                {entry?.parent && <small> from {entry.parent.slice(0,10)}</small>}</td>
              <td><fieldset disabled={!!control.pending} className="ch-row">
                {entry ? <>
                  <button className="text-button" onClick={() => lib.open(entry)}>Restore</button>
                  {cp && control.session && <button className="text-button" onClick={() => lib.open(entry, true)}>Use as baseline</button>}
                  <button className="text-button" onClick={() => download(cp ? "checkpoint" : "plan", cp ?? entry.plan)}>Download</button>
                </> : <button className="text-button" onClick={() => downloadUnreadable(row.raw)}>Download raw text</button>}
                {confirm === row ? <>
                  <button className="text-button" onClick={() => { lib.remove(row); ask(undefined); }}>Confirm removal</button>
                  <button className="text-button" onClick={() => ask(undefined)}>Keep</button>
                </> : <button className="text-button" onClick={() => ask(row)}>Remove</button>}
              </fieldset></td></tr>;
          })}</tbody></table></div>}
      </div>
    </details>
    {lib.auto && lib.draftStatus === "incomplete" && <p>Draft incomplete. Autosave retains the previous valid plan.</p>}
    {lib.auto && lib.draftStatus === "failed" && <p role="alert">
      Draft autosave failed. {lib.rows.some(row => row.key === draftKey && !row.entry)
        ? "Download the unreadable draft as raw text in the project library before removing it."
        : "Check browser storage or export the current plan to keep a copy."}{" "}
      <button className="text-button" disabled={!!control.pending} onClick={lib.saveDraft}>Retry draft save</button>
    </p>}
    {lib.error && <p role="alert">{lib.error}</p>}
  </>;
}
