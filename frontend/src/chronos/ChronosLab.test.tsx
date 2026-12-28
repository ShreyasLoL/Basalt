import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { draftKey } from "./archive";
import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import ChronosLab from "./ChronosLab";
import { buildPlan, preset } from "./plan";
import { mean } from "./Timing";
import * as files from "./files";

const plan = buildPlan(preset("race"));
const checkpoint = checkpointFixture({ config: plan.config });
const sample = {
  schema: 1, status: "horizon", checkpoint, trace: [],
  summary: { trades: 1, pending: 1, sent: 3, admitted: 3, accepted: 3, cancelled: 0, rejected: 0,
    overloaded: 0, reports: 4, acks: 3, decisions: 0, skipped: 0, deliveries: 9, quotes: 3, peak_pending: 11, periods: 0 },
  observed: { waiting: { count: 3, sum_ns: "20" }, sent_to_completion: { count: 3, sum_ns: "110" }, rejection_reasons: {} },
  inspection: { actors: [{ id: 1 }], markets: [], fills: [{ id: 1, buyer: 13, seller: 1, market: 9001, price: 50, quantity: 1, time_ns: "130" }],
    orders: [], working: 1, next_ns: "30000000001" },
};
function response(body: unknown, status = 200) {
  return new Response(JSON.stringify(body), { status, headers: { "Content-Type": "application/json" } });
}
function click(name: string) { fireEvent.click(screen.getByRole("button", { name })); }
function fill(label: string, value: string) { fireEvent.change(screen.getByLabelText(label), { target: { value } }); }
afterEach(() => { cleanup(); localStorage.clear(); vi.unstubAllGlobals(); vi.restoreAllMocks(); });

it("finds a named bookmark after remount and verifies it on explicit restore", async () => {
  const send = vi.fn().mockResolvedValueOnce(response(sample)).mockResolvedValueOnce(response(sample));
  vi.stubGlobal("fetch",send);
  const first = render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  fireEvent.click(screen.getByText(/Project library/));
  fill("Save as","Race cut");
  click("Bookmark run");
  expect(screen.getByText("Race cut")).toBeVisible();
  first.unmount();
  render(<ChronosLab />);
  fireEvent.click(screen.getByText(/Project library/));
  fill("Search projects","Race cut");
  expect(send).toHaveBeenCalledTimes(1);
  click("Restore");
  await screen.findByText("Restored verified run.");
  expect(JSON.parse(send.mock.calls[1][1].body)).toMatchObject({max_events:28,until_ns:"1000"});
});

it("downloads unreadable local data as plain text without replacing the stored copy", async () => {
  const raw = '{"name":"broken","name":"other"}\n';
  localStorage.setItem(draftKey, raw);
  const createObjectURL = vi.fn(() => "blob:recovery");
  vi.stubGlobal("URL", class extends URL {
    static createObjectURL = createObjectURL;
    static revokeObjectURL = vi.fn();
  });
  let filename = "";
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(function (this: HTMLAnchorElement) {
    filename = this.download;
  });
  render(<ChronosLab />);
  fireEvent.click(screen.getByText(/Project library/));
  expect(screen.getByText("Unreadable draft")).toBeVisible();
  click("Download raw text");
  const blob = vi.mocked(URL.createObjectURL).mock.calls[0][0] as Blob;
  expect(blob.type).toContain("text/plain");
  const contents = await new Promise<string>((resolve, reject) => {
    const reader = new FileReader();
    reader.onload = () => resolve(String(reader.result));
    reader.onerror = () => reject(reader.error);
    reader.readAsText(blob);
  });
  expect(contents).toBe(raw);
  expect(filename).toBe("chronos-unreadable-save.txt");
  expect(localStorage.getItem(draftKey)).toBe(raw);
});

it("keeps a failed autosave visible through named saves and retries after explicit removal", () => {
  localStorage.setItem(draftKey, "damaged");
  render(<ChronosLab />);
  fireEvent.click(screen.getByText(/Project library/));
  fill("Traders", "48");
  fill("Save as", "Secondary copy");
  click("Keep draft");
  expect(screen.getByText("Secondary copy")).toBeVisible();
  expect(screen.getByRole("alert")).toHaveTextContent("Draft autosave failed");
  expect(localStorage.getItem(draftKey)).toBe("damaged");
  fill("Search projects", "unreadable");
  click("Remove");
  click("Confirm removal");
  expect(localStorage.getItem(draftKey)).toBeNull();
  click("Retry draft save");
  expect(JSON.parse(localStorage.getItem(draftKey)!).plan.config.population).toBe(48);
  expect(screen.queryByRole("alert")).toBeNull();
});

it("does not automatically store drafts or runs after opt-out", async () => {
  vi.stubGlobal("fetch",vi.fn(replyForRequest(sample)));
  render(<ChronosLab />);
  fireEvent.click(screen.getByText(/Project library/));
  fireEvent.click(screen.getByLabelText("Autosave"));
  fill("Traders","48");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(screen.getByText(/Project library · 0 local/)).toBeVisible();
});

it("requires fresh removal confirmation when a draft is replaced", () => {
  render(<ChronosLab />);
  fireEvent.click(screen.getByText(/Project library/));
  fill("Traders", "48");
  click("Remove");
  expect(screen.getByText("Confirm removal")).toBeVisible();
  fill("Traders", "36");
  expect(screen.queryByText("Confirm removal")).toBeNull();
  expect(screen.getByText("Latest draft")).toBeVisible();
});

it("uses the incoming receipt revision instead of a scheduled event ID to revisit a fill", async () => {
  const tape = { ...sample, inspection:{ ...sample.inspection, fills:[{ ...sample.inspection.fills[0],revision:16 }] } };
  const send = vi.fn().mockResolvedValueOnce(response(tape)).mockResolvedValueOnce(response({
    ...tape, checkpoint:{ ...checkpoint, events:16, time_ns:"130" }, status:"event_limit",
    inspection: { ...tape.inspection, next_ns:"140" },
    trace:[{ event:37,time_ns:"130",phase:"settle",trades:1,round:0,entity:13 }],
  }));
  vi.stubGlobal("fetch",send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Go to #16");
  await screen.findByText("Showing the settlement at revision 16.");
  expect(JSON.parse(send.mock.calls[1][1].body).max_events).toBe(16);
  expect(screen.getByText("Revision 16")).toBeVisible();
  expect(screen.getByText(/Event #37/)).toBeVisible();
});

it("rewinds a completed timeline and pauses on the next native fill", async () => {
  const send = vi.fn().mockResolvedValueOnce(response(sample))
    .mockResolvedValueOnce(response({ ...sample, status: "event_limit", checkpoint: { ...checkpoint, events: 0, time_ns: "1" },
      inspection: { ...sample.inspection, next_ns: "1" } }))
    .mockResolvedValueOnce(response({ ...sample, paused: true, status: "event_limit", checkpoint: { ...checkpoint, events: 14, time_ns: "130" },
      inspection: { ...sample.inspection, next_ns: "140" } }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Rewind");
  await screen.findByText("Replayed to revision 0.");
  expect(JSON.parse(send.mock.calls[1][1].body)).toMatchObject({ max_events: 0, config: plan.config });
  fireEvent.change(screen.getByRole("combobox", { name: "Pause on" }), { target: { value: "trade" } });
  click("Play");
  expect(await screen.findByText("Breakpoint at revision 14.")).toBeVisible();
  expect(JSON.parse(send.mock.calls[2][1].body)).toMatchObject({ resume: { events: 0 }, pause_on: "trade" });
  expect(screen.getByText("Timeline · 14 / 28")).toBeVisible();
});

it("exports completed seed pairs including both native checkpoint identities", async () => {
  const save = vi.spyOn(files, "download").mockImplementation(() => {});
  const treatment = { ...sample, checkpoint: { ...checkpoint, sha256: "b".repeat(64) } };
  const send = vi.fn().mockResolvedValueOnce(response(sample)).mockResolvedValueOnce(response(treatment))
    .mockImplementationOnce(replyForRequest(sample)).mockImplementationOnce(replyForRequest(treatment));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Pin baseline");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Compare");
  fill("Pairs", "1");
  fill("First seed", "7");
  fireEvent.change(screen.getByRole("combobox", { name: "Streams" }), { target: { value: "all" } });
  click("Run pairs");
  await screen.findByText(/Last completed study/);
  click("Export paired study");
  expect(save).toHaveBeenCalledWith("study", expect.objectContaining({
    mode: "all", rows: [{ seed: 7, baseline: expect.objectContaining({ digest: checkpoint.sha256 }),
      current: expect.objectContaining({ digest: treatment.checkpoint.sha256 }) }],
  }));
  send.mockImplementationOnce(replyForRequest(sample)).mockImplementationOnce(replyForRequest(treatment));
  click("Verify seed 7");
  await screen.findByText("Verified both outcomes for seed 7.");
  click("Save verified comparison");
  expect(save).toHaveBeenCalledWith("seed-7",expect.objectContaining({ format:"basalt-comparison-1" }));
  click("Open seed 7");
  expect(screen.getByText("Loaded the comparison for seed 7.")).toBeVisible();
});

it("traces a trade leg even when the user requested no initial trace", async () => {
  const buy = "18446744073709551614";
  const lookup = { by:"order", id:buy, after:0, count:1,
    hits:[{ revision:16, event:17, time_ns:"130", phase:"settle", trades:1, entity:13 }] };
  const inspection = { ...sample.inspection, fills:[{ ...sample.inspection.fills[0], buy, sell:"101" }] };
  const send = vi.fn().mockResolvedValueOnce(response({ ...sample, inspection }))
    .mockResolvedValueOnce(response({ ...sample, inspection:{ ...inspection, lookup } }));
  vi.stubGlobal("fetch",send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Trace order #" + buy);
  await screen.findByText("Open #16");
  expect(screen.getByLabelText("Lookup ID")).toHaveValue(buy);
  expect(JSON.parse(send.mock.calls[1][1].body).lookup.id).toBe(buy);
});

it("follows a parent outside the trace page without moving the playback head", async () => {
  const child = { event:17, parent:15, phase:"settle", time_ns:"130", entity:13, round:0 };
  const parent = { event:15, parent:13, phase:"service", time_ns:"110", entity:13, round:0 };
  const lookup = { by:"event", id:"15", after:0, count:1, hits:[{ ...parent,revision:14 }] };
  const send = vi.fn().mockResolvedValueOnce(response({ ...sample,trace:[child] }))
    .mockResolvedValueOnce(response({ ...sample,inspection:{ ...sample.inspection,lookup } }))
    .mockResolvedValueOnce(response({ ...sample,trace:[parent] }));
  vi.stubGlobal("fetch",send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Events");
  click("Find parent #15");
  await screen.findByText("Open #14");
  click("Open #14");
  await screen.findByText("Revision 14");
  expect(JSON.parse(send.mock.calls[2][1].body)).toMatchObject({ max_events:28, trace_skip:13 });
  expect(screen.getByText("Timeline · 28 / 28")).toBeVisible();
});

it("keeps the visible event when a trace page fails replay verification", async () => {
  const trace = [{ event: 1, phase: "send", time_ns: "1", entity: 1, round: 0 }];
  const send = vi.fn().mockResolvedValueOnce(response({ ...sample, trace }))
    .mockResolvedValueOnce(response({ ...sample, checkpoint: { ...checkpoint, sha256: "b".repeat(64) } }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  fill("Trace rows", "1");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Events");
  fill("Entity", "1");
  click("Next");
  expect(await screen.findByRole("alert")).toHaveTextContent("Trace replay diverged");
  expect(screen.getByText("1–1 of 28")).toBeVisible();
  expect(screen.getByLabelText("Entity")).toHaveValue("1");
  expect(screen.getByLabelText("Start at revision")).toHaveValue(1);
  expect(JSON.parse(send.mock.calls[1][1].body)).toMatchObject({ trace_skip: 1, trace_limit: 1, max_events: 28 });
});

it("flags inconsistent checkpoints even when the server repeats a digest", async () => {
  const changed = { ...sample, checkpoint: { ...checkpoint, tail_ns: "200" } };
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(response(sample)).mockResolvedValueOnce(response(changed)));
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Pin baseline");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(await screen.findByText(/previous local run was preserved/)).toBeVisible();
  click("Compare");
  expect(screen.getByText(/Conflicting checkpoint data/)).toBeVisible();
  expect(screen.queryByText(/Identical checkpoints/)).toBeNull();
});

it("posts a real plan, pins a reference and compares the second race", async () => {
  const send = vi.fn().mockResolvedValueOnce(response(sample)).mockImplementationOnce(replyForRequest({
    ...sample, checkpoint: { ...checkpoint, sha256: "b".repeat(64) },
    inspection: { ...sample.inspection, fills: [{ ...sample.inspection.fills[0], buyer: 25 }] },
  }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Run from start");
  expect(await screen.findByText("Committed 28 events.")).toBeVisible();
  const [path, init] = send.mock.calls[0];
  expect(path).toBe("/api/v1/research/chronos/run");
  expect(init.headers.get("Content-Type")).toBe("application/json");
  expect(JSON.parse(init.body)).toEqual(plan);
  click("Pin baseline");
  click("Latency");
  click("Add participant override");
  expect(screen.getByText(/Unapplied experiment edits/)).toBeVisible();
  fill("Override actor","25");
  fireEvent.change(screen.getAllByLabelText("Order transit")[1], { target: { value: "9" } });
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(JSON.parse(send.mock.calls[1][1].body).config.profiles).toEqual([{ actor: 25, paths: { order: "9" } }]);
  click("Compare");
  expect(screen.queryByText(/Unapplied experiment edits/)).toBeNull();
  expect(screen.getByText(/Actor 13 → Actor 25/)).toBeVisible();
});

it("steps from genesis, resumes a sealed prefix and retains the last good result on failure", async () => {
  const cut = { ...checkpoint, events: 1, time_ns: "1" };
  const send = vi.fn().mockResolvedValueOnce(response({ ...sample, status: "event_limit", checkpoint: cut,
    inspection: { ...sample.inspection, next_ns: "11" } }))
    .mockResolvedValueOnce(response({ message: "Another run is active" }, 409));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Step once");
  await screen.findByText("Event budget reached");
  expect(JSON.parse(send.mock.calls[0][1].body).max_events).toBe(1);
  fill("Traders", "72");
  click("Resume");
  expect(await screen.findByRole("alert")).toHaveTextContent("Another run is active");
  const next = JSON.parse(send.mock.calls[1][1].body);
  expect(next.resume).toEqual(cut);
  expect(next.config).toBeUndefined();
  expect(screen.getByText("Event budget reached")).toBeVisible();
  fill("Event budget", "45");
  click("Restore checkpoint settings");
  expect(screen.getByLabelText("Traders")).toHaveValue(36);
  expect(screen.getByLabelText("Event budget")).toHaveValue(45);
  expect(screen.queryByText(/Unapplied experiment edits/)).toBeNull();
  expect(send).toHaveBeenCalledTimes(2);
});

it("steps past a completed horizon using the actual next event time", async () => {
  const send = vi.fn().mockResolvedValueOnce(response(sample))
    .mockResolvedValueOnce(response({ ...sample, checkpoint: { ...checkpoint, time_ns: "30000000001", events: 29 },
      inspection: { ...sample.inspection, next_ns: "60000000001" } }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Step once");
  await screen.findByText("Committed 29 events.");
  expect(JSON.parse(send.mock.calls[1][1].body)).toMatchObject({ max_events: 1, until_ns: "30000000001", resume: checkpoint });
  expect(screen.getByLabelText("Horizon (ns)")).toHaveValue("30000000001");
});

it("stops an in-flight request and suppresses its late response", async () => {
  let finish!: (r: Response) => void;
  const send = vi.fn(() => new Promise<Response>(resolve => { finish = resolve; }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Run from start");
  click("Stop");
  finish(response(sample));
  await waitFor(() => expect(screen.getByText(/Stopped/)).toBeVisible());
  expect(screen.queryByText("Run results")).toBeNull();
});

it.each(["9007199254740991.1", "1.00000000000000001", "1e-400"])(
  "never sends a fractional seed rounded to a valid integer from %s", async value => {
    const send = vi.fn();
    vi.stubGlobal("fetch", send);
    render(<ChronosLab />);
    fill("Tie seed", value);
    click("Run from start");
    expect(await screen.findByRole("alert")).toHaveTextContent(/whole number/);
    expect(send).not.toHaveBeenCalled();
  });

it("preserves the largest supported seed exactly on dispatch", async () => {
  const send = vi.fn(replyForRequest(sample));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  fill("Tie seed", "9007199254740991");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(JSON.parse(String(send.mock.calls[0][1].body)).config.tie_seed).toBe(Number.MAX_SAFE_INTEGER);
});

it("checks order ownership fields and cancellation payloads before sending", async () => {
  const send = vi.fn().mockImplementationOnce(replyForRequest(sample));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  click("Orders");
  fireEvent.click(screen.getAllByRole("button", { name: "Schedule cancel" })[0]);
  fill("Target order ID", "0");
  click("Run from start");
  expect(await screen.findByRole("alert")).toHaveTextContent("order ID");
  expect(send).not.toHaveBeenCalled();
  fill("Target order ID", "101");
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(JSON.parse(send.mock.calls[0][1].body).config.commands[3]).toEqual({ actor: 1, action: "cancel", send_ns: "1", order: 101 });
});

it("checks desktop limits before sending a local plan for native verification", async () => {
  const send = vi.fn();
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  fireEvent.click(screen.getByText("Plans, checkpoints and exports"));
  const invalid = { ...plan, trace_limit: 1025, config: { ...plan.config, population: 72 } };
  fireEvent.change(screen.getByLabelText("Open plan or checkpoint"),
    { target: { files: [{ size: 512, text: async () => JSON.stringify(invalid) }] } });
  expect(await screen.findByRole("alert")).toHaveTextContent("Trace rows");
  expect(screen.getByLabelText("Traders")).toHaveValue(36);
  expect(send).not.toHaveBeenCalled();
});

it("validates a checkpoint with the server before replacing the editable world", async () => {
  const cp = { ...checkpoint, schema: 1, config: { ...checkpoint.config, population: 72 } };
  const send = vi.fn().mockResolvedValueOnce(response({ message: "Invalid checksum" }, 422))
    .mockResolvedValueOnce(response({ ...sample, checkpoint: { ...cp, config: { ...cp.config, population: 48 } } }))
    .mockResolvedValueOnce(response({ ...sample, checkpoint: cp }));
  vi.stubGlobal("fetch", send);
  render(<ChronosLab />);
  fireEvent.click(screen.getByText("Plans, checkpoints and exports"));
  const open = () => fireEvent.change(screen.getByLabelText("Open plan or checkpoint"),
    { target: { files: [{ size: 1500, text: async () => JSON.stringify(cp) }] } });
  open();
  expect(await screen.findByRole("alert")).toHaveTextContent("Invalid checksum");
  expect(screen.getByLabelText("Traders")).toHaveValue(36);
  open();
  expect(await screen.findByRole("alert")).toHaveTextContent("Checkpoint verification failed");
  expect(screen.getByLabelText("Traders")).toHaveValue(36);
  open();
  await screen.findByText(/Checkpoint verified/);
  expect(JSON.parse(send.mock.calls[2][1].body)).toEqual({ schema: 1, resume: cp, max_events: 0, until_ns: "188" });
  expect(screen.getByLabelText("Traders")).toHaveValue(72);
  expect(screen.getByRole("button", { name: "Resume" })).toBeEnabled();
});

it("computes means beyond the integer precision of JS numbers", () => {
  expect(mean({ count: 3, sum_ns: "20" })).toBe("6.7");
  expect(mean({ count: 2, sum_ns: "18014398509481985" })).toBe("9007199254740992.5");
  expect(mean({ count: 3, sum_ns: null })).toBe("—");
  expect(mean({ count: 3, sum_ns: "-15" })).toBe("-5.0");
  expect(mean({ count: 3, sum_ns: "not-a-number" })).toBe("—");
  expect(mean(undefined)).toBe("—");
});
