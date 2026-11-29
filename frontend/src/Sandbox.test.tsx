import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { Sandbox } from "./Sandbox";
import { SandboxChart } from "./SandboxChart";
vi.mock("lightweight-charts", () => ({ ColorType: { Solid: "solid" }, CandlestickSeries: {},
  createChart: () => ({ addSeries: () => ({ setData: vi.fn() }), timeScale: () => ({ fitContent: vi.fn() }), remove: vi.fn() }) }));
const snapshot = { environment: "SANDBOX", world_id: "sandbox-default", revision: 2, virtual_time_ns: 1, currency: "BSC", asset_symbol: "BASALT", durable: false, trades_truncated: false, bars_truncated: false, bars: [], accounts: [{ participant_id: 1, cash: 800, reserved_cash: 0, assets: 4, reserved_assets: 0 }], bids: [], asks: [], working_orders: [], trades: [{ trade_id: 1, price: 50, quantity: 4, buyer_account_id: "1", seller_account_id: "2" }] };
afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
it("shows Sandbox state and submits an order", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { status: "NEW" } : snapshot));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox />);
  expect(await screen.findByText(/sandbox-default/)).toBeInTheDocument();
  expect(screen.getByText("800")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST")).toBe(true));
  const call = fetcher.mock.calls.find(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST");
  expect(JSON.parse(String(call?.[1]?.body))).toMatchObject({ participant_id: 1, id: 42, price: 50, quantity: 2, type: "LIMIT" });
});
it("does not show values when Sandbox is unavailable", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "World unavailable" }, { status: 503 })));
  render(<Sandbox />);
  expect(await screen.findByRole("alert")).toHaveTextContent("World unavailable");
  expect(screen.queryByText("Participant ownership")).not.toBeInTheDocument();
});
it("labels virtual candle data and exposes the source values", () => {
  render(<SandboxChart currency="BSC" truncated bars={[{ start_ns: 60_000_000_000, open: 50, high: 60, low: 40, close: 55, volume: 3 }]} />);
  expect(screen.getByRole("img", { name: /latest close 55 BSC minor units/ })).toBeInTheDocument();
  expect(screen.getByText("Older candles are not shown.")).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sandbox candle values", hidden: true })).toHaveTextContent("60");
});
