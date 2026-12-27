import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { OrderTicket } from "./PaperOrders";

afterEach(() => {
  cleanup();
  vi.unstubAllGlobals();
});

it("accepts only whole decimal quantities without coercing or rounding the input", async () => {
  const request = vi.fn(async (_path: string, _init: RequestInit) => Response.json({ order_id: 7, status: "FILLED" }));
  vi.stubGlobal("fetch", request);
  const notify = vi.fn();
  render(<OrderTicket mode="legacy" instrumentId="SIM:LEGACY" onMessage={notify} />);
  fireEvent.change(screen.getByLabelText("Order type"), { target: { value: "MARKET" } });
  const quantity = screen.getByLabelText("Quantity");
  const submit = screen.getByRole("button", { name: "Submit paper order" });
  for (const value of ["0x10", "1e3", "1.0000000000000001", "-1", "0", "1000000001"]) {
    fireEvent.change(quantity, { target: { value } });
    fireEvent.click(submit);
    expect(quantity).toHaveAccessibleDescription(/whole number/);
    expect(request).not.toHaveBeenCalled();
  }
  fireEvent.change(quantity, { target: { value: "1000000000" } });
  fireEvent.click(submit);
  await waitFor(() => expect(notify).toHaveBeenCalledWith("Order 7: FILLED"));
  expect(JSON.parse(String(request.mock.calls[0][1].body)).quantity).toBe(1_000_000_000);
});
