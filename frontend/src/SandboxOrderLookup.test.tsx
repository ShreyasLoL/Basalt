import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxOrderLookup } from "./SandboxOrderLookup";
afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
it("retrieves the original accepted order without claiming its current status", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL) => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 2, accepted_revision: 17, side: "BUY", type: "LIMIT", price: 50, quantity: 4, origin: "MANUAL", durable: true }));
  vi.stubGlobal("fetch", fetcher);
  const { rerender } = render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={19} workingOrders={[{ order_id: 42, participant_id: 1, remaining_quantity: 2 }]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Order 42.*Accepted at world revision 17/)).toBeInTheDocument();
  expect(screen.getByText(/does not report current fill or cancellation status/)).toBeInTheDocument();
  expect(screen.getByText(/Working-book observation at revision 19/)).toHaveTextContent("working, 2 units remaining");
  rerender(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={20} workingOrders={[]} />);
  expect(screen.getByText(/Working-book observation at revision 20/)).toHaveTextContent("not present; terminal status is unavailable");
  expect(fetcher.mock.calls[0][0]).toBe("/api/v1/sandbox/worlds/sandbox-default/orders/42?participant_id=1");
});
it("shows a missing receipt without inventing a result", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "Accepted order was not found" }, { status: 404 })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={19} workingOrders={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Accepted order was not found");
  expect(screen.queryByRole("status")).not.toBeInTheDocument();
});
