import { act, cleanup, fireEvent, render, screen, within } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxExecutionHistory } from "./SandboxExecutionHistory";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
const instance = "a".repeat(32);
const props = { worldId: "world", instanceId: instance, instrumentId: "18446744073709551615", symbol: "ORE", currency: "BSC", reverse: true };
const trade = (id: number) => ({ trade_id: String(id), price_minor: "50", quantity: "1", virtual_time_ns: "1", aggressor_side: "BUY" });
const base = { environment: "SANDBOX", world_id: "world", instance_id: instance, instrument_id: props.instrumentId, revision: "9", virtual_time_ns: "100", storage_uncertain: false };

it("pages committed executions and revisits previous pages", async () => {
  const fetcher = vi.fn(async (input: RequestInfo | URL) => Response.json(String(input).includes("before=51")
    ? { ...base, revision: "10", executions: [trade(50)], next_before: null }
    : { ...base, executions: Array.from({ length: 50 }, (_, i) => trade(100 - i)), next_before: "51" }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxExecutionHistory {...props} />);
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByText(/Page 1 · World revision 9/)).toBeInTheDocument();
  expect(within(screen.getByRole("region", { name: "Historical Sandbox executions" })).getAllByRole("row")).toHaveLength(51);
  expect(String(fetcher.mock.calls[0][0])).toContain(`/markets/${props.instrumentId}/executions?order=desc&limit=50`);
  fireEvent.click(screen.getByRole("button", { name: "Older history page" }));
  expect(await screen.findByText(/Page 2 · World revision 10/)).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Older history page" })).toBeDisabled();
  expect(within(screen.getByRole("region", { name: "Historical Sandbox executions" })).getAllByText("50")).toHaveLength(2);
  fireEvent.click(screen.getByRole("button", { name: "Newer history page" }));
  expect(await screen.findByText(/Page 1 · World revision 9/)).toBeInTheDocument();
});

it.each([
  { ...base, instrument_id: "1", executions: [], next_before: null },
  { ...base, executions: [trade(1), trade(2)], next_before: null },
  { ...base, executions: [trade(1)], next_before: "1" },
  { ...base, executions: [trade(1)], next_before: null, instance_id: "b".repeat(32) },
])("rejects malformed or foreign pages", async result => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(result)));
  render(<SandboxExecutionHistory {...props} />);
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("cannot be displayed safely");
  expect(screen.queryByRole("region", { name: "Historical Sandbox executions" })).not.toBeInTheDocument();
});

it("shows uncertainty and allows retry after an unavailable response", async () => {
  const fetcher = vi.fn().mockRejectedValueOnce(new Error("History unavailable"))
    .mockResolvedValueOnce(Response.json({ ...base, storage_uncertain: true, executions: [], next_before: null }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxExecutionHistory {...props} />);
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("History unavailable");
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByText(/checkpoint durability unconfirmed/)).toBeInTheDocument();
  expect(screen.getByText("No committed executions on this page.")).toBeInTheDocument();
});

it("uses ascending history with older servers", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL) => Response.json({ ...base, executions: [trade(1)], next_after: null }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxExecutionHistory {...props} reverse={false} />);
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByText(/Page 1 · World revision 9/)).toBeInTheDocument();
  expect(String(fetcher.mock.calls[0][0])).toContain("?after=0&limit=50");
  expect(screen.getByText(/oldest first/)).toBeInTheDocument();
});

it("ignores an outstanding response after changing markets", async () => {
  let resolve!: (value: Response) => void;
  vi.stubGlobal("fetch", vi.fn(() => new Promise<Response>(done => { resolve = done; })));
  const view = render(<SandboxExecutionHistory key="old" {...props} />);
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  view.rerender(<SandboxExecutionHistory key="new" {...props} instrumentId="2" symbol="COPPER" />);
  await act(async () => { resolve(Response.json({ ...base, executions: [trade(1)], next_before: null })); });
  expect(screen.getByRole("heading", { name: "Execution history · COPPER" })).toBeInTheDocument();
  expect(screen.queryByRole("region", { name: "Historical Sandbox executions" })).not.toBeInTheDocument();
});
