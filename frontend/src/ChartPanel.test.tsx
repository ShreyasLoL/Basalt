import { act, cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, beforeEach, expect, it, vi } from "vitest";
import { ChartPanel } from "./ChartPanel";
import { useWorkstation } from "./store";
import { EMPTY_DASHBOARD } from "./types";

const chart = vi.hoisted(() => ({ setData: vi.fn(), remove: vi.fn(), fit: vi.fn(), range: vi.fn() }));
vi.mock("lightweight-charts", () => ({
  ColorType: { Solid: "solid" }, CandlestickSeries: "candle", LineSeries: "line",
  createChart: () => ({
    addSeries: () => ({ setData: chart.setData }),
    timeScale: () => ({ fitContent: chart.fit, setVisibleLogicalRange: chart.range }),
    remove: chart.remove,
  }),
}));

function windowFor(id: string, interval = "1s", price = 1008500) {
  return { instrumentId: id, interval, priceUnit: "MICRO_INR", basis: "QUOTE", provider: "SYNTHETIC",
    history_truncated: false, limited: false, as_of_ns: "61000000000",
    bars: [{ open_time_ns: interval === "1s" ? 61e9 : 60e9, quote_count: 1, finalized: false,
      open_micro: price, high_micro: price, low_micro: price, close_micro: price }] };
}

beforeEach(() => {
  useWorkstation.setState({ mode: "v1", health: { state: "OK", version: "1", storage: null, message: "",
    historicalBarsAvailable: true, historicalBarIntervals: ["1s", "1m"] } });
});

afterEach(() => {
  cleanup();
  useWorkstation.setState(EMPTY_DASHBOARD);
  vi.unstubAllGlobals();
  vi.clearAllMocks();
});

it("switches between advertised resolutions and releases the previous chart", async () => {
  const fetcher = vi.fn().mockResolvedValueOnce(Response.json(windowFor("9001")))
    .mockResolvedValueOnce(Response.json(windowFor("9001", "1m")));
  vi.stubGlobal("fetch", fetcher);
  render(<ChartPanel instrumentId="9001" />);
  await screen.findByText("Fit history");
  expect(screen.getByText("SYNTHETIC · Quote prices")).toBeVisible();
  expect(chart.setData.mock.calls[0][0]).toEqual([{ time: 61, value: 100.85 }]);
  expect(screen.getByRole("img")).toHaveAccessibleName("Quote price chart for 9001");
  expect(screen.getByRole("button", { name: "1 second" })).toHaveAttribute("aria-pressed", "true");
  fireEvent.click(screen.getByRole("button", { name: "1 minute" }));
  await waitFor(() => expect(chart.setData).toHaveBeenCalledTimes(2));
  expect(chart.remove).toHaveBeenCalledOnce();
  expect(chart.setData.mock.calls[1][0][0]).toMatchObject({ time: 60, close: 100.85 });
  expect(screen.getByRole("img")).toHaveAccessibleName("Candlestick price chart for 9001");
  expect(screen.getByText(/Simulation time/)).toBeVisible();
  chart.range.mockClear();
  fireEvent.click(screen.getByText("Fit history"));
  expect(chart.range).toHaveBeenCalledWith({ from: -4, to: 4 });
  expect(fetcher.mock.calls.map(call => call[0])).toEqual([
    "/api/v1/instruments/9001/bars?interval=1s&limit=300",
    "/api/v1/instruments/9001/bars?interval=1m&limit=300",
  ]);
});

it("never publishes a delayed instrument over a new selection or its retry", async () => {
  let resolve!: (reply: Response) => void;
  const fetcher = vi.fn().mockReturnValueOnce(new Promise<Response>(done => { resolve = done; }))
    .mockResolvedValueOnce(Response.json({ message: "Try again" }, { status: 503 }))
    .mockResolvedValueOnce(Response.json(windowFor("9002", "1s", 500000)));
  vi.stubGlobal("fetch", fetcher);
  const view = render(<ChartPanel instrumentId="9001" />);
  await waitFor(() => expect(fetcher).toHaveBeenCalledOnce());
  view.rerender(<ChartPanel instrumentId="9002" />);
  fireEvent.click(await screen.findByText("Retry history"));
  await screen.findByText("Fit history");
  await act(async () => resolve(Response.json(windowFor("9001"))));
  expect(fetcher.mock.calls[0][1].signal.aborted).toBe(true);
  expect(fetcher.mock.calls[2][0]).toBe("/api/v1/instruments/9002/bars?interval=1s&limit=300");
  expect(screen.getByRole("img").getAttribute("aria-label")).toContain("9002");
  expect(chart.setData).toHaveBeenCalledOnce();
  expect(screen.getAllByRole("cell", { name: "₹50.00", hidden: true })).toHaveLength(4);
  expect(screen.queryByText("₹100.85")).toBeNull();
});

it("removes a pending chart when support is withdrawn and ignores its late reply", async () => {
  let resolve!: (reply: Response) => void;
  const fetcher = vi.fn().mockReturnValueOnce(new Promise<Response>(done => { resolve = done; }));
  vi.stubGlobal("fetch", fetcher);
  render(<ChartPanel instrumentId="9001" />);
  await waitFor(() => expect(fetcher).toHaveBeenCalledOnce());
  act(() => useWorkstation.setState(state => ({
    health: { ...state.health!, historicalBarsAvailable: false },
  })));
  expect(fetcher.mock.calls[0][1].signal.aborted).toBe(true);
  await act(async () => resolve(Response.json(windowFor("9001"))));
  expect(screen.getByText(/does not provide one-minute bars/)).toBeVisible();
  expect(screen.queryByRole("group", { name: "Chart interval" })).toBeNull();
  expect(screen.queryByText(/Historical bars/)).toBeNull();
  expect(chart.setData).not.toHaveBeenCalled();
});

it("shows the cursor, retention and finalization for the exact rows in the chart", async () => {
  const reply = windowFor("9001");
  const earlier = { ...reply.bars[0], open_time_ns: 60e9, finalized: true, quote_count: 2 };
  vi.stubGlobal("fetch", async () => Response.json({ ...reply, history_truncated: true,
    bars: [earlier, ...reply.bars] }));
  render(<ChartPanel instrumentId="9001" />);
  await screen.findByText("Fit history");
  expect(screen.getByText("Quotes shown").nextElementSibling).toHaveTextContent("3");
  expect(screen.getByText(/1970-01-01 00:01:01 UTC · Last bar open/)).toBeVisible();
  expect(screen.getByText(/Older bars/)).toBeVisible();
  fireEvent.click(screen.getByText("Historical bars (2)"));
  expect(screen.getByRole("cell", { name: "Final" })).toBeVisible();
  expect(screen.getByRole("cell", { name: "Open" })).toBeVisible();
});
