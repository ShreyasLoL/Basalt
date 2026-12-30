import { act, cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { Sandbox } from "./Sandbox";
import { SandboxControlBar } from "./SandboxControlBar";
import { SandboxChart, aggregateBars } from "./SandboxChart";
import { SANDBOX_CHANGED } from "./sandboxSignals";
const chartMocks = vi.hoisted(() => {
  const setData = vi.fn(), fitContent = vi.fn(), remove = vi.fn();
  const createChart = vi.fn(() => ({ addSeries: () => ({ setData }), timeScale: () => ({ fitContent }), remove }));
  return { createChart, setData, fitContent, remove };
});
vi.mock("lightweight-charts", () => ({ ColorType: { Solid: "solid" }, CandlestickSeries: {}, createChart: chartMocks.createChart }));
const snapshot = { environment: "SANDBOX", world_id: "sandbox-default", revision: 2, virtual_time_ns: 1, currency: "BSC", asset_symbol: "BASALT", issued_cash: 800, issued_assets: 4, durable: false, autonomous_demo: true, participants: [{ participant_id: 1, strategy: "MARKET_MAKER", interval_steps: 20, phase: 3 }], clock_mode: "PAUSED", speed: 1, pacing_error: "", trades_truncated: false, bars_truncated: false, bars: [], accounts: [{ participant_id: 1, cash: 800, available_cash: 700, total_value_minor: "1000", valuation_status: "COMPLETE", reserved_cash: 100, assets: 4, reserved_assets: 0 }], bids: [], asks: [], working_orders: [], trades: [{ trade_id: 1, price: 50, quantity: 4, buyer_account_id: "1", seller_account_id: "2" }] };
afterEach(() => { cleanup(); vi.useRealTimers(); vi.restoreAllMocks(); vi.unstubAllGlobals(); });
it("unmounts operating statements on navigation with live fractional analytics", async () => {
  const operations = {
    schema: 1, step: 0, period_steps: 30, household: "3", household_cash: 0, history: [],
    firms: [{ company: "1", supplier: "0", treasury: "4", cash: 0, payout_bps: 0, unit_price: 2 }],
    markets: [{ symbol: "BASALT", spread: 2, volume: 9, bid_depth: 1, ask_depth: 2, truncated: false,
      fills: 9, signed_move: -0.75, sweep_cost: 0, volatility_bps: 773.994 }],
  };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, operations })));
  const { rerender } = render(<Sandbox view="companies" />);
  expect(await screen.findByText("Operating statements")).toBeInTheDocument();
  rerender(<Sandbox view="events" />);
  expect(await screen.findByText("Economic events and earnings")).toBeInTheDocument();
  expect(screen.queryByText("Operating statements")).not.toBeInTheDocument();
  rerender(<Sandbox view="overview" />);
  expect(await screen.findByText("Market quality")).toBeInTheDocument();
  expect(screen.queryByText("Economic events and earnings")).not.toBeInTheDocument();
});
it("connects the index history control to the active world", async () => {
  const consoleErrors = vi.spyOn(console, "error");
  const instance = "a".repeat(32);
  const index = { index_id: 1, name: "Broad", base_value: "10000", company_ids: [1], priced_companies: 1, value: "10000", status: "AVAILABLE" };
  const fetcher = vi.fn(async (url: RequestInfo | URL) => String(url).endsWith("/indices/1/history")
    ? Response.json({ world_id: "sandbox-default", world_route_id: "sandbox-default", instance_id: instance, index_id: "1", revision: "2", virtual_time_ns: "60000000000", interval_ns: "60000000000", storage_uncertain: false, source_history_truncated: false, earlier_points_omitted: false, points: [{ start_ns: "0", value: "10000", status: "AVAILABLE", priced_companies: 1 }] })
    : Response.json({ ...snapshot, instance_id: instance, world_route_id: "sandbox-default", index_history_supported: true, indices: [index] }));
  vi.stubGlobal("fetch", fetcher); render(<Sandbox view="overview" />);
  fireEvent.click(await screen.findByRole("button", { name: "Load index history" }));
  expect(await screen.findByRole("region", { name: "Index history values" })).toHaveTextContent(new Intl.NumberFormat().format(10000));
  expect(fetcher.mock.calls.some(([url]) => String(url) === "/api/v1/sandbox/worlds/sandbox-default/indices/1/history")).toBe(true);
  expect(consoleErrors.mock.calls.some(([message]) => String(message).includes("two children with the same key"))).toBe(false);
});
it("connects sector history to the active world", async () => {
  const instance = "a".repeat(32);
  const sector = { sector: "Materials", company_count: 1, priced_companies: 1, market_cap_minor: "600", market_cap_status: "AVAILABLE" };
  const fetcher = vi.fn(async (url: RequestInfo | URL) => String(url).includes("/sectors/history?")
    ? Response.json({ world_id: "sandbox-default", world_route_id: "sandbox-default", instance_id: instance, sector: "Materials", currency: "BSC", company_count: 1, revision: "2", virtual_time_ns: "60000000000", interval_ns: "60000000000", storage_uncertain: false, source_history_truncated: false, earlier_points_omitted: false, points: [{ start_ns: "0", market_cap_minor: "600", status: "AVAILABLE", priced_companies: 1 }] })
    : Response.json({ ...snapshot, instance_id: instance, world_route_id: "sandbox-default", sector_history_supported: true, sectors: [sector] }));
  vi.stubGlobal("fetch", fetcher); render(<Sandbox view="overview" />);
  fireEvent.click(await screen.findByRole("button", { name: "Load sector history" }));
  expect(await screen.findByRole("region", { name: "Sector history values" })).toHaveTextContent("600");
  expect(fetcher.mock.calls.some(([url]) => String(url) === "/api/v1/sandbox/worlds/sandbox-default/sectors/history?sector=Materials")).toBe(true);
});
it("shows exact large virtual times and candle intervals", async () => {
  const time = "9007200000000001";
  const candle = { start_ns: "9007140000000000", open: 50, high: 50, low: 50, close: 50, volume: 1, trade_count: 1, finalized: true };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, virtual_time_ns: time, instrument_id: 1, bars: [candle] })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(new RegExp(`Virtual time ${new Intl.NumberFormat().format(BigInt(time))} ns`))).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download Sandbox history CSV" })).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Interval"), { target: { value: "5" } });
  expect(screen.getByRole("img", { name: /Sandbox candle chart/ })).toBeInTheDocument();
});
it("aggregates large candle timestamps with exact integer boundaries", () => {
  const bars = [
    { start_ns: "9007200000000000", open: 50, high: 54, low: 49, close: 52, volume: 2, trade_count: 1 },
    { start_ns: "9007260000000000", open: 52, high: 55, low: 51, close: 53, volume: 3, trade_count: 1 },
  ];
  expect(aggregateBars(bars, 5, "9007500000000000")).toEqual([
    { start_ns: "9007200000000000", open: 50, high: 55, low: 49, close: 53, volume: 5, trade_count: 2, finalized: true },
  ]);
});
it("rejects malformed exact timestamp strings", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, virtual_time_ns: "01" })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});
it("shows and checks large ownership values exactly", async () => {
  const cash = "9007199254740993", assets = "18446744073709551615";
  const account = { participant_id: 1, cash, available_cash: "9007199254740983", reserved_cash: 10, assets, reserved_assets: 2, additional_assets: [{ instrument_id: 2, assets, reserved_assets: 1 }] };
  const market = { instrument_id: 2, asset_symbol: "COPPER", issued_assets: assets, bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, issued_cash: cash, issued_assets: assets, accounts: [account], additional_markets: [market], working_orders: [{ order_id: 17, participant_id: 1, side: "BUY", price: 1, remaining_quantity: 1, reserved_cash: "9007199254740992" }] })));
  render(<Sandbox view="ownership" />);
  const supply = await screen.findByRole("heading", { name: "Supply and ownership" });
  expect(supply.parentElement).toHaveTextContent(new Intl.NumberFormat().format(BigInt(cash)));
  expect(supply.parentElement).toHaveTextContent(new Intl.NumberFormat().format(BigInt(assets)));
  expect(screen.getAllByText("Supply matches")).toHaveLength(2);
  fireEvent.click(screen.getByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByRole("region", { name: "Inspected participant holdings" })).toHaveTextContent(new Intl.NumberFormat().format(BigInt(assets) - 2n));
  expect(screen.getByRole("region", { name: "Inspected participant holdings" })).toHaveTextContent(new Intl.NumberFormat().format(BigInt(assets) - 1n));
  fireEvent.change(screen.getByLabelText("Market"), { target: { value: "2" } });
  expect(screen.getAllByText("Supply matches")).toHaveLength(2);
});
it("rejects invalid exact ownership amounts", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accounts: [{ ...snapshot.accounts[0], cash: "18446744073709551616" }] })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});
it("rejects inconsistent available cash in a snapshot", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accounts: [{ ...snapshot.accounts[0], available_cash: 701 }] })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});
it("submits full-width order IDs and displays existing full-width orders", async () => {
  const id = "18446744073709551615";
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: id, status: "NEW", filled_quantity: 0, remaining_quantity: 1 }
    : { ...snapshot, working_orders: [{ order_id: "18446744073709551614", participant_id: 1, side: "BUY", price: 1, remaining_quantity: 1 }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText("18446744073709551614")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: id } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && JSON.parse(String(init?.body)).id === id)).toBe(true));
  expect(await screen.findByText(new RegExp(`Order ${new Intl.NumberFormat().format(BigInt(id))} · NEW`))).toBeInTheDocument();
});

it("looks up the original order after a lost response and a draft edit", async () => {
  const orderId = "18446744073709551615";
  const instance = "a".repeat(32);
  let reads = 0, writes = 0;
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") { writes++; throw new TypeError("Connection lost"); }
    if (String(url).endsWith(`/orders/${orderId}?participant_id=1`)) return Response.json({
      world_id: snapshot.world_id, participant_id: 1, order_id: orderId, instrument_id: 1,
      accepted_revision: 2, observed_revision: 2, side: "BUY", type: "LIMIT", price: 50, quantity: 1,
      origin: "MANUAL", current_status: "NEW", cumulative_filled: 0, cancelled_quantity: 0,
      cancellation_reason: null, durable: false
    });
    reads++; return Response.json({ ...snapshot, instance_id: instance });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: orderId } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(await screen.findByText(/Order outcome is unknown/)).toHaveTextContent("use order lookup before retrying");
  await waitFor(() => expect(reads).toBeGreaterThan(1));
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "77" } });
  expect(fetcher.mock.calls.some(([url]) => String(url).includes("?participant_id="))).toBe(false);
  fireEvent.click(screen.getByRole("button", { name: `Check receipt for order ${orderId} · participant 1` }));
  expect(await screen.findByText(/Lifecycle at revision 2: NEW/)).toBeInTheDocument();
  expect(screen.getByLabelText("Order ID")).toHaveValue("77");
  expect(screen.getByLabelText("Receipt order ID")).toHaveValue(orderId);
  const receiptRequest = fetcher.mock.calls.find(([url]) => String(url).endsWith(`/orders/${orderId}?participant_id=1`));
  expect(new Headers(receiptRequest?.[1]?.headers).get("X-Basalt-Instance")).toBe(instance);
  expect(writes).toBe(1);
});

it("treats an unreadable successful order response as an unknown outcome", async () => {
  let writes = 0;
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") { writes++; return new Response("unreadable", { status: 200 }); }
    return Response.json(snapshot);
  }));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(await screen.findByText(/Order outcome is unknown/)).toBeInTheDocument();
  expect(writes).toBe(1);
});

it("does not confirm a response for another order", async () => {
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: 43, status: "NEW", filled_quantity: 0, remaining_quantity: 1 } : snapshot)));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(await screen.findByText(/Order response could not be verified/)).toBeInTheDocument();
  expect(screen.queryByText(/Order 43 · NEW/)).not.toBeInTheDocument();
});

it.each([
  { status: "NEW", filled_quantity: 1, remaining_quantity: 1 },
  { status: "PARTIALLY_FILLED", filled_quantity: 1, remaining_quantity: 2 },
  { status: "FILLED", filled_quantity: 1, remaining_quantity: 0 },
  { status: "CANCELLED", filled_quantity: 2, remaining_quantity: 0 },
  { status: "NEW", filled_quantity: 0, remaining_quantity: -1 },
])("does not confirm inconsistent $status order quantities", async response => {
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: 42, ...response } : snapshot)));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(await screen.findByText(/Order response could not be verified/)).toBeInTheDocument();
});

it("does not confirm cancellation from a non-cancelled response", async () => {
  const state = { ...snapshot, working_orders: [{ order_id: 17, participant_id: 1, side: "BUY", price: 50, remaining_quantity: 1 }] };
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: 17, status: "NEW" } : state)));
  render(<Sandbox view="exchange" />);
  fireEvent.click(await screen.findByRole("button", { name: "Cancel" }));
  expect(await screen.findByText(/Order response could not be verified/)).toBeInTheDocument();
});

it("keeps a confirmed order rejection distinct from an unknown outcome", async () => {
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST"
    ? Response.json({ code: "ORDER_REJECTED", message: "Insufficient available ownership" }, { status: 400 }) : Response.json(snapshot)));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(await screen.findByText("Insufficient available ownership")).toBeInTheDocument();
});

it("refreshes an uncertain cancellation without sending another cancellation", async () => {
  let reads = 0, writes = 0;
  const state = { ...snapshot, working_orders: [{ order_id: 17, participant_id: 1, side: "BUY", price: 50, remaining_quantity: 1 }] };
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") { writes++; return Response.json({ code: "SANDBOX_COMMAND_UNAVAILABLE", message: "Unavailable" }, { status: 503 }); }
    reads++; return Response.json(state);
  }));
  render(<Sandbox view="exchange" />);
  fireEvent.click(await screen.findByRole("button", { name: "Cancel" }));
  expect(await screen.findByText(/Cancellation outcome is unknown/)).toHaveTextContent("use order lookup before retrying");
  await waitFor(() => expect(reads).toBeGreaterThan(1));
  expect(writes).toBe(1);
});
it("inspects and submits for full-width participant IDs", async () => {
  const participant = "18446744073709551615";
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: 12, status: "NEW", filled_quantity: 0, remaining_quantity: 1 }
    : { ...snapshot, accounts: [{ ...snapshot.accounts[0], participant_id: participant }], participants: [{ ...snapshot.participants[0], participant_id: participant }], working_orders: [{ order_id: 11, participant_id: participant, side: "BUY", price: 1, remaining_quantity: 1 }] }));
  vi.stubGlobal("fetch", fetcher);
  const view = render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: `Inspect participant ${participant}` }));
  expect(screen.getByRole("heading", { name: `Participant ${participant} · researcher inspection` })).toBeInTheDocument();
  view.rerender(<Sandbox view="exchange" />);
  fireEvent.change(screen.getByLabelText("Participant ID"), { target: { value: participant } });
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "12" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && JSON.parse(String(init?.body)).participant_id === participant)).toBe(true));
});
it("selects and trades a full-width instrument ID", async () => {
  const instrument = "18446744073709551615";
  const market = { instrument_id: instrument, asset_symbol: "COPPER", tick_size: 1, issued_assets: 4, bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST"
    ? { order_id: 12, status: "NEW", filled_quantity: 0, remaining_quantity: 1 }
    : { ...snapshot, instrument_id: 1, accounts: [{ ...snapshot.accounts[0], additional_assets: [{ instrument_id: instrument, assets: 4, reserved_assets: 0 }] }], additional_markets: [market] }));
  vi.stubGlobal("fetch", fetcher);
  const view = render(<Sandbox view="ownership" />);
  fireEvent.change(await screen.findByLabelText("Market"), { target: { value: instrument } });
  expect(screen.getByText("4 / 4 units")).toBeInTheDocument();
  view.rerender(<Sandbox view="exchange" />);
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "12" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && JSON.parse(String(init?.body)).instrument_id === instrument)).toBe(true));
});
it("renders a large exact virtual clock", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: "9007200000000000", revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] })));
  render(<SandboxControlBar />);
  expect(await screen.findByText("Day 105 06:00:00")).toBeInTheDocument();
});
it.each([true, false])("compacts a paused world with its instance precondition (durable=%s)", async durable => {
  const instance = "a".repeat(32);
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { schema_version: 1, compacted: true } : { ...snapshot, durable, checkpoint_compaction_supported: true, instance_id: instance }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="overview" />);
  fireEvent.click(await screen.findByRole("button", { name: "Compact checkpoint" }));
  expect(await screen.findByText("Checkpoint compacted. Economic state and revision are unchanged.")).toBeInTheDocument();
  const call = fetcher.mock.calls.find(([url]) => String(url).endsWith("/checkpoint/compact"));
  expect(call?.[0]).toBe("/api/v1/sandbox/worlds/sandbox-default/checkpoint/compact");
  expect(new Headers(call?.[1]?.headers).get("X-Basalt-Instance")).toBe(instance);
  expect(call?.[1]?.body).toBe("{}");
});
it("prevents checkpoint compaction while running or storage is uncertain", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, durable: true, checkpoint_compaction_supported: true, clock_mode: "RUNNING" })));
  const view = render(<Sandbox view="overview" />);
  expect(await screen.findByRole("button", { name: "Compact checkpoint" })).toBeDisabled();
  view.unmount();
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, durable: true, checkpoint_compaction_supported: true, storage_uncertain: true })));
  render(<Sandbox view="overview" />);
  expect(await screen.findByRole("button", { name: "Compact checkpoint" })).toBeDisabled();
});
it("reports a failed compaction without retrying it", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST"
    ? Response.json({ code: "SANDBOX_COMMAND_UNAVAILABLE", message: "Checkpoint could not be committed" }, { status: 503 })
    : Response.json({ ...snapshot, durable: true, checkpoint_compaction_supported: true }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="overview" />);
  fireEvent.click(await screen.findByRole("button", { name: "Compact checkpoint" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Checkpoint could not be committed");
  expect(fetcher.mock.calls.filter(([url]) => String(url).endsWith("/checkpoint/compact"))).toHaveLength(1);
});
it("does not offer compaction when the server does not advertise it", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, durable: true })));
  render(<Sandbox view="overview" />);
  expect(await screen.findByRole("heading", { name: /sandbox-default/ })).toBeInTheDocument();
  expect(screen.queryByRole("button", { name: "Compact checkpoint" })).not.toBeInTheDocument();
});
it.each([true, false])("offers an instance-scoped checkpoint download (durable=%s)", async durable => {
  const instance = "a".repeat(32);
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, durable, checkpoint_export_supported: true, instance_id: instance })));
  render(<Sandbox view="overview" />);
  expect(await screen.findByRole("link", { name: "Download world checkpoint" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/sandbox-default/checkpoint.bcp?instance_id=${instance}`);
});
it("does not offer checkpoint download while durability is uncertain", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, durable: true, checkpoint_export_supported: true, storage_uncertain: true })));
  render(<Sandbox view="overview" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("durability could not be confirmed");
  expect(screen.queryByRole("link", { name: "Download world checkpoint" })).not.toBeInTheDocument();
});
it("measures transition capacity relative to the current compacted window", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, revision: 1_000_000, command_capacity: 1_100_000, command_window: 100_000 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("heading", { name: /sandbox-default/ })).toBeInTheDocument();
  expect(screen.queryByText(/The command journal is nearing its limit/)).not.toBeInTheDocument();
});
it("labels execution-based market breadth and incomplete observations", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, market_breadth: { method: "LAST_TWO_EXECUTIONS", rising: 2, falling: 1, unchanged: 0, unavailable: 3, stale: 1, unknown_age: 0 } })));
  render(<Sandbox view="overview" />);
  const breadth = await screen.findByRole("region", { name: "Market breadth" });
  expect(breadth).toHaveTextContent(/Rising\s*2\s*Falling\s*1\s*Unchanged\s*0\s*Unavailable\s*3/);
  expect(breadth).toHaveTextContent("Stale prices 1 · Unknown age 0");
  expect(breadth).toHaveTextContent("last two committed execution prices");
});

it("shows the leading index and exact sector capitalization with unavailable constituents", async () => {
  const amount = "18446744073709551615";
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot,
    indices: [{ index_id: 1, name: "Broad index", base_value: "10000", company_ids: [1, 2], priced_companies: 2, value: amount, status: "AVAILABLE" }],
    sectors: [
      { sector: "Materials", company_count: 2, priced_companies: 2, stale_companies: 1, market_cap_minor: amount, market_cap_status: "AVAILABLE" },
      { sector: "Technology", company_count: 2, priced_companies: 1, market_cap_minor: null, market_cap_status: "MISSING_PRICES" },
      { sector: "Energy", company_count: 2, priced_companies: 2, market_cap_minor: null, market_cap_status: "OVERFLOW" },
    ],
  })));
  render(<Sandbox view="overview" />);
  const exact = new Intl.NumberFormat().format(BigInt(amount));
  expect(await screen.findByRole("region", { name: "Broad index" })).toHaveTextContent(exact);
  expect(screen.getByRole("row", { name: /^Materials/ })).toHaveTextContent(exact);
  expect(screen.getByRole("row", { name: /^Technology/ })).toHaveTextContent("Unavailable1 / 2");
  expect(screen.getByRole("row", { name: /^Energy/ })).toHaveTextContent("Overflow2 / 2");
});
it("shows actual resource balances and trades with whole Emerald prices only in zero-decimal worlds", async () => {
  const netherite = { instrument_id: 2, asset_symbol: "NETHERITE", bids: [], asks: [], working_orders: [],
    trades: [], bars: [], trades_truncated: false, bars_truncated: false };
  const world = { ...snapshot, instrument_id: 1, currency: "EMERALD", currency_decimals: 0, asset_symbol: "DIAMOND",
    additional_markets: [netherite], trades: [{ ...snapshot.trades[0], price: 8 }, { ...snapshot.trades[0], trade_id: 2, price: 9 }],
    accounts: [{ ...snapshot.accounts[0], additional_assets: [{ instrument_id: 2, assets: 3, reserved_assets: 1 }] }] };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(world)));
  const view = render(<Sandbox view="overview" />);
  const holdings = await screen.findByRole("region", { name: /Participant 1/ });
  expect(holdings).toHaveTextContent(/Emeralds800Diamonds4Netherite3/);
  expect(screen.getByRole("row", { name: /DIAMOND/ })).toHaveTextContent("+1");
  expect(screen.getByRole("row", { name: /NETHERITE/ })).toHaveTextContent("No trade");
  view.rerender(<Sandbox view="exchange" />);
  fireEvent.click(screen.getByRole("button", { name: "View NETHERITE market" }));
  expect(screen.getByText("Available NETHERITE: 2")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Price in Emeralds"), { target: { value: "65" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  expect(screen.getByText("Maximum limit expenditure: 130 Emeralds")).toBeInTheDocument();
  world.currency_decimals = 2;
  fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" }));
  expect(await screen.findByLabelText("Price in EMERALD minor units")).toBeInTheDocument();
});

it("shows the last execution change in market watch", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, companies: [{ name: "Ore Works", sector: "Materials", instrument_id: 1, outstanding_shares: "4", fundamental_reference: 45, last_trade_price: 50, previous_trade_price: 47, last_trade_change_minor: 3, market_cap_minor: "200", market_cap_status: "AVAILABLE", price_freshness: "FRESH" }] })));
  render(<Sandbox view="exchange" />);
  const watch = await screen.findByRole("region", { name: "Sandbox market watch" });
  expect(watch).toHaveTextContent("Last change");
  expect(watch).toHaveTextContent("+3");
  expect(screen.getByText(/Last change compares/)).toHaveTextContent("two latest executions");
});
it("routes orders and exports to the discovered custom world", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { order_id: 42, status: "NEW" } : { ...snapshot, world_id: "custom-world" }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/custom-world/)).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download initial genesis configuration" })).toHaveAttribute("href", "/api/v1/sandbox/worlds/custom-world/genesis.json");
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url) === "/api/v1/sandbox/worlds/custom-world/orders" && init?.method === "POST")).toBe(true));
});
it("rejects a world ID that could change the request path", async () => {
  const fetcher = vi.fn(async () => Response.json({ ...snapshot, world_id: "../other" }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
  expect(fetcher).toHaveBeenCalledTimes(1);
});
it("rejects an unsafe route alias even when the world ID is safe", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, world_route_id: "../other" })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});
it("retains compatibility with long safe IDs from older servers", async () => {
  const worldId = "a".repeat(129);
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, world_id: worldId })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("heading", { name: new RegExp(worldId) })).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download initial genesis configuration" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/${worldId}/genesis.json`);
});
it("uses the safe route while displaying the original legacy world identity", async () => {
  const route = `w-${"a".repeat(64)}`;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { order_id: 42, status: "NEW" } : { ...snapshot, world_id: "legacy/world with spaces", world_route_id: route }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("heading", { name: /legacy\/world with spaces/ })).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download initial genesis configuration" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/${route}/genesis.json`);
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url) === `/api/v1/sandbox/worlds/${route}/orders` && init?.method === "POST")).toBe(true));
});
it("sends clock commands to the discovered custom world", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {} : { environment: "SANDBOX", world_id: "custom-world", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url) === "/api/v1/sandbox/worlds/custom-world/step" && init?.method === "POST")).toBe(true));
  const call = fetcher.mock.calls.find(([url, init]) => String(url).endsWith("/step") && init?.method === "POST");
  expect(JSON.parse(String(call?.[1]?.body))).toEqual({});
});
it("conditions a step on its displayed revision and refreshes on conflict", async () => {
  const initial = { environment: "SANDBOX", world_id: "custom-world", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 7, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"], conditional_step_supported: true };
  let requests = 0;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") return Response.json({ code: "REVISION_MISMATCH", message: "World revision changed" }, { status: 409 });
    requests++;
    return Response.json({ ...initial, revision: requests > 1 ? 8 : 7 });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Review the refreshed state");
  const call = fetcher.mock.calls.find(([, init]) => init?.method === "POST");
  expect(JSON.parse(String(call?.[1]?.body))).toEqual({ expected_revision: 7 });
  await waitFor(() => expect(requests).toBeGreaterThan(1));
});
it("reports an unknown step outcome after a lost response and refreshes without retrying", async () => {
  const current = { environment: "SANDBOX", world_id: "custom-world", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 7, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"], conditional_step_supported: true };
  let reads = 0, writes = 0;
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") { writes++; throw new TypeError("Connection lost"); }
    reads++;
    return Response.json({ ...current, revision: reads > 1 ? 8 : 7 });
  }));
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("step outcome is unknown");
  await waitFor(() => expect(reads).toBeGreaterThan(1));
  expect(writes).toBe(1);
});
it("reports an unreadable successful step response as unknown", async () => {
  const current = { environment: "SANDBOX", world_id: "custom-world", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 7, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"], conditional_step_supported: true };
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST"
    ? new Response("unreadable", { status: 200 }) : Response.json(current)));
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("step outcome is unknown");
});
it("does not confirm a step from an incomplete success response", async () => {
  const current = { environment: "SANDBOX", world_id: "custom-world", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 7, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"], conditional_step_supported: true };
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {} : current)));
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("step outcome is unknown");
});
it("sends clock commands through the route alias for a legacy world ID", async () => {
  const route = `w-${"b".repeat(64)}`;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {} : { environment: "SANDBOX", world_id: "legacy/world", world_route_id: route, scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxControlBar />);
  fireEvent.click(await screen.findByRole("button", { name: "Advance one second" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url) === `/api/v1/sandbox/worlds/${route}/step` && init?.method === "POST")).toBe(true));
});
it("shows Sandbox state and submits an order", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { order_id: 42, status: "CANCELLED", filled_quantity: 1, remaining_quantity: 0, cancellation_reason: "SELF_TRADE_PREVENTION" } : snapshot));
  vi.stubGlobal("fetch", fetcher);
  const view = render(<Sandbox view="ownership" />);
  expect(await screen.findByText(/sandbox-default/)).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download initial genesis configuration" })).toHaveAttribute("href", "/api/v1/sandbox/worlds/sandbox-default/genesis.json");
  expect(screen.getByText("800")).toBeInTheDocument();
  expect(screen.getByText("700")).toBeInTheDocument();
  expect(screen.getByText("1000")).toBeInTheDocument();
  expect(screen.getByText("market maker (BASALT)")).toBeInTheDocument();
  expect(screen.getByText("Every 20 steps, phase 3")).toBeInTheDocument();
  expect(screen.getByText("800 / 800 minor units")).toBeInTheDocument();
  expect(screen.getByText("4 / 4 units")).toBeInTheDocument();
  view.rerender(<Sandbox view="exchange" />);
  expect(screen.getByText(/Last execution: 50.*Retained execution volume: 4.*Retained notional: 200 BSC minor units/)).toBeInTheDocument();
  expect(screen.getByText(/Spread: unavailable/)).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  expect(screen.getByText("Available cash: 700 BSC minor units")).toBeInTheDocument();
  expect(screen.getByText("Available BASALT: 4")).toBeInTheDocument();
  expect(screen.getByText("Maximum limit expenditure: 100 BSC minor units")).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST")).toBe(true));
  expect(await screen.findByText("Order 42 · CANCELLED · Filled 1 · Remaining 0 · Remaining quantity cancelled by self-trade prevention")).toBeInTheDocument();
  const call = fetcher.mock.calls.find(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST");
  expect(JSON.parse(String(call?.[1]?.body))).toMatchObject({ participant_id: 1, id: 42, price: 50, quantity: 2, type: "LIMIT" });
});
it("submits a protected market order with an explicit maximum price", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { order_id: 42, status: "CANCELLED", filled_quantity: 1, remaining_quantity: 0, cancellation_reason: "UNFILLED_IMMEDIATE" } : snapshot));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order type"), { target: { value: "MARKET" } });
  expect(screen.getByText(/Executes immediately only at the protection price/)).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Maximum buy price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  expect(screen.getByText("Maximum protected expenditure: 100 BSC minor units")).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Submit protected market order" }));
  expect(await screen.findByText(/Unfilled quantity cancelled immediately/)).toBeInTheDocument();
  const call = fetcher.mock.calls.find(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST");
  expect(JSON.parse(String(call?.[1]?.body))).toMatchObject({ type: "MARKET", side: "BUY", price: 50, quantity: 2 });
  fireEvent.change(screen.getByLabelText("Side"), { target: { value: "SELL" } });
  expect(screen.getByLabelText("Minimum sell price in BSC minor units")).toBeInTheDocument();
});
it("copies the selected market's opposing quote into a draft without submitting", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, _init?: RequestInit) => Response.json({ ...snapshot,
    asks: [{ price: 50, quantity: 1 }], additional_markets: [{ instrument_id: 2, asset_symbol: "TIN",
      bids: [{ price: 25, quantity: 4 }], asks: [], trades: [], bars: [], working_orders: [] }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.click(await screen.findByRole("button", { name: "Use BASALT best ask (50)" }));
  expect(screen.getByLabelText("Price in BSC minor units")).toHaveValue("50");
  fireEvent.change(screen.getByLabelText("Market"), { target: { value: "2" } });
  expect(screen.queryByRole("button", { name: /best ask/i })).toBeNull();
  fireEvent.change(screen.getByLabelText("Order type"), { target: { value: "MARKET" } });
  fireEvent.change(screen.getByLabelText("Side"), { target: { value: "SELL" } });
  fireEvent.click(screen.getByRole("button", { name: "Use TIN best bid (25)" }));
  expect(screen.getByLabelText("Minimum sell price in BSC minor units")).toHaveValue("25");
  expect(fetcher.mock.calls.some(([, init]) => init?.method === "POST")).toBe(false);
});
it("sizes a draft using available balances, per-unit fees, tick size and exchange limits", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, _init?: RequestInit) => Response.json({
    ...snapshot, tick_size: 5, max_order_quantity: 15, max_order_price: 1000,
    buyer_fee_bps: 100, fee_recipient_participant_id: "3",
    accounts: [{ ...snapshot.accounts[0], reserved_assets: 1 }]
  }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  const price = await screen.findByLabelText("Price in BSC minor units");
  fireEvent.change(price, { target: { value: "50" } });
  fireEvent.click(screen.getByRole("button", { name: "Use maximum quantity (13)" }));
  expect(screen.getByLabelText("Quantity")).toHaveValue("13");
  expect(screen.getByText("Maximum limit expenditure: 663 BSC minor units")).toBeInTheDocument();
  fireEvent.change(price, { target: { value: "5" } });
  expect(screen.getByRole("button", { name: "Use maximum quantity (15)" })).toBeEnabled();
  fireEvent.change(price, { target: { value: "6" } });
  expect(screen.queryByRole("button", { name: /Use maximum quantity/ })).toBeNull();
  fireEvent.change(price, { target: { value: "1000" } });
  expect(screen.getByRole("button", { name: "Use maximum quantity (0)" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Side"), { target: { value: "SELL" } });
  fireEvent.click(screen.getByRole("button", { name: "Use maximum quantity (3)" }));
  expect(screen.getByLabelText("Quantity")).toHaveValue("3");
  expect(fetcher.mock.calls.some(([, init]) => init?.method === "POST")).toBe(false);
});
it("includes the conservative buyer fee reserve in the ticket", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, buyer_fee_bps: 100, fee_recipient_participant_id: "3", trades: [{ ...snapshot.trades[0], buyer_fee_minor: "1", fee_recipient_participant_id: "3" }] })));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  expect(screen.getByText("Maximum limit expenditure: 102 BSC minor units")).toBeInTheDocument();
  expect(screen.getByText(/Buyers pay 100 basis points per execution/)).toHaveTextContent("participant 3");
  expect(screen.getByRole("region", { name: "Sandbox executions" })).toHaveTextContent("Buyer fee (minor units)");
  expect(screen.getByRole("region", { name: "Sandbox executions" })).toHaveTextContent("50413");
});
it("distinguishes lifetime totals from retained history and reports overflow", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, trades_truncated: true,
    market_totals: { execution_count: "1001", volume: "5004", notional_minor: null, buyer_fees_minor: "19" } })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Since genesis: executions/)).toHaveTextContent("executions 1,001 · Volume 5,004 · Notional exceeds supported range BSC minor units · Buyer fees assessed 19 BSC minor units");
  expect(screen.getByText(/Volume and notional sum the retained executions/)).toHaveTextContent("earlier executions are excluded");
});
it("reports cash and inventory shortfalls from the current snapshot without blocking submission", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { status: "NEW" } : snapshot));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "200" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "5" } });
  expect(screen.getByText(/exceeds available cash by 300 BSC/)).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Side"), { target: { value: "SELL" } });
  expect(screen.getByText(/exceeds available BASALT by 1 unit/)).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST")).toBe(true));
});
it("shows the exchange cancellation receipt", async () => {
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? { order_id: 17, status: "CANCELLED" } : { ...snapshot, working_orders: [{ order_id: 17, participant_id: 1, side: "BUY", price: 50, remaining_quantity: 1 }] })));
  render(<Sandbox view="exchange" />);
  fireEvent.click(await screen.findByRole("button", { name: "Cancel" }));
  expect(await screen.findByText("Order 17 · CANCELLED")).toBeInTheDocument();
});
it("does not show values when Sandbox is unavailable", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "World unavailable" }, { status: 503 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("World unavailable");
  expect(screen.queryByText("Participant ownership")).not.toBeInTheDocument();
});
it("labels virtual candle data and exposes the source values", () => {
  render(<SandboxChart currency="BSC" marketScope="BASALT" truncated bars={[{ start_ns: 60_000_000_000, open: 50, high: 60, low: 40, close: 55, volume: 3, trade_count: 2, finalized: true }]} />);
  expect(screen.getByRole("img", { name: /latest close 55 BSC minor units/ })).toBeInTheDocument();
  expect(screen.getByText("Older candles are not shown.")).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sandbox candle values", hidden: true })).toHaveTextContent("60");
  expect(screen.getByRole("region", { name: "Sandbox candle values", hidden: true })).toHaveTextContent("Finalized");
});
it("sends pacing commands and disables single-step while running", async () => {
  let running = false;
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    if (String(url).endsWith("/play") && init?.method === "POST") { running = true; return Response.json({ clock_mode: "RUNNING" }); }
    if (String(url).endsWith("/pause") && init?.method === "POST") { running = false; return Response.json({ clock_mode: "PAUSED" }); }
    if (String(url).endsWith("/status")) return Response.json({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: running ? "RUNNING" : "PAUSED", speed: 10, pacing_error: "", observed_speed_milli: running ? 7500 : null, controls: ["STEP", "PLAY", "PAUSE"] });
    return Response.json({ ...snapshot, clock_mode: running ? "RUNNING" : "PAUSED", speed: 10 });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<><SandboxControlBar /><Sandbox view="exchange" /></>);
  await screen.findByLabelText("Speed");
  fireEvent.change(screen.getByLabelText("Speed"), { target: { value: "10" } });
  fireEvent.click(screen.getByRole("button", { name: "Play" }));
  await waitFor(() => expect(screen.getByText(/running · target 10×/)).toBeInTheDocument());
  expect(screen.getByRole("button", { name: "Advance one second" })).toBeDisabled();
  expect(screen.getByText("Observed 7.50× since play")).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Pause" }));
  await waitFor(() => expect(screen.getByRole("button", { name: "Advance one second" })).toBeEnabled());
  const play = fetcher.mock.calls.find(([url]) => String(url).endsWith("/play"));
  expect(JSON.parse(String(play?.[1]?.body))).toEqual({ speed: 10 });
});

it("shows uncertain storage and disables world mutations", async () => {
  const fetcher = vi.fn(async (url: RequestInfo | URL, _init?: RequestInit) => String(url).endsWith("/status")
    ? Response.json({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 2, durable: true, storage_uncertain: true, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP", "PLAY", "PAUSE"] })
    : Response.json({ ...snapshot, durable: true, storage_uncertain: true, working_orders: [{ order_id: 17, participant_id: 1, side: "BUY", price: 50, remaining_quantity: 1 }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<><SandboxControlBar /><Sandbox view="exchange" /></>);
  await screen.findByRole("button", { name: "Cancel" });
  expect(screen.getByRole("button", { name: "Play" })).toBeDisabled();
  expect(screen.getByRole("button", { name: "Advance one second" })).toBeDisabled();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled();
  expect(screen.getByRole("button", { name: "Cancel" })).toBeDisabled();
  expect(screen.getAllByRole("alert").some(alert => alert.textContent?.includes("Reopen the Sandbox"))).toBe(true);
  expect(fetcher.mock.calls.every(([, init]) => !init || init.method !== "POST")).toBe(true);
});

it("refreshes a paused world after an uncertain order response", async () => {
  let uncertain = false;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      uncertain = true;
      return Response.json({ code: "SANDBOX_STORAGE_UNCERTAIN", message: "Checkpoint durability is uncertain." }, { status: 503 });
    }
    return Response.json({ ...snapshot, revision: uncertain ? 3 : 2, storage_uncertain: uncertain });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  await screen.findByRole("button", { name: "Submit limit order" });
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled());
  expect(screen.getByText(/Reopen the Sandbox before submitting orders/)).toBeInTheDocument();
});

it("distinguishes passing invariants from confirmed storage durability", async () => {
  vi.stubGlobal("fetch", vi.fn(async (url: RequestInfo | URL) => String(url).endsWith("/integrity")
    ? Response.json({ world_id: "sandbox-default", revision: 2, ledger_ok: true, exchange_ok: true, storage_uncertain: true })
    : Response.json({ ...snapshot, storage_uncertain: true })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Check ledger and exchange integrity" }));
  expect(await screen.findByText(/Integrity at revision 2/)).toHaveTextContent("Checkpoint durability was unconfirmed");
});

it("paginates the participant table", async () => {
  const accounts = Array.from({ length: 21 }, (_, i) => ({ participant_id: i + 1, cash: 800, reserved_cash: 0, assets: 4, reserved_assets: 0 }));
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accounts })));
  render(<Sandbox view="ownership" />);
  await screen.findByText("Page 1 of 2");
  expect(screen.getByRole("button", { name: "Previous participants" })).toBeDisabled();
  fireEvent.click(screen.getByRole("button", { name: "Next participants" }));
  expect(screen.getByText("Page 2 of 2")).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Next participants" })).toBeDisabled();
});

it("displays full-width company, index and event identifiers", async () => {
  const id = "18446744073709551615";
  const registry = { ...snapshot, companies: [{ company_id: id, name: "Copper Labs", sector: "Technology", instrument_id: 1, outstanding_shares: "10", fundamental_reference: 50, last_trade_price: null, market_cap_minor: null, market_cap_status: "NO_TRADE" }], indices: [{ index_id: id, name: "Broad", base_value: "10000", company_ids: [1, id], priced_companies: 0, value: null, status: "MISSING_PRICES" }], events: [{ event_id: id, name: "Demand shift", instrument_id: 1, start_step: id, duration_steps: id, reference_delta_ticks: 5, status: "SCHEDULED" }] };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(registry)));
  const view = render(<Sandbox view="overview" />);
  expect(await screen.findByText(`1, ${id}`)).toBeInTheDocument();
  view.rerender(<Sandbox view="events" />);
  expect(screen.getByText("Demand shift")).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sandbox events" })).toHaveTextContent(`${new Intl.NumberFormat().format(BigInt(id))} steps`);
});

it("switches market data and routes the ticket to the selected instrument", async () => {
  const market = { instrument_id: 9002, asset_symbol: "SLATE", issued_assets: 75, bids: [{ price: 37, quantity: 2 }], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  const multi = { ...snapshot, instrument_id: 9001, events: [{ event_id: 1, name: "Demand shift", instrument_id: 9002, start_step: 20, duration_steps: 10, reference_delta_ticks: 5, status: "SCHEDULED" }], indices: [{ index_id: 1, name: "Broad", base_value: "10000", company_ids: [1, 2], priced_companies: 1, value: null, status: "MISSING_PRICES" }], sectors: [{ sector: "Technology", company_count: 2, priced_companies: 1, market_cap_minor: null, market_cap_status: "MISSING_PRICES" }], companies: [{ name: "Slate Systems", sector: "Technology", instrument_id: 9002, outstanding_shares: "10000", fundamental_reference: 50, last_trade_price: null, price_freshness: "NO_TRADE", market_cap_minor: null, market_cap_status: "NO_TRADE" }], accounts: [{ ...snapshot.accounts[0], additional_assets: [{ instrument_id: 9002, assets: 75, reserved_assets: 0 }] }], additional_markets: [market] };
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {} : multi));
  vi.stubGlobal("fetch", fetcher);
  const view = render(<Sandbox view="exchange" />);
  await screen.findByText(/sandbox-default/);
  expect(screen.getByRole("region", { name: "Sandbox market watch" })).toHaveTextContent("SLATE37");
  expect(screen.getByRole("region", { name: "Sandbox market watch" })).toHaveTextContent("No trade");
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "11" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "95" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "3" } });
  fireEvent.click(screen.getByRole("button", { name: "View SLATE market" }));
  expect(screen.getByLabelText("Order ID")).toHaveValue("");
  expect(screen.getByLabelText("Price in BSC minor units")).toHaveValue("");
  expect(screen.getByLabelText("Quantity")).toHaveValue("");
  fireEvent.change(screen.getByLabelText("Market"), { target: { value: "primary" } });
  expect(screen.getByLabelText("Order ID")).toHaveValue("11");
  expect(screen.getByLabelText("Price in BSC minor units")).toHaveValue("95");
  expect(screen.getByLabelText("Quantity")).toHaveValue("3");
  fireEvent.change(screen.getByLabelText("Market"), { target: { value: "9002" } });
  expect(screen.getByRole("button", { name: "View SLATE market" })).toHaveAttribute("aria-pressed", "true");
  expect(screen.getByText(/sandbox-default.*SLATE/)).toBeInTheDocument();
  expect(screen.getByText("Available SLATE: 75")).toBeInTheDocument();
  view.rerender(<Sandbox view="ownership" />);
  expect(screen.getByText("75")).toBeInTheDocument();
  view.rerender(<Sandbox view="overview" />);
  expect(screen.getByText("75 / 75 units")).toBeInTheDocument();
  expect(screen.getByText(/Slate Systems.*unavailable until first trade/)).toBeInTheDocument();
  expect(screen.getByText(/Technology sector.*unavailable until all constituents trade/)).toBeInTheDocument();
  expect(screen.getByRole("heading", { name: "Broad" })).toBeInTheDocument();
  expect(screen.getByText("Awaiting prices")).toBeInTheDocument();
  view.rerender(<Sandbox view="events" />);
  expect(screen.getByText("Demand shift")).toBeInTheDocument();
  expect(screen.getByText("+5 ticks")).toBeInTheDocument();
  view.rerender(<Sandbox view="exchange" />);
  expect(screen.getByText(/Best bid: 37/)).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Bid depth" })).toHaveTextContent("372");
  expect(screen.getByText(/Displayed-depth imbalance: \+100\.0%/)).toBeInTheDocument();
  expect(screen.getByText("No asks.")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "40" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/orders") && init?.method === "POST")).toBe(true));
  const call = fetcher.mock.calls.find(([url]) => String(url).endsWith("/orders"));
  expect(JSON.parse(String(call?.[1]?.body)).instrument_id).toBe(9002);
});

it("filters scenario events by authoritative state and market across world revisions", async () => {
  let revision = 10;
  const slate = { instrument_id: 9002, asset_symbol: "SLATE", bids: [], asks: [], working_orders: [], trades: [], bars: [], trades_truncated: false, bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, revision, instrument_id: 9001, additional_markets: [slate], events: [
    { event_id: 1, name: "Materials shock", instrument_id: 9001, start_step: 2, duration_steps: 5, reference_delta_ticks: -8, status: "COMPLETED" },
    { event_id: 2, name: "Technology recovery", instrument_id: 9002, start_step: 8, duration_steps: 10, reference_delta_ticks: 5, status: revision === 10 ? "SCHEDULED" : "ACTIVE" },
  ] })));
  render(<Sandbox view="events" />);
  expect(await screen.findByRole("row", { name: /Technology recovery Scheduled SLATE/ })).toBeInTheDocument();
  expect(screen.getByText("Privileged researcher view · Revision 10")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Event market"), { target: { value: "9002" } });
  expect(screen.queryByRole("row", { name: /Materials shock/ })).not.toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Event state"), { target: { value: "ACTIVE" } });
  expect(screen.getByText("No events match these filters.")).toBeInTheDocument();
  revision = 11;
  fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" }));
  expect(await screen.findByRole("row", { name: /Technology recovery Active SLATE/ })).toBeInTheDocument();
  expect(screen.getByText("Privileged researcher view · Revision 11")).toBeInTheDocument();
});

it("reports the remaining lifetime order capacity independently of the journal window", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accepted_order_count: 91000, accepted_order_capacity: 100000, command_capacity: 20000 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Order history has room for 9,000 more orders/)).toHaveTextContent("retain accepted order receipts across journal compaction");
  expect(screen.queryByText(/The command journal is nearing its limit/)).not.toBeInTheDocument();
});

it("explains automatic journal rollover and the remaining order limit", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, revision: 95000, durable: true, automatic_checkpoint_rollover_supported: true, accepted_order_count: 100000, accepted_order_capacity: 100000, command_capacity: 100000 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Journal windows roll over automatically/)).toHaveTextContent("up to the absolute revision limit");
  expect(screen.getByRole("alert")).toHaveTextContent("Order history is full. New orders are unavailable in this world.");
  expect(screen.getByRole("button", { name: "Find order receipt" })).toBeEnabled();
});

it("rejects an order count above the advertised lifetime capacity", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accepted_order_count: 101, accepted_order_capacity: 100 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox order capacity cannot be displayed safely.");
});

it("rejects a malformed automatic rollover capability", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, automatic_checkpoint_rollover_supported: "yes" })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});

it("reports a supply mismatch without treating missing positions as zero", async () => {
  const market = { instrument_id: 9002, asset_symbol: "SLATE", issued_assets: 10, bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, issued_cash: 801, additional_markets: [market] })));
  render(<Sandbox view="ownership" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Ownership does not match issued supply");
  fireEvent.change(screen.getByLabelText("Market"), { target: { value: "9002" } });
  expect(screen.getByText("Check unavailable")).toBeInTheDocument();
});

it("labels portfolio valuations with stale or unknown-age marks", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accounts: [{ ...snapshot.accounts[0], stale_instruments: [1], unknown_age_instruments: [2] }] })));
  render(<Sandbox view="ownership" />);
  expect(await screen.findByText("1000 · stale marks · mark age unavailable")).toBeInTheDocument();
});

it("inspects one participant across markets and discloses truncated research history", async () => {
  const market = { instrument_id: 2, asset_symbol: "SLATE", bids: [], asks: [], working_orders: [{ order_id: 17, participant_id: 1, side: "SELL", price: 40, remaining_quantity: 2 }], trades: [{ trade_id: 3, price: 40, quantity: 1, buyer_account_id: "2", seller_account_id: "1" }], trades_truncated: true, bars: [], bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, accounts: [{ ...snapshot.accounts[0], sector_exposures: [{ sector: "Materials", value_minor: "520" }], asset_value_minor: "520", total_value_minor: "1320", largest_position_instrument_id: 2, largest_position_value_minor: "320", unpriced_instruments: [], stale_instruments: [2], unknown_age_instruments: [], additional_assets: [{ instrument_id: 2, assets: 8, reserved_assets: 2 }] }], additional_markets: [market] })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByRole("heading", { name: "Participant 1 · researcher inspection" })).toBeInTheDocument();
  expect(screen.getByText(/older executions omitted/)).toBeInTheDocument();
  expect(screen.getByText(/At revision 2 · Asset value: 520/)).toHaveTextContent("Total cash plus assets: 1320 BSC minor units");
  expect(screen.getByRole("table", { name: "Participant sector exposure" })).toHaveTextContent("Materials52039.39%");
  expect(screen.getByText(/Asset exposure:/)).toHaveTextContent("39.39% of total marked portfolio value. Largest position: SLATE · 24.24% of total");
  expect(screen.getByText(/Unpriced holdings:/)).toHaveTextContent("Unpriced holdings: None · Stale marks: SLATE · Unknown mark age: None");
  expect(screen.getByRole("region", { name: "Inspected participant holdings" })).toHaveTextContent("SLATE82640Unavailable320");
  expect(screen.getByRole("region", { name: "Inspected participant holdings" })).toHaveTextContent("BASALT40450Unavailable200");
  expect(screen.getByRole("region", { name: "Inspected participant orders" })).toHaveTextContent("SLATE17SELL402");
  expect(screen.getByRole("region", { name: "Inspected participant executions" })).toHaveTextContent("SLATE3Seller401");
  fireEvent.click(screen.getByRole("button", { name: "Close participant inspection" }));
  expect(screen.queryByRole("heading", { name: "Participant 1 · researcher inspection" })).not.toBeInTheDocument();
});

it("loads participant history from the inspected world's selected market", async () => {
  const instance = "a".repeat(32);
  const fetcher = vi.fn(async (input: RequestInfo | URL) => String(input).includes("/participants/1/markets/1/executions")
    ? Response.json({ environment: "SANDBOX", access: "PRIVILEGED_RESEARCH", world_id: "sandbox-default", instance_id: instance,
        participant_id: "1", instrument_id: "1", revision: "2", virtual_time_ns: "1", storage_uncertain: false, scanned: 1,
        next_before: null, executions: [{ trade_id: "1", order_id: "4", role: "BUYER", price_minor: "50", quantity: "4", virtual_time_ns: "1" }] })
    : Response.json({ ...snapshot, instance_id: instance, instrument_id: 1, participant_execution_history_supported: true }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  fireEvent.click(screen.getByRole("button", { name: "Load participant history" }));
  expect(await screen.findByRole("region", { name: "Participant historical executions" })).toHaveTextContent("BUYER");
  expect(fetcher.mock.calls.some(([input]) => String(input).includes("/participants/1/markets/1/executions?limit=50"))).toBe(true);
});

it("shows autonomous buy capacity using only manual same-market bids", async () => {
  const market = { instrument_id: 2, asset_symbol: "SLATE", bids: [], asks: [], working_orders: [
    { order_id: 17, participant_id: 1, side: "BUY", price: 40, remaining_quantity: 2, autonomous: false },
    { order_id: 18, participant_id: 1, side: "BUY", price: 39, remaining_quantity: 1, autonomous: true }
  ], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, participant_model_version: 10,
    participants: [{ ...snapshot.participants[0], instrument_id: 2, inventory_limit: 12 }],
    accounts: [{ ...snapshot.accounts[0], additional_assets: [{ instrument_id: 2, assets: 8, reserved_assets: 0 }] }], additional_markets: [market] })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByText(/Autonomous buy capacity in SLATE/)).toHaveTextContent("2 units at this revision. 2 units of outstanding manual buys");
  expect(screen.getByText(/Autonomous buy capacity in SLATE/)).toHaveTextContent("manual orders are not limited");
});

it("computes participant capacity with a full-width inventory limit", async () => {
  const limit = "18446744073709551615";
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, participant_model_version: 10,
    participants: [{ ...snapshot.participants[0], inventory_limit: limit }] })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByText(/Inventory limit:/)).toHaveTextContent(new Intl.NumberFormat().format(BigInt(limit)));
  expect(screen.getByText(/Autonomous buy capacity in BASALT/)).toHaveTextContent(new Intl.NumberFormat().format(BigInt(limit) - 4n));
});

it("distinguishes unpriced holdings from a zero-valued portfolio", async () => {
  const market = { instrument_id: 2, asset_symbol: "SLATE", bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, accounts: [{ ...snapshot.accounts[0], asset_value_minor: null, total_value_minor: null, valuation_status: "UNPRICED", unpriced_instruments: [2], stale_instruments: [], unknown_age_instruments: [], additional_assets: [{ instrument_id: 2, assets: 8, reserved_assets: 0 }] }, { participant_id: 2, cash: 0, reserved_cash: 0, assets: 0, reserved_assets: 0, asset_value_minor: "0", total_value_minor: "0", valuation_status: "COMPLETE", unpriced_instruments: [], stale_instruments: [], unknown_age_instruments: [], additional_assets: [{ instrument_id: 2, assets: 0, reserved_assets: 0 }] }], additional_markets: [market] })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByText(/Asset value: Unavailable/)).toHaveTextContent("Status: unpriced");
  expect(screen.getByText(/Asset exposure:/)).toHaveTextContent("unavailable");
  expect(screen.getByText(/Unpriced holdings:/)).toHaveTextContent("Unpriced holdings: SLATE");
  expect(screen.getByRole("region", { name: "Inspected participant holdings" })).toHaveTextContent("SLATE808No tradeNo tradeUnavailable");
  fireEvent.click(screen.getByRole("button", { name: "Inspect participant 2" }));
  expect(screen.getByText(/Asset value: 0/)).toHaveTextContent("Total cash plus assets: 0 BSC minor units · Status: complete");
  expect(screen.getByText(/Asset exposure:/)).toHaveTextContent("unavailable");
});

it("computes concentration exactly for large values and distinguishes cash-only holdings", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, accounts: [
    { ...snapshot.accounts[0], asset_value_minor: "9223372036854775807", total_value_minor: "18446744073709551615", largest_position_instrument_id: 1, largest_position_value_minor: "9223372036854775807" },
    { participant_id: 2, cash: 800, reserved_cash: 0, assets: 0, reserved_assets: 0, asset_value_minor: "0", total_value_minor: "800", largest_position_instrument_id: null, largest_position_value_minor: null }
  ] })));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Inspect participant 1" }));
  expect(screen.getByText(/Asset exposure:/)).toHaveTextContent("49.99% of total marked portfolio value. Largest position: BASALT · 49.99% of total");
  fireEvent.click(screen.getByRole("button", { name: "Inspect participant 2" }));
  expect(screen.getByText(/Asset exposure:/)).toHaveTextContent("0.00% of total marked portfolio value. Largest position: none");
});

it("validates the selected market tick and exchange bounds before submitting", async () => {
  const market = { instrument_id: 2, asset_symbol: "SLATE", tick_size: 5, bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  const fetcher = vi.fn(async (_url: RequestInfo | URL, _init?: RequestInit) => Response.json({ ...snapshot, max_order_price: 100, max_order_quantity: 10, additional_markets: [market] }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Market"), { target: { value: "2" } });
  expect(screen.getByText(/Price increment: 5 BSC minor units/)).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "41" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(screen.getByText("Price must be a multiple of 5 minor units.")).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "105" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  expect(screen.getByText("Price or quantity exceeds the exchange limit.")).toBeInTheDocument();
  expect(fetcher.mock.calls.every(([, init]) => !init || init.method !== "POST")).toBe(true);
});

it("shows the revision of an authoritative integrity check", async () => {
  vi.stubGlobal("fetch", vi.fn(async (url: RequestInfo | URL) => Response.json(String(url).endsWith("/integrity") ? { world_id: "sandbox-default", revision: 1, ledger_ok: true, exchange_ok: true } : snapshot)));
  render(<Sandbox view="ownership" />);
  fireEvent.click(await screen.findByRole("button", { name: "Check ledger and exchange integrity" }));
  expect(await screen.findByText(/Integrity at revision 1: ledger passed; exchange and reservations passed/)).toHaveTextContent("World revision has since changed.");
});

it("discards pending commands and integrity results when the active world changes", async () => {
  let worldId = "sandbox-default";
  let finishOrder!: (value: Response) => void;
  let finishNewOrder!: (value: Response) => void;
  let finishIntegrity!: (value: Response) => void;
  const orderResponse = new Promise<Response>(resolve => { finishOrder = resolve; });
  const newOrderResponse = new Promise<Response>(resolve => { finishNewOrder = resolve; });
  const integrityResponse = new Promise<Response>(resolve => { finishIntegrity = resolve; });
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") return String(url).includes("world-new") ? newOrderResponse : orderResponse;
    if (String(url).endsWith("/integrity")) return integrityResponse;
    return Response.json({ ...snapshot, world_id: worldId });
  });
  vi.stubGlobal("fetch", fetcher);
  const view = render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  view.rerender(<Sandbox view="ownership" />);
  fireEvent.click(screen.getByRole("button", { name: "Check ledger and exchange integrity" }));
  view.rerender(<Sandbox view="exchange" />);
  fireEvent.change(screen.getByLabelText("Receipt order ID"), { target: { value: "99" } });
  worldId = "world-new";
  fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" }));
  expect(await screen.findByRole("heading", { name: /world-new/ })).toBeInTheDocument();
  expect(screen.getByLabelText("Order ID")).toHaveValue("");
  expect(screen.getByLabelText("Receipt order ID")).toHaveValue("");
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeEnabled();
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "43" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await act(async () => {
    finishOrder(Response.json({ order_id: 42, status: "FILLED", filled_quantity: 2, remaining_quantity: 0 }));
    finishIntegrity(Response.json({ world_id: "sandbox-default", revision: 2, ledger_ok: true, exchange_ok: true }));
  });
  expect(screen.queryByText(/Order 42 · FILLED/)).not.toBeInTheDocument();
  view.rerender(<Sandbox view="ownership" />);
  expect(screen.queryByText(/Integrity at revision/)).not.toBeInTheDocument();
  view.rerender(<Sandbox view="exchange" />);
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled();
  await act(async () => finishNewOrder(Response.json({ order_id: 43, status: "NEW", filled_quantity: 0, remaining_quantity: 1 })));
  expect(await screen.findByText(/Order 43 · NEW/)).toBeInTheDocument();
  expect(fetcher.mock.calls.some(([url]) => String(url).startsWith("/api/v1/sandbox/worlds/sandbox-default/"))).toBe(true);
});

it("preserves the ticket draft across a temporary outage of the same world", async () => {
  let online = true;
  vi.stubGlobal("fetch", vi.fn(async () => online ? Response.json(snapshot) : Response.json({ message: "Offline" }, { status: 503 })));
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "3" } });
  online = false;
  fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Showing the last confirmed snapshot while retrying.");
  online = true;
  fireEvent.click(screen.getByRole("button", { name: "Retry" }));
  await waitFor(() => expect(screen.queryByRole("alert")).not.toBeInTheDocument());
  expect(screen.getByLabelText("Order ID")).toHaveValue("42");
  expect(screen.getByLabelText("Quantity")).toHaveValue("3");
});

it("scopes orders to the server instance even when a replacement reuses the world ID", async () => {
  let instance = "a".repeat(32);
  let finish!: (value: Response) => void;
  const pending = new Promise<Response>(resolve => { finish = resolve; });
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST" ? pending : Response.json({ ...snapshot, instance_id: instance }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  expect(screen.getByRole("link", { name: "Download initial genesis configuration" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/sandbox-default/genesis.json?instance_id=${"a".repeat(32)}`);
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  const post = fetcher.mock.calls.find(([, init]) => init?.method === "POST");
  expect(new Headers(post?.[1]?.headers).get("X-Basalt-Instance")).toBe("a".repeat(32));
  instance = "b".repeat(32);
  fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" }));
  await waitFor(() => expect(screen.getByLabelText("Order ID")).toHaveValue(""));
  await act(async () => finish(Response.json({ order_id: 42, status: "FILLED" })));
  expect(screen.queryByText(/Order 42 · FILLED/)).not.toBeInTheDocument();
});

it("rediscovers a replacement instance after a rejected command without retrying it", async () => {
  let instance = "a".repeat(32);
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      instance = "b".repeat(32);
      return Response.json({ code: "SANDBOX_INSTANCE_CHANGED", message: "Refresh before retrying" }, { status: 409 });
    }
    return Response.json({ ...snapshot, instance_id: instance });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Order ID"), { target: { value: "42" } });
  fireEvent.change(screen.getByLabelText("Price in BSC minor units"), { target: { value: "50" } });
  fireEvent.change(screen.getByLabelText("Quantity"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Submit limit order" }));
  await waitFor(() => expect(screen.getByLabelText("Order ID")).toHaveValue(""));
  expect(fetcher.mock.calls.filter(([, init]) => init?.method === "POST")).toHaveLength(1);
});

it("does not replace a newer world revision with an older snapshot from the same instance", async () => {
  let revision = 5, instance = "a".repeat(32);
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, revision, instance_id: instance })));
  render(<Sandbox view="exchange" />);
  const overview = (await screen.findByRole("heading", { name: /sandbox-default · BASALT/ })).parentElement;
  expect(overview).toHaveTextContent("Revision 5");
  revision = 4;
  await act(async () => fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" })));
  expect(overview).toHaveTextContent("Revision 5");
  revision = 1; instance = "b".repeat(32);
  await act(async () => fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" })));
  expect(overview).toHaveTextContent("Revision 1");
});

it("keeps newer clock status when an older revision arrives", async () => {
  let revision = 5;
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", instance_id: "a".repeat(32), scenario_name: "normal", seed: "42", virtual_time_ns: revision * 1_000_000_000, revision, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] })));
  render(<SandboxControlBar />);
  expect(await screen.findByText(/00:00:05/)).toBeInTheDocument();
  revision = 4;
  await act(async () => window.dispatchEvent(new Event(SANDBOX_CHANGED)));
  expect(screen.getByText(/00:00:05/)).toBeInTheDocument();
  expect(screen.queryByText(/00:00:04/)).not.toBeInTheDocument();
});

it.each([true, false])("refreshes a paused snapshot observed by the control bar (restart=%s)", async restart => {
  vi.useFakeTimers();
  const originalInstance = "a".repeat(32);
  const replacementInstance = restart ? "b".repeat(32) : originalInstance;
  const replacementRevision = restart ? 0 : 3;
  let current = { ...snapshot, instance_id: originalInstance };
  const fetcher = vi.fn(async (path: string) => Response.json(path.endsWith("/status")
    ? { ...current, scenario_name: "normal", seed: "42", controls: ["STEP"] }
    : current));
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<><SandboxControlBar /><Sandbox view="exchange" /></>); });
  fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
  current = { ...current, instance_id: replacementInstance, revision: replacementRevision };
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.getByText(new RegExp(`Revision ${replacementRevision} · Virtual time`))).toBeInTheDocument();
  expect(screen.getByLabelText("Order ID")).toHaveValue(restart ? "" : "42");
  expect(fetcher.mock.calls.map(([path]) => path)).toEqual([
    "/api/v1/sandbox/active/status", "/api/v1/sandbox/active",
    "/api/v1/sandbox/active/status", "/api/v1/sandbox/active"
  ]);
});

it("applies a slow running snapshot before polling again and stops after pause", async () => {
  vi.useFakeTimers();
  let settle!: (response: Response) => void;
  const pending = new Promise<Response>(resolve => { settle = resolve; });
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json({ ...snapshot, clock_mode: "RUNNING" }))
    .mockReturnValueOnce(pending);
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<Sandbox view="exchange" />); });
  await act(async () => { await vi.advanceTimersByTimeAsync(4_000); });
  expect(fetcher).toHaveBeenCalledTimes(2);
  await act(async () => { settle(Response.json({ ...snapshot, revision: 3 })); });
  expect(screen.getByText(/Revision 3 · Virtual time/)).toBeInTheDocument();
  await act(async () => { await vi.advanceTimersByTimeAsync(3_000); });
  expect(fetcher).toHaveBeenCalledTimes(2);
});

it("keeps retrying a running world after a transient snapshot failure", async () => {
  vi.useFakeTimers();
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json({ ...snapshot, clock_mode: "RUNNING" }))
    .mockRejectedValueOnce(new TypeError("Connection lost"))
    .mockResolvedValueOnce(Response.json({ ...snapshot, revision: 6 }));
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<Sandbox view="exchange" />); });
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.getByRole("alert")).toHaveTextContent("Showing the last confirmed snapshot while retrying.");
  expect(screen.getByText(/Revision 2 · Virtual time/)).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled();
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.getByText(/Revision 6 · Virtual time/)).toBeInTheDocument();
  expect(screen.queryByRole("alert")).not.toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeEnabled();
});

it("retains a paused snapshot after a failed manual refresh and recovers at the same revision", async () => {
  vi.useFakeTimers();
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json(snapshot))
    .mockRejectedValueOnce(new TypeError("Connection lost"))
    .mockResolvedValueOnce(Response.json(snapshot));
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<Sandbox view="exchange" />); });
  fireEvent.change(screen.getByRole("textbox", { name: "Order ID" }), { target: { value: "42" } });
  await act(async () => fireEvent.click(screen.getByRole("button", { name: "Refresh Sandbox" })));
  expect(screen.getByRole("alert")).toHaveTextContent("Showing the last confirmed snapshot while retrying.");
  expect(screen.getByText(/Revision 2 · Virtual time/)).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled();
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.queryByRole("alert")).not.toBeInTheDocument();
  expect(screen.getByRole("textbox", { name: "Order ID" })).toHaveValue("42");
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeEnabled();
  await act(async () => { await vi.advanceTimersByTimeAsync(3_000); });
  expect(fetcher).toHaveBeenCalledTimes(3);
});

it("disables orders when paused status polling detects a connection outage", async () => {
  vi.useFakeTimers();
  let online = true;
  const status = { ...snapshot, scenario_name: "normal", seed: "42", controls: ["STEP"] };
  const fetcher = vi.fn(async (path: string) => {
    if (!online) throw new TypeError("Connection lost");
    return Response.json(path.endsWith("/status") ? status : snapshot);
  });
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<><SandboxControlBar /><Sandbox view="exchange" /></>); });
  online = false;
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.getByRole("alert")).toHaveTextContent("Showing the last confirmed snapshot while retrying.");
  expect(screen.getByText(/Revision 2 · Virtual time/)).toBeInTheDocument();
  expect(screen.queryByRole("button", { name: "Advance one second" })).not.toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeDisabled();
  online = true;
  await act(async () => { await vi.advanceTimersByTimeAsync(1_000); });
  expect(screen.queryByRole("alert")).not.toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Advance one second" })).toBeEnabled();
  expect(screen.getByRole("button", { name: "Submit limit order" })).toBeEnabled();
});

it("releases the status polling slot after an aborted request", async () => {
  vi.useFakeTimers();
  const status = { environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42",
    virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] };
  let stalled: AbortSignal | undefined;
  const fetcher = vi.fn()
    .mockResolvedValueOnce(Response.json(status))
    .mockImplementationOnce((_path: string, init: RequestInit) => new Promise<Response>((_, reject) => {
      stalled = init.signal!;
      stalled.addEventListener("abort", () => reject(stalled?.reason), { once: true });
    }))
    .mockResolvedValueOnce(Response.json({ ...status, virtual_time_ns: 3_000_000_001, revision: 4 }));
  vi.stubGlobal("fetch", fetcher);
  await act(async () => { render(<SandboxControlBar />); });
  await act(async () => { await vi.advanceTimersByTimeAsync(12_000); });
  expect(stalled?.aborted).toBe(true);
  expect(fetcher).toHaveBeenCalledTimes(3);
  expect(screen.getByText("Day 1 00:00:03")).toBeInTheDocument();
});

it("does not revert a pause when an older pacing generation has the same revision", async () => {
  let generation: string | undefined = "2", clock = "PAUSED";
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", instance_id: "a".repeat(32), pacing_generation: generation, scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 5, durable: false, clock_mode: clock, speed: 1, pacing_error: "", controls: ["PLAY", "PAUSE"] })));
  render(<SandboxControlBar />);
  expect(await screen.findByText("Paused")).toBeInTheDocument();
  generation = undefined;
  await act(async () => window.dispatchEvent(new Event(SANDBOX_CHANGED)));
  generation = "1"; clock = "RUNNING";
  await act(async () => window.dispatchEvent(new Event(SANDBOX_CHANGED)));
  expect(screen.getByText("Paused")).toBeInTheDocument();
  expect(screen.queryByText(/Running at target/)).not.toBeInTheDocument();
});

it("rejects malformed pacing generations instead of comparing unsafe values", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instance_id: "a".repeat(32), pacing_generation: "18446744073709551616" })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("alert")).toHaveTextContent("Sandbox data cannot be displayed safely");
});

it("does not show an old world's control error after switching worlds", async () => {
  let worldId = "sandbox-default";
  let finish!: (value: Response) => void;
  const pending = new Promise<Response>(resolve => { finish = resolve; });
  vi.stubGlobal("fetch", vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST" ? pending : Response.json({ environment: "SANDBOX", world_id: worldId, scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["PLAY", "STEP"] })));
  render(<SandboxControlBar />);
  fireEvent.change(await screen.findByLabelText("Speed"), { target: { value: "10" } });
  fireEvent.click(screen.getByRole("button", { name: "Play" }));
  worldId = "world-new";
  act(() => window.dispatchEvent(new Event(SANDBOX_CHANGED)));
  expect(await screen.findByText("world-new")).toBeInTheDocument();
  expect(screen.getByLabelText("Speed")).toHaveValue("1");
  expect(screen.getByRole("button", { name: "Play" })).toBeEnabled();
  await act(async () => finish(Response.json({ message: "Old world rejected" }, { status: 503 })));
  expect(screen.queryByText("Old world rejected")).not.toBeInTheDocument();
});

it("scopes clock commands to a replacement instance of the same world", async () => {
  let instance = "a".repeat(32);
  let finish!: (value: Response) => void;
  const pending = new Promise<Response>(resolve => { finish = resolve; });
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST" ? pending : Response.json({ environment: "SANDBOX", world_id: "sandbox-default", instance_id: instance, scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["PLAY"] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxControlBar />);
  fireEvent.change(await screen.findByLabelText("Speed"), { target: { value: "10" } });
  fireEvent.click(screen.getByRole("button", { name: "Play" }));
  const post = fetcher.mock.calls.find(([, init]) => init?.method === "POST");
  expect(new Headers(post?.[1]?.headers).get("X-Basalt-Instance")).toBe("a".repeat(32));
  instance = "b".repeat(32);
  act(() => window.dispatchEvent(new Event(SANDBOX_CHANGED)));
  await waitFor(() => expect(screen.getByLabelText("Speed")).toHaveValue("1"));
  expect(screen.getByRole("button", { name: "Play" })).toBeEnabled();
  await act(async () => finish(Response.json({ message: "Old instance rejected" }, { status: 409 })));
  expect(screen.queryByText("Old instance rejected")).not.toBeInTheDocument();
});

it("computes displayed depth imbalance and handles an empty book", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, bids: [{ price: 49, quantity: 1 }], asks: [{ price: 51, quantity: 3 }] })));
  const view = render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Displayed-depth imbalance: −50\.0%/)).toBeInTheDocument();
  view.unmount();
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(snapshot)));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Displayed-depth imbalance: unavailable/)).toBeInTheDocument();
});

it("aggregates execution candles without inventing empty intervals", () => {
  const bars = [
    { start_ns: 0, open: 50, high: 55, low: 48, close: 53, volume: 4, trade_count: 2 },
    { start_ns: 120_000_000_000, open: 53, high: 60, low: 51, close: 58, volume: 3, trade_count: 1 },
    { start_ns: 600_000_000_000, open: 58, high: 59, low: 56, close: 57, volume: 1, trade_count: 1 },
  ];
  const result = aggregateBars(bars, 5, 660_000_000_000);
  expect(result).toEqual([
    { start_ns: 0, open: 50, high: 60, low: 48, close: 58, volume: 7, trade_count: 3, finalized: true },
    { start_ns: 600_000_000_000, open: 58, high: 59, low: 56, close: 57, volume: 1, trade_count: 1, finalized: false },
  ]);
  expect(aggregateBars([{ ...bars[0], volume: Number.MAX_SAFE_INTEGER }, bars[1]], 5)).toBeNull();
});

it("updates candles without recreating or refitting the current market chart", async () => {
  for (const mock of Object.values(chartMocks)) mock.mockClear();
  const first = { start_ns: 0, open: 50, high: 51, low: 49, close: 51, volume: 3 };
  const next = { ...first, start_ns: 60_000_000_000, high: 53, close: 53 };
  const view = render(<SandboxChart currency="BSC" marketScope="BASALT" truncated={false} bars={[first]} />);
  await waitFor(() => expect(chartMocks.fitContent).toHaveBeenCalledTimes(1));

  view.rerender(<SandboxChart currency="BSC" marketScope="BASALT" truncated={false} bars={[first, next]} />);
  expect(chartMocks.setData).toHaveBeenLastCalledWith([
    { time: 0, open: 50, high: 51, low: 49, close: 51 },
    { time: 60, open: 50, high: 53, low: 49, close: 53 },
  ]);
  expect(chartMocks.createChart).toHaveBeenCalledTimes(1);
  expect(chartMocks.fitContent).toHaveBeenCalledTimes(1);
  expect(chartMocks.remove).not.toHaveBeenCalled();
  fireEvent.click(screen.getByRole("button", { name: "Fit history" }));
  expect(chartMocks.fitContent).toHaveBeenCalledTimes(2);

  fireEvent.change(screen.getByRole("combobox", { name: "Interval" }), { target: { value: "5" } });
  await waitFor(() => expect(chartMocks.fitContent).toHaveBeenCalledTimes(3));
  view.rerender(<SandboxChart currency="BSC" marketScope="SLATE" truncated={false} bars={[next]} />);
  await waitFor(() => expect(chartMocks.fitContent).toHaveBeenCalledTimes(4));
  expect(screen.getByRole("combobox", { name: "Interval" })).toHaveValue("5");
  view.rerender(<SandboxChart currency="BSC" marketScope="SLATE" truncated={false} bars={[]} />);
  expect(chartMocks.remove).toHaveBeenCalledTimes(3);
  expect(screen.getByText("No candles yet. Executions create price history.")).toBeInTheDocument();
});

it("switches chart intervals and warns when the first aggregate may be incomplete", () => {
  render(<SandboxChart currency="BSC" marketScope="BASALT" truncated virtualTimeNs={360_000_000_000} bars={[{ start_ns: 60_000_000_000, open: 50, high: 60, low: 40, close: 55, volume: 3, trade_count: 2, finalized: true }]} />);
  fireEvent.change(screen.getByLabelText("Interval"), { target: { value: "5" } });
  expect(screen.getByText(/first aggregated interval may be incomplete/)).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sandbox candle values", hidden: true })).toHaveTextContent("Finalized");
});

it("distinguishes retained market totals from the limited execution table", async () => {
  const trades = Array.from({ length: 101 }, (_, i) => ({ trade_id: i + 1, price: 10, quantity: 2, buyer_account_id: "1", seller_account_id: "2" }));
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, trades, trades_truncated: true })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/Retained execution volume: 202.*Retained notional: 2,020/)).toBeInTheDocument();
  expect(screen.getByText(/earlier executions are excluded/)).toBeInTheDocument();
  expect(screen.getByText("Showing the latest 100 retained executions; older executions are not shown.")).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sandbox executions" }).querySelectorAll("tbody tr")).toHaveLength(100);
});

it("shows population and initializes speed from the connected world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: true, clock_mode: "PAUSED", speed: 10, participant_count: 100, pacing_error: "", controls: ["STEP", "PLAY", "PAUSE"] })));
  render(<SandboxControlBar />);
  expect(await screen.findByText("Participants 100")).toBeInTheDocument();
  await waitFor(() => expect(screen.getByLabelText("Speed")).toHaveValue("10"));
  fireEvent.change(screen.getByLabelText("Speed"), { target: { value: "100" } });
  expect(screen.getByLabelText("Speed")).toHaveValue("100");
});

it("qualifies market-watch last prices with the reported freshness", async () => {
  const company = { name: "Basalt", sector: "Materials", instrument_id: 1, outstanding_shares: "4", fundamental_reference: 50, last_trade_price: 50, market_cap_minor: "200", market_cap_status: "AVAILABLE", price_freshness: "STALE" };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instrument_id: 1, companies: [company] })));
  render(<Sandbox view="exchange" />);
  const watch = await screen.findByRole("region", { name: "Sandbox market watch" });
  expect(watch).toHaveTextContent("50");
  expect(watch).toHaveTextContent("stale");
});

it("warns when encoded journal entries near capacity", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, journal_entry_count: 18000, journal_entry_capacity: 20000, command_capacity: 100000 })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByText(/The command journal is nearing its limit/)).toHaveTextContent("Journal entries used 18,000 / 20,000.");
});

it("shows the runtime explanation when playback stops", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", lifecycle_state: "PAUSED_ERROR", speed: 1, pacing_error: "JOURNAL_FULL", pacing_error_message: "World journal entry limit reached", controls: ["STEP", "PLAY", "PAUSE"] })));
  render(<SandboxControlBar />);
  expect(await screen.findByRole("alert")).toHaveTextContent("World journal entry limit reached");
  expect(screen.getByText("Paused after playback error")).toBeInTheDocument();
});

it("loads execution history for the selected market", async () => {
  const market = { instrument_id: 2, asset_symbol: "COPPER", tick_size: 1, issued_assets: 4, bids: [], asks: [], working_orders: [], trades: [], trades_truncated: false, bars: [], bars_truncated: false };
  const instance = "a".repeat(32);
  const fetcher = vi.fn(async (url: RequestInfo | URL) => Response.json(String(url).includes("/executions?")
    ? { environment: "SANDBOX", world_id: "sandbox-default", instance_id: instance, instrument_id: "2", revision: "2", virtual_time_ns: "1", storage_uncertain: false, executions: [{ trade_id: "1", price_minor: "42", quantity: "1", virtual_time_ns: "1", aggressor_side: "BUY" }], next_before: null }
    : { ...snapshot, instance_id: instance, instrument_id: 1, reverse_execution_history_supported: true, additional_markets: [market] }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.change(await screen.findByLabelText("Market"), { target: { value: "2" } });
  expect(screen.getByRole("heading", { name: "Execution history · COPPER" })).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Load execution history" }));
  expect(await screen.findByRole("region", { name: "Historical Sandbox executions" })).toHaveTextContent("42");
  expect(fetcher.mock.calls.some(([url]) => String(url).includes("/markets/2/executions?order=desc&limit=50"))).toBe(true);
});

it("distinguishes recovery-required lifecycle and rejects contradictory status", async () => {
  const base = { environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: true, clock_mode: "PAUSED", speed: 1, pacing_error: "STORAGE_COMMIT_UNCERTAIN", storage_uncertain: true, controls: ["STEP", "PLAY", "PAUSE"] };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...base, lifecycle_state: "RECOVERY_REQUIRED" })));
  const view = render(<SandboxControlBar />);
  expect(await screen.findByText("Recovery required")).toBeInTheDocument();
  expect(screen.getByRole("alert")).toHaveTextContent("Reopen the Sandbox");
  expect(screen.getByRole("button", { name: "Play" })).toBeDisabled();
  expect(screen.getByRole("button", { name: "Advance one second" })).toBeDisabled();
  view.unmount();
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...base, lifecycle_state: "PAUSED" })));
  render(<SandboxControlBar />);
  expect(await screen.findByText(/Sandbox status cannot be displayed safely/)).toBeInTheDocument();
  expect(screen.queryByRole("button", { name: "Play" })).not.toBeInTheDocument();
});

it("offers a labeled research export only after a candle is finalized", async () => {
  const bar = { start_ns: 0, open: 50, high: 50, low: 50, close: 50, volume: 1, trade_count: 1, finalized: true };
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...snapshot, instance_id: "c".repeat(32), instrument_id: 9001, virtual_time_ns: 60_000_000_000, bars: [bar] })));
  render(<Sandbox view="exchange" />);
  expect(await screen.findByRole("link", { name: "Download Sandbox history CSV" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/sandbox-default/markets/9001/history.csv?instance_id=${"c".repeat(32)}`);
  expect(screen.getByRole("link", { name: "Download history with provenance" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/sandbox-default/markets/9001/history.json?instance_id=${"c".repeat(32)}`);
  expect(screen.getByText(/virtual timestamps/)).toBeInTheDocument();
});

it("runs a labeled Sandbox research baseline for the selected market", async () => {
  const result = { environment: "SANDBOX", world_id: "sandbox-default", world_revision: 2, instrument_id: 9001, currency: "BSC", seed: "42", order_quantity: 1, price_scale: 10000, slippage_ticks: 0, fee_basis_points: 0, cost_model: "ZERO_FEES_ZERO_SLIPPAGE", execution_model: "NEXT_BAR_OPEN", test_start_ns: "120", test_end_ns: "300", source: "SYNTHETIC_VIRTUAL_TIME", strategy: "SMA_CROSSOVER", fast_period: 1, slow_period: 2, bar_count: 5, test_bar_count: 3, empty_intervals_between_bars: 0, history_truncated: false, manifest_json: "{}", manifest_sha256: "c".repeat(64), dataset_csv: "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n", dataset_sha256: "a".repeat(64), output_sha256: "b".repeat(64), valid: true, invalid_reason: "", execution_count: 0, equity_curve: [], fills: [], signals: [], metrics: [], total_fees_research_units: "0", slippage_cost_research_units: "0", final_equity_research_units: "10000000", initial_cash_research_units: "10000000", warnings: ["fees: none (cost-free)"] };
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" && String(url).endsWith("/research/baseline") ? result : { ...snapshot, instrument_id: 9001 }));
  vi.stubGlobal("fetch", fetcher);
  render(<Sandbox view="exchange" />);
  fireEvent.click(await screen.findByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText(/Run valid.*Test executions 0/)).toBeInTheDocument();
  expect(screen.getByText(/Dataset SHA-256: a{64}/)).toBeInTheDocument();
  expect(screen.getByText(/fees: none/)).toBeInTheDocument();
  expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/markets/9001/research/baseline") && init?.method === "POST")).toBe(true);
});
