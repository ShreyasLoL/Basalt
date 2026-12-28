import { checkpointFixture, replyForRequest } from "./test/checkpoint";
import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import ChronosLab from "./ChronosLab";
import { buildPlan, preset } from "./plan";
import { pack } from "./bundle";
import type { Session } from "./useSession";

const result = {
  schema:1, status:"horizon", summary:{ trades:1, rejected:0, sent:3, decisions:0, skipped:0 },
  checkpoint: checkpointFixture({ config: buildPlan(preset("race")).config }),
  observed:{ waiting:{} }, trace:[],
  inspection: { next_ns: null, actors:[{ id:1, market:9001, positions:[], opening:100, cash:100, assets:1 }], markets:[], fills:[], orders:[] },
};
function click(name:string) { fireEvent.click(screen.getByRole("button",{ name })); }
afterEach(() => { cleanup(); localStorage.clear(); vi.unstubAllGlobals(); });

it("discards a sweep when the horizon changes without an intervening event",async () => {
  vi.stubGlobal("fetch",vi.fn(replyForRequest(result)));
  render(<ChronosLab />);
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  click("Sweep");
  fireEvent.change(screen.getByLabelText("Vary"),{ target:{ value:"order" } });
  click("Run sweep");
  await screen.findByText("Export sweep");
  fireEvent.change(screen.getByLabelText("Horizon (ns)"),{ target:{ value:"5000" } });
  click("Run from start");
  await screen.findByText("Committed 28 events.");
  expect(screen.queryByText("Export sweep")).toBeNull();
});

it("discards the previous seed study when both arms reopen at a different horizon",async () => {
  vi.stubGlobal("fetch",vi.fn(replyForRequest(result)));
  render(<ChronosLab />);
  fireEvent.click(screen.getByText("Plans, checkpoints and exports"));
  async function open(until:string) {
    const session = { result, offset:0, until } as unknown as Session;
    const text = JSON.stringify(pack(session,session));
    fireEvent.change(screen.getByLabelText("Open comparison"),
      { target:{ files:[{ size:text.length, text:async () => text }] } });
    await screen.findByText("Verified both runs. Open Compare to inspect outcomes.");
  }
  await open("1000");
  click("Compare");
  click("Run pairs");
  await screen.findByText("Export paired study");
  await open("5000");
  await waitFor(() => expect(screen.getByText("Both runs reached 5000 ns.")).toBeVisible());
  expect(screen.queryByText("Export paired study")).toBeNull();
});
