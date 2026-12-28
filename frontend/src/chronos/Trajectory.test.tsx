import { checkpointFixture } from "./test/checkpoint";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { Trajectory } from "./Trajectory";
import type { Controller, Session } from "./useSession";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });

function sample(wealth:string) {
  const actor = { id:1, cash:120, opening:100, reserved_cash:10, positions:[[1,2,1]], local:{balance:{cash:105}} };
  const path = [
    { revision:0,time:"1",cash:100,reserved:0,known:100,wealth:"200" },
    { revision:4,time:"14",cash:120,reserved:10,known:105,wealth },
  ];
  return { schema:1, status:"horizon", summary:{}, observed:{ waiting:{} }, trace:[],
    checkpoint: checkpointFixture({ sha256: "b".repeat(64), events: 4, time_ns: "14" }),
    inspection: { next_ns: null, path, actors:[actor], orders:[], fills:[], markets:[{id:1,last:50,reference:50}] } };
}
function setup(wealth:string) {
  const session = { until:"15", result:sample("170") } as unknown as Session;
  vi.stubGlobal("fetch",vi.fn().mockResolvedValueOnce(Response.json(sample(wealth))));
  const failure = vi.fn();
  const control = { inform:vi.fn(), work:async (_:string, task:Parameters<Controller["work"]>[1]) => {
    try { (await task(new AbortController().signal))(); } catch (e) { failure(e); }
  }} as unknown as Controller;
  render(<Trajectory session={session} control={control} id={1} />);
  fireEvent.click(screen.getByText("Load actor history"));
  return failure;
}
it("allows jumping to sampled losses and inspecting delayed cash",async () => {
  setup("170");
  await screen.findByText(/Largest sampled wealth decline · 30/);
  fireEvent.click(screen.getByText("Inspect #4"));
  expect(screen.getByLabelText("Portfolio history")).toHaveValue("gap");
  expect(screen.getByText(/-15 minor units/)).toBeVisible();
});
it("rejects a divergent sample series with a matching checkpoint ID",async () => {
  const failure = setup("171");
  await vi.waitFor(() => expect(failure).toHaveBeenCalledWith(expect.objectContaining({ message:expect.stringMatching(/reconcile/) })));
  expect(screen.getByText("Load actor history")).toBeVisible();
});
