import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxOrderLookup } from "./SandboxOrderLookup";
afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
it("looks up and matches full-width order IDs exactly", async () => {
  const id = "18446744073709551615";
  const participant = "18446744073709551614";
  const instrument = "18446744073709551613";
  const fetcher = vi.fn(async (_url: RequestInfo | URL) => Response.json({ world_id: "sandbox-default", participant_id: participant, order_id: id, instrument_id: instrument, accepted_revision: 2, observed_revision: 2, side: "BUY", type: "LIMIT", price: 50, quantity: 2, origin: "MANUAL", current_status: "PARTIALLY_FILLED", cumulative_filled: 1, cancelled_quantity: 0, cancellation_reason: null, durable: true }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={2} workingOrders={[{ order_id: id, participant_id: participant, remaining_quantity: 1 }]} markets={[{ instrument_id: instrument, trades_truncated: false, trades: [{ trade_id: 1, buy_order_id: id, sell_order_id: "18446744073709551614", price: 50, quantity: 1 }] }]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: participant } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: id } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Working-book observation/)).toHaveTextContent("working, 1 units remaining");
  expect(screen.getByText(/Retained executions at revision/)).toHaveTextContent("Retained filled quantity 1");
  expect(fetcher.mock.calls[0][0]).toBe(`/api/v1/sandbox/worlds/sandbox-default/orders/${id}?participant_id=${participant}`);
});
it("shows protected market cancellation and protection price", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 1, accepted_revision: 2, observed_revision: 2, side: "BUY", type: "MARKET", price: 50, quantity: 4, origin: "MANUAL", current_status: "CANCELLED", cumulative_filled: 2, cancelled_quantity: 2, cancellation_reason: "UNFILLED_IMMEDIATE", durable: true })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={2} workingOrders={[]} markets={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Unfilled quantity cancelled immediately/)).toBeInTheDocument();
  expect(screen.getByText(/BUY protected market/)).toHaveTextContent("with protection 50 BSC minor units");
});

it.each([
  { current_status: "NEW", cumulative_filled: 1, cancelled_quantity: 0 },
  { current_status: "PARTIALLY_FILLED", cumulative_filled: 0, cancelled_quantity: 0 },
  { current_status: "PARTIALLY_FILLED", cumulative_filled: 2, cancelled_quantity: 0 },
  { current_status: "FILLED", cumulative_filled: 1, cancelled_quantity: 0 },
  { current_status: "CANCELLED", cumulative_filled: 2, cancelled_quantity: 0 },
])("rejects a contradictory $current_status receipt", async lifecycle => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 1, accepted_revision: 2, observed_revision: 3, side: "BUY", type: "LIMIT", price: 50, quantity: 2, origin: "MANUAL", cancellation_reason: null, durable: true, ...lifecycle })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={3} workingOrders={[]} markets={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Order receipt cannot be displayed safely");
});
it("retrieves accepted order lifecycle and compares the working book", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, _init?: RequestInit) => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 2, accepted_revision: 17, side: "BUY", type: "LIMIT", price: 50, quantity: 4, origin: "MANUAL", current_status: "PARTIALLY_FILLED", cancellation_reason: null, cancelled_quantity: 0, cumulative_filled: 2, cumulative_buyer_fee_minor: "17", observed_revision: 18, durable: true }));
  vi.stubGlobal("fetch", fetcher);
  const { rerender } = render(<SandboxOrderLookup worldId="sandbox-default" instanceId={"a".repeat(32)} currency="BSC" revision={19} workingOrders={[{ order_id: 42, participant_id: 1, remaining_quantity: 2 }]} markets={[{ instrument_id: 2, trades_truncated: true, trades: [{ trade_id: 4, buy_order_id: 42, sell_order_id: 9, price: 45, quantity: 2, buyer_fee_minor: "2" }] }]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Order 42.*Accepted at world revision 17/)).toBeInTheDocument();
  expect(screen.getByText(/Lifecycle at revision 18/)).toHaveTextContent("PARTIALLY FILLED · Cumulative filled 2 of 4");
  expect(screen.getByText(/Cumulative buyer fees assessed/)).toHaveTextContent("17 BSC minor units");
  expect(screen.getByText(/Working-book observation at revision 19/)).toHaveTextContent("working, 2 units remaining");
  expect(screen.getByText(/Retained executions at revision 19/)).toHaveTextContent("Retained filled quantity 2. Older executions are omitted");
  expect(screen.getByRole("region", { name: "Retained order executions" })).toHaveTextContent("4452");
  expect(screen.getByText(/Buyer fees in retained executions/)).toHaveTextContent("2 BSC minor units. Older execution fees may be omitted.");
  rerender(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={20} workingOrders={[]} markets={[]} />);
  expect(screen.getByText(/Working-book observation at revision 20/)).toHaveTextContent("not present; see the lifecycle observation above");
  expect(fetcher.mock.calls[0][0]).toBe("/api/v1/sandbox/worlds/sandbox-default/orders/42?participant_id=1");
  expect(new Headers(fetcher.mock.calls[0][1]?.headers).get("X-Basalt-Instance")).toBe("a".repeat(32));
});
it("does not label an uncertain receipt as confirmed checkpoint-backed", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 1, accepted_revision: 2, observed_revision: 2, side: "BUY", type: "LIMIT", price: 50, quantity: 1, origin: "MANUAL", current_status: "FILLED", cumulative_filled: 1, cancelled_quantity: 0, cancellation_reason: null, durable: true, storage_uncertain: true })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={2} workingOrders={[]} markets={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Checkpoint durability unconfirmed/)).toBeInTheDocument();
});
it("shows a missing receipt without inventing a result", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "Accepted order was not found" }, { status: 404 })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={19} workingOrders={[]} markets={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Accepted order was not found");
  expect(screen.queryByRole("status")).not.toBeInTheDocument();
});
it("explains self-trade cancellation on a recovered order receipt", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ world_id: "sandbox-default", participant_id: 1, order_id: 42, instrument_id: 2, accepted_revision: 17, observed_revision: 18, side: "BUY", type: "LIMIT", price: 50, quantity: 4, origin: "MANUAL", current_status: "CANCELLED", cumulative_filled: 2, cancelled_quantity: 2, cancellation_reason: "SELF_TRADE_PREVENTION", durable: true })));
  render(<SandboxOrderLookup worldId="sandbox-default" currency="BSC" revision={18} workingOrders={[]} markets={[]} />);
  fireEvent.change(screen.getByLabelText("Receipt participant ID"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "42" } });
  fireEvent.click(screen.getByRole("button", { name: "Find order receipt" }));
  expect(await screen.findByText(/Remainder cancelled by self-trade prevention/)).toHaveTextContent("Cumulative filled 2 of 4 units. Cancelled quantity 2.");
});
